#include "MonteCarlo.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <stdexcept>
#include <vector>

namespace pricer {

namespace {

// Number of regression basis functions for Longstaff-Schwartz:
// {1, x, x^2, x^3} with x = S/K. A quadratic basis is the textbook minimum
// but measurably underprices deep in-the-money puts (the fitted exercise
// boundary is too crude there); the cubic term closes most of that gap and
// matches the basis size Longstaff & Schwartz used in their own paper.
constexpr int kBasis = 4;

// Solve the kBasis x kBasis linear system A*beta = b by Gaussian
// elimination with partial pivoting — the normal equations of the
// least-squares regression. Written out by hand because this project
// deliberately uses no linear-algebra library: the point is to show the
// numerics, not to hide them behind Eigen.
// Returns false if the system is (near-)singular.
bool solveNormalEquations(double A[kBasis][kBasis], double b[kBasis],
                          double beta[kBasis]) {
    int idx[kBasis];  // row permutation from pivoting
    for (int i = 0; i < kBasis; ++i) idx[i] = i;

    for (int col = 0; col < kBasis; ++col) {
        // Partial pivoting: swap up the row with the largest |entry| in this
        // column. Keeps the elimination numerically stable when the matrix
        // is poorly scaled.
        int pivot = col;
        for (int r = col + 1; r < kBasis; ++r)
            if (std::fabs(A[idx[r]][col]) > std::fabs(A[idx[pivot]][col]))
                pivot = r;
        std::swap(idx[col], idx[pivot]);

        const double diag = A[idx[col]][col];
        if (std::fabs(diag) < 1e-12) return false;  // singular — caller falls back

        for (int r = col + 1; r < kBasis; ++r) {
            const double factor = A[idx[r]][col] / diag;
            for (int c = col; c < kBasis; ++c)
                A[idx[r]][c] -= factor * A[idx[col]][c];
            b[idx[r]] -= factor * b[idx[col]];
        }
    }

    // Back substitution.
    for (int row = kBasis - 1; row >= 0; --row) {
        double sum = b[idx[row]];
        for (int c = row + 1; c < kBasis; ++c) sum -= A[idx[row]][c] * beta[c];
        beta[row] = sum / A[idx[row]][row];
    }
    return true;
}

}  // namespace

MonteCarlo::MonteCarlo(MonteCarloConfig config) : config_(config) {
    if (config_.numPaths < 2)
        throw std::invalid_argument("MonteCarlo: numPaths must be >= 2");
    if (config_.numTimeSteps < 2)
        throw std::invalid_argument("MonteCarlo: numTimeSteps must be >= 2");
}

std::uint64_t MonteCarlo::resolveSeed() const {
    if (config_.seed) return *config_.seed;
    // Production mode: pull entropy from the OS. Two 32-bit draws are
    // combined because random_device yields 32 bits per call.
    std::random_device rd;
    return (static_cast<std::uint64_t>(rd()) << 32) ^ rd();
}

PricingResult MonteCarlo::price(const OptionParams& p, OptionType type,
                                ExerciseStyle style) const {
    p.validate();
    return style == ExerciseStyle::EUROPEAN ? priceEuropean(p, type)
                                            : priceAmericanLSM(p, type);
}

// ---------------------------------------------------------------------------
// European: only the terminal price matters.
//
// Under the risk-neutral measure the underlying follows GBM, which has the
// exact terminal-price solution
//
//     S_T = S * exp( (r - q - sigma^2/2)*T  +  sigma*sqrt(T)*Z ),   Z ~ N(0,1)
//
// (the -sigma^2/2 is the Jensen correction: it makes the EXPECTED price grow
// at r - q even though we exponentiate a normal). Because this solution is
// exact, no time-stepping is needed — one normal draw per path, no
// discretization bias. The estimator's only error is statistical.
// ---------------------------------------------------------------------------
PricingResult MonteCarlo::priceEuropean(const OptionParams& p,
                                        OptionType type) const {
    const auto t0 = std::chrono::steady_clock::now();

    const std::size_t nPairs = std::max<std::size_t>(2, config_.numPaths / 2);
    const std::size_t nPaths = nPairs * 2;

    std::mt19937_64 rng(resolveSeed());
    std::normal_distribution<double> stdNormal(0.0, 1.0);

    const double drift =
        (p.riskFreeRate - p.dividendYield -
         0.5 * p.volatility * p.volatility) * p.timeToExpiry;
    const double volSqrtT = p.volatility * std::sqrt(p.timeToExpiry);
    const double discount = std::exp(-p.riskFreeRate * p.timeToExpiry);

    const double strike = p.strike;
    const bool isCall = (type == OptionType::CALL);
    auto payoff = [strike, isCall](double s) {
        return isCall ? std::max(s - strike, 0.0) : std::max(strike - s, 0.0);
    };

    // ANTITHETIC VARIATES: for every draw Z we also evaluate the mirrored
    // path built from -Z, and treat the average of the two payoffs as ONE
    // sample. Why this is legitimate and helpful:
    //  * Unbiased: Z and -Z have the same N(0,1) distribution, so
    //    E[f(-Z)] = E[f(Z)] and the pair average has the correct mean.
    //  * Lower variance: for a monotone payoff (calls, puts), f(Z) and
    //    f(-Z) are negatively correlated — when one path finishes high the
    //    mirror finishes low — and averaging negatively correlated samples
    //    cancels noise. Var[(f(Z)+f(-Z))/2] = (Var[f] + Cov[f(Z),f(-Z)])/2,
    //    strictly better than two independent draws whenever Cov < 0.
    double sum = 0.0;    // sum of pair-averaged payoffs
    double sumSq = 0.0;  // sum of squares (for the standard error)
    for (std::size_t i = 0; i < nPairs; ++i) {
        const double z = stdNormal(rng);
        const double payoffUp = payoff(p.spot * std::exp(drift + volSqrtT * z));
        const double payoffDn = payoff(p.spot * std::exp(drift - volSqrtT * z));
        const double pairMean = 0.5 * (payoffUp + payoffDn);
        sum += pairMean;
        sumSq += pairMean * pairMean;
    }

    const double nP = static_cast<double>(nPairs);
    const double mean = sum / nP;
    // The two halves of a pair are CORRELATED, so the independent samples
    // are the nPairs pair-averages, not the nPaths individual payoffs —
    // the standard error must be computed over pair-averages or it would
    // be understated.
    const double variance =
        std::max(0.0, (sumSq - nP * mean * mean) / (nP - 1.0));

    PricingResult result;
    result.price = discount * mean;
    result.standardError = discount * std::sqrt(variance / nP);
    result.pathsUsed = nPaths;
    result.computeTimeMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    return result;
}

// ---------------------------------------------------------------------------
// American: Longstaff-Schwartz least-squares Monte Carlo (LSM).
//
// The difficulty with American options in Monte Carlo: at every date you
// must compare "exercise now" against the value of CONTINUING to hold, but
// a single simulated path only knows its own future — it cannot see the
// conditional expectation across futures. Longstaff & Schwartz's insight:
// estimate that conditional expectation by REGRESSING realized continuation
// values on simple functions of the current spot, across all paths at once.
//
// Algorithm:
//   1. Simulate full paths on a grid of exercise dates.
//   2. At expiry, each path's cashflow is the terminal payoff.
//   3. Walk backwards date by date. At each date, among in-the-money paths,
//      regress (discounted future cashflow) on the polynomial basis
//      {1, x, x^2, x^3}, x = S/K. The fitted value at a path's current spot
//      estimates its continuation value. If immediate exercise >= that
//      estimate, the path exercises here.
//   4. Price = average of each path's cashflow discounted from its own
//      exercise date.
//
// Known properties of the estimator (worth stating honestly):
//  * The learned exercise policy is only approximately optimal, which biases
//    the price slightly LOW; reusing the same paths for regression and
//    decision adds a small look-ahead bias in the other direction. Both
//    shrink as paths increase; the convergence test bounds the net effect
//    against the binomial-tree American price.
//  * Exercise is only allowed on the discrete date grid (a "Bermudan"
//    approximation to the continuously-exercisable American option); more
//    steps tighten it.
// ---------------------------------------------------------------------------
PricingResult MonteCarlo::priceAmericanLSM(const OptionParams& p,
                                           OptionType type) const {
    const auto t0 = std::chrono::steady_clock::now();

    const std::size_t nSteps = config_.numTimeSteps;
    const std::size_t nPairs = std::max<std::size_t>(2, config_.numPaths / 2);
    const std::size_t nPaths = nPairs * 2;
    const std::size_t nCols = nSteps + 1;  // grid: t = 0, 1, ..., nSteps

    const double dt = p.timeToExpiry / static_cast<double>(nSteps);
    const double driftDt =
        (p.riskFreeRate - p.dividendYield -
         0.5 * p.volatility * p.volatility) * dt;
    const double volSqrtDt = p.volatility * std::sqrt(dt);
    const double stepDiscount = std::exp(-p.riskFreeRate * dt);

    const double strike = p.strike;
    const bool isCall = (type == OptionType::CALL);
    auto payoff = [strike, isCall](double s) {
        return isCall ? std::max(s - strike, 0.0) : std::max(strike - s, 0.0);
    };

    std::mt19937_64 rng(resolveSeed());
    std::normal_distribution<double> stdNormal(0.0, 1.0);

    // 1. Simulate and STORE full paths (row-major: path * nCols + t).
    // Full storage is required because the backward pass revisits every
    // date. 100k paths x 51 dates = ~41 MB — a deliberate memory-for-
    // simplicity trade-off at this scale.
    // Antithetic pairing carries over: paths 2i and 2i+1 share the same
    // normal draws with opposite signs.
    std::vector<double> paths(nPaths * nCols);
    for (std::size_t pr = 0; pr < nPairs; ++pr) {
        const std::size_t a = 2 * pr * nCols;      // row offset, +Z path
        const std::size_t b = (2 * pr + 1) * nCols; // row offset, -Z path
        double sa = p.spot, sb = p.spot;
        paths[a] = sa;
        paths[b] = sb;
        for (std::size_t t = 1; t < nCols; ++t) {
            const double z = stdNormal(rng);
            sa *= std::exp(driftDt + volSqrtDt * z);
            sb *= std::exp(driftDt - volSqrtDt * z);
            paths[a + t] = sa;
            paths[b + t] = sb;
        }
    }

    // Discount factors between grid dates, precomputed: discPow[k] = e^(-r*k*dt).
    std::vector<double> discPow(nCols);
    discPow[0] = 1.0;
    for (std::size_t k = 1; k < nCols; ++k)
        discPow[k] = discPow[k - 1] * stepDiscount;

    // 2. Under the current (initially: never exercise early) policy, each
    // path pays cashflow[i] at grid date exerciseStep[i].
    std::vector<double> cashflow(nPaths);
    std::vector<std::size_t> exerciseStep(nPaths, nSteps);
    for (std::size_t i = 0; i < nPaths; ++i)
        cashflow[i] = payoff(paths[i * nCols + nSteps]);

    // 3. Backward induction over exercise dates nSteps-1 ... 1.
    // (Date 0 is handled after the loop: every path has the same spot there,
    // so a cross-sectional regression is impossible — and unnecessary.)
    std::vector<std::size_t> itm;
    itm.reserve(nPaths);
    for (std::size_t t = nSteps - 1; t >= 1; --t) {
        // Regress on IN-THE-MONEY paths only (Longstaff & Schwartz's own
        // recommendation): the exercise decision only exists where immediate
        // exercise pays something, and restricting the fit there spends the
        // regression's flexibility where it actually matters.
        itm.clear();
        for (std::size_t i = 0; i < nPaths; ++i)
            if (payoff(paths[i * nCols + t]) > 0.0) itm.push_back(i);

        // Too few in-the-money paths to fit kBasis coefficients
        // meaningfully — skip this date (no path exercises here).
        if (itm.size() < 2 * kBasis) continue;

        // Build the normal equations for least squares of
        //    y = discounted future cashflow  on  {1, x, x^2, x^3},  x = S/K.
        // Normalizing by strike keeps x ~ O(1): raw spots would put ~1e8
        // entries (sums up to S^6) in the matrix and wreck conditioning.
        double A[kBasis][kBasis] = {};
        double bvec[kBasis] = {};
        for (const std::size_t i : itm) {
            const double x = paths[i * nCols + t] / strike;
            // y: what this path went on to earn under the current policy,
            // discounted from its (future) exercise date back to date t.
            const double y = cashflow[i] * discPow[exerciseStep[i] - t];
            const double basis[kBasis] = {1.0, x, x * x, x * x * x};
            for (int r = 0; r < kBasis; ++r) {
                for (int c = 0; c < kBasis; ++c) A[r][c] += basis[r] * basis[c];
                bvec[r] += basis[r] * y;
            }
        }

        double beta[kBasis];
        if (!solveNormalEquations(A, bvec, beta)) {
            // Near-singular fit (e.g. all ITM spots almost identical).
            // Fall back to the best constant predictor: the mean of y.
            double ySum = 0.0;
            for (const std::size_t i : itm)
                ySum += cashflow[i] * discPow[exerciseStep[i] - t];
            beta[0] = ySum / static_cast<double>(itm.size());
            for (int k = 1; k < kBasis; ++k) beta[k] = 0.0;
        }

        // Exercise decision: compare immediate payoff against the FITTED
        // continuation value (not this path's own realized future — using
        // the fit is what removes the perfect-foresight cheat).
        for (const std::size_t i : itm) {
            const double x = paths[i * nCols + t] / strike;
            const double continuation =
                beta[0] + x * (beta[1] + x * (beta[2] + x * beta[3]));
            const double exerciseNow = payoff(paths[i * nCols + t]);
            if (exerciseNow >= continuation) {
                cashflow[i] = exerciseNow;
                exerciseStep[i] = t;
            }
        }
    }

    // 4. Discount each path's cashflow from its own exercise date to today
    // and average. Standard error over antithetic PAIR averages, same
    // reasoning as the European pricer.
    double sum = 0.0, sumSq = 0.0;
    for (std::size_t pr = 0; pr < nPairs; ++pr) {
        const std::size_t a = 2 * pr, b = 2 * pr + 1;
        const double va = cashflow[a] * discPow[exerciseStep[a]];
        const double vb = cashflow[b] * discPow[exerciseStep[b]];
        const double pairMean = 0.5 * (va + vb);
        sum += pairMean;
        sumSq += pairMean * pairMean;
    }
    const double nP = static_cast<double>(nPairs);
    const double mean = sum / nP;
    const double variance =
        std::max(0.0, (sumSq - nP * mean * mean) / (nP - 1.0));

    PricingResult result;
    // Date 0: the holder can also exercise immediately. All paths share the
    // same spot today, so this is a direct comparison, not a regression.
    result.price = std::max(mean, payoff(p.spot));
    result.standardError = std::sqrt(variance / nP);
    result.pathsUsed = nPaths;
    result.stepsUsed = nSteps;
    result.computeTimeMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    return result;
}

}  // namespace pricer
