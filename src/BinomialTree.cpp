#include "BinomialTree.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace pricer {

BinomialTree::BinomialTree(std::size_t steps) : steps_(steps) {
    if (steps_ == 0)
        throw std::invalid_argument("BinomialTree: steps must be >= 1");
}

PricingResult BinomialTree::price(const OptionParams& p, OptionType type,
                                  ExerciseStyle style) const {
    p.validate();
    const auto t0 = std::chrono::steady_clock::now();

    const std::size_t n = steps_;
    const double dt = p.timeToExpiry / static_cast<double>(n);
    const double sigSqrtDt = p.volatility * std::sqrt(dt);

    // CRR up/down factors. Derivation: we want one tree step to reproduce
    // the variance of the GBM log-return over dt, which is sigma^2*dt. Set
    //
    //     u = e^(sigma*sqrt(dt)),   d = 1/u = e^(-sigma*sqrt(dt))
    //
    // so one up-step moves log(S) by +sigma*sqrt(dt) and one down-step by
    // -sigma*sqrt(dt). Choosing d = 1/u makes the tree RECOMBINE: an
    // up-then-down lands on the same node as down-then-up, so step i has
    // only i+1 nodes instead of 2^i — this is what makes O(N^2) possible.
    const double u = std::exp(sigSqrtDt);
    const double d = 1.0 / u;

    // Risk-neutral probability: the up-probability that makes the expected
    // one-step growth equal the risk-free growth (net of dividend yield):
    //
    //     pu*u + (1-pu)*d = e^((r-q)*dt)
    //     =>  pu = (e^((r-q)*dt) - d) / (u - d)
    //
    // Under this probability, discounting expected values at r prices the
    // option by no-arbitrage — same replication logic as Black-Scholes.
    const double pu = (std::exp((p.riskFreeRate - p.dividendYield) * dt) - d)
                      / (u - d);
    if (pu <= 0.0 || pu >= 1.0)
        throw std::runtime_error(
            "BinomialTree: risk-neutral probability fell outside (0,1). "
            "The time step is too coarse for these parameters -- increase "
            "the step count (needs sigma*sqrt(dt) > |r - q|*dt).");
    const double pd = 1.0 - pu;
    const double stepDiscount = std::exp(-p.riskFreeRate * dt);

    // Because the tree recombines, every node's spot is S * e^(sigSqrtDt*L)
    // where the "level" L = (#ups - #downs) ranges over [-n, +n]. Precompute
    // all 2n+1 possible spots once — O(n) exp calls instead of O(n^2).
    std::vector<double> nodeSpot(2 * n + 1);
    for (std::size_t k = 0; k <= 2 * n; ++k)
        nodeSpot[k] = p.spot * std::exp(
            sigSqrtDt * (static_cast<double>(k) - static_cast<double>(n)));

    const double strike = p.strike;
    const bool isCall = (type == OptionType::CALL);
    auto payoff = [strike, isCall](double s) {
        return isCall ? std::max(s - strike, 0.0) : std::max(strike - s, 0.0);
    };

    // Values at expiry (step n): the option is worth exactly its payoff.
    // At step s, node j (j = number of up-moves) sits at level 2j - s,
    // i.e. nodeSpot index 2j - s + n. At s = n that is simply 2j.
    std::vector<double> value(n + 1);
    for (std::size_t j = 0; j <= n; ++j)
        value[j] = payoff(nodeSpot[2 * j]);

    // Backward induction, overwriting the array in place: after processing
    // step s, value[0..s] holds the option values at step s. O(N^2) total.
    const bool american = (style == ExerciseStyle::AMERICAN);
    for (std::size_t step = n; step-- > 0;) {
        for (std::size_t j = 0; j <= step; ++j) {
            // Value of HOLDING: discounted risk-neutral expectation of the
            // two successor nodes (value[j+1] = up, value[j] = down).
            const double continuation =
                stepDiscount * (pu * value[j + 1] + pd * value[j]);

            if (american) {
                // The American feature: the holder exercises whenever the
                // immediate payoff beats the value of holding on. This
                // max() at every node is the entire difference between
                // American and European pricing — and the reason a tree is
                // needed at all.
                const double exerciseNow = payoff(nodeSpot[2 * j + n - step]);
                value[j] = std::max(continuation, exerciseNow);
            } else {
                value[j] = continuation;
            }
        }
    }

    PricingResult result;
    result.price = value[0];
    result.stepsUsed = n;
    result.computeTimeMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    return result;
}

}  // namespace pricer
