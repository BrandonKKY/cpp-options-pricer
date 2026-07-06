#include "ImpliedVol.hpp"

#include "BlackScholes.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace pricer {

namespace {

// Vega = dPrice/dSigma = S * e^(-qT) * phi(d1) * sqrt(T). Same for calls
// and puts. Computed raw (per unit of vol, NOT the per-1% convention the
// Greeks report) because Newton needs the true derivative.
double rawVega(const OptionParams& p) {
    return p.spot * std::exp(-p.dividendYield * p.timeToExpiry) *
           BlackScholes::normPdf(BlackScholes::d1(p)) *
           std::sqrt(p.timeToExpiry);
}

}  // namespace

ImpliedVolResult ImpliedVol::solve(const OptionParams& p, OptionType type,
                                   double marketPrice) {
    // The caller's volatility field is the unknown — overwrite it with a
    // placeholder so the shared validation can check everything else.
    OptionParams params = p;
    params.volatility = 1.0;
    params.validate();
    if (!std::isfinite(marketPrice))
        throw std::domain_error("ImpliedVol: market price must be finite");

    const double T = params.timeToExpiry;
    const double discountedSpot = params.spot * std::exp(-params.dividendYield * T);
    const double discountedStrike = params.strike * std::exp(-params.riskFreeRate * T);

    // No-arbitrage bounds on a European option price:
    //   call:  max(0, S*e^(-qT) - K*e^(-rT))  <  price  <  S*e^(-qT)
    //   put:   max(0, K*e^(-rT) - S*e^(-qT))  <  price  <  K*e^(-rT)
    // The lower bound is the DISCOUNTED intrinsic value — the price at
    // sigma -> 0. A market price at or below it cannot be produced by any
    // positive volatility: there is nothing to solve for. (In real data
    // this happens with stale or crossed quotes.)
    const bool isCall = (type == OptionType::CALL);
    const double lowerBound = isCall
        ? std::max(0.0, discountedSpot - discountedStrike)
        : std::max(0.0, discountedStrike - discountedSpot);
    const double upperBound = isCall ? discountedSpot : discountedStrike;

    if (marketPrice <= lowerBound + 1e-12)
        throw std::domain_error(
            "ImpliedVol: market price " + std::to_string(marketPrice) +
            " is at or below the option's no-arbitrage lower bound (discounted "
            "intrinsic value " + std::to_string(lowerBound) + "). No positive "
            "volatility can produce this price -- no implied vol exists.");
    if (marketPrice >= upperBound - 1e-12)
        throw std::domain_error(
            "ImpliedVol: market price " + std::to_string(marketPrice) +
            " is at or above the no-arbitrage upper bound (" +
            std::to_string(upperBound) + "). No finite volatility can produce "
            "this price.");

    // Initial guess: Brenner-Subrahmanyam (1988) approximation,
    //     sigma_0 ~ sqrt(2*pi / T) * price / S.
    // Derived for at-the-money options, where it is remarkably accurate;
    // elsewhere it is only a starting point — Newton does the real work.
    // Clamped to a sane band so extreme inputs cannot start the iteration
    // in a hopeless region.
    const double bsGuess =
        std::sqrt(2.0 * 3.14159265358979323846 / T) * marketPrice / params.spot;
    params.volatility = std::clamp(bsGuess, 0.05, 2.0);

    ImpliedVolResult result;

    // --- Newton-Raphson: sigma_next = sigma - (BS(sigma) - market) / vega ---
    constexpr int kMaxNewton = 50;
    constexpr double kPriceTol = 1e-10;  // vega is O(1)-O(100), so this
                                         // pins sigma far tighter than 1e-6
    bool newtonFailed = false;
    for (int iter = 1; iter <= kMaxNewton; ++iter) {
        result.iterations = iter;
        const double priceError =
            BlackScholes::priceRaw(params, type) - marketPrice;
        if (std::fabs(priceError) < kPriceTol) {
            result.impliedVol = params.volatility;
            return result;
        }

        // Deep in- or out-of-the-money, phi(d1) -> 0 exponentially, so vega
        // -> 0 and the Newton step priceError/vega blows up. Bail out to
        // bisection instead of stepping to garbage.
        const double vega = rawVega(params);
        if (vega < 1e-8) { newtonFailed = true; break; }

        const double next = params.volatility - priceError / vega;
        if (!std::isfinite(next) || next <= 1e-9 || next > 5.0) {
            newtonFailed = true;  // iterate escaped the plausible vol range
            break;
        }
        if (std::fabs(next - params.volatility) < 1e-12) {
            result.impliedVol = next;  // step size converged
            params.volatility = next;
            return result;
        }
        params.volatility = next;
    }
    if (!newtonFailed && result.iterations >= kMaxNewton)
        newtonFailed = true;  // ran out of iterations without meeting tol

    // --- Bisection fallback: guaranteed because price is strictly ---
    // --- increasing in sigma (vega > 0), so the root is bracketed. ---
    result.usedBisectionFallback = true;
    double lo = 1e-9;
    double hi = 5.0;  // 500% vol; expand if the market price sits above even that
    params.volatility = hi;
    while (BlackScholes::priceRaw(params, type) < marketPrice) {
        hi *= 2.0;
        if (hi > 100.0)
            throw std::domain_error(
                "ImpliedVol: bisection could not bracket the root below "
                "10000% volatility -- market price is inconsistent.");
        params.volatility = hi;
    }

    constexpr int kMaxBisect = 200;
    double mid = 0.5 * (lo + hi);
    for (int iter = 1; iter <= kMaxBisect; ++iter) {
        ++result.iterations;
        mid = 0.5 * (lo + hi);
        params.volatility = mid;
        const double priceError =
            BlackScholes::priceRaw(params, type) - marketPrice;
        if (std::fabs(priceError) < kPriceTol || (hi - lo) < 1e-14) break;
        if (priceError > 0.0) hi = mid; else lo = mid;
    }

    result.impliedVol = mid;
    return result;
}

}  // namespace pricer
