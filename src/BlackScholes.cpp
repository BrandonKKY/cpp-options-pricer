#include "BlackScholes.hpp"

#include <chrono>
#include <cmath>

namespace pricer {

namespace {
constexpr double SQRT_2 = 1.41421356237309504880;        // sqrt(2)
constexpr double INV_SQRT_2PI = 0.39894228040143267794;  // 1/sqrt(2*pi)
}  // namespace

double BlackScholes::normPdf(double x) {
    // Standard normal density: phi(x) = (1/sqrt(2*pi)) * e^(-x^2/2)
    return INV_SQRT_2PI * std::exp(-0.5 * x * x);
}

double BlackScholes::normCdf(double x) {
    // The standard normal CDF has no elementary closed form, but it is a
    // rescaling of the "error function" erf that the C standard library
    // provides:
    //
    //     Phi(x) = 1/2 * (1 + erf(x / sqrt(2)))
    //
    // We use the equivalent COMPLEMENTARY form, erfc(y) = 1 - erf(y):
    //
    //     Phi(x) = 1/2 * erfc(-x / sqrt(2))
    //
    // Why erfc and not erf: for large negative x, erf(x/sqrt(2)) is close to
    // -1, so computing 1 + erf(...) subtracts two nearly equal numbers and
    // destroys precision (catastrophic cancellation). erfc computes the tiny
    // tail probability directly at full floating-point precision — this
    // matters for deep out-of-the-money options whose value IS that tail.
    return 0.5 * std::erfc(-x / SQRT_2);
}

double BlackScholes::d1(const OptionParams& p) {
    // d1 = [ ln(S/K) + (r - q + sigma^2/2) * T ] / (sigma * sqrt(T))
    //
    // Intuition: how many standard deviations in-the-money the option is
    // expected to be at expiry, under the risk-neutral drift (r - q). The
    // +sigma^2/2 term is the Jensen correction that appears because prices
    // are lognormal (we work with the mean of log(S_T), not of S_T).
    const double sigSqrtT = p.volatility * std::sqrt(p.timeToExpiry);
    return (std::log(p.spot / p.strike) +
            (p.riskFreeRate - p.dividendYield +
             0.5 * p.volatility * p.volatility) * p.timeToExpiry) / sigSqrtT;
}

double BlackScholes::d2(const OptionParams& p) {
    // d2 = d1 - sigma*sqrt(T). Phi(d2) is the risk-neutral probability the
    // option finishes in the money (S_T > K for a call).
    return d1(p) - p.volatility * std::sqrt(p.timeToExpiry);
}

double BlackScholes::priceRaw(const OptionParams& p, OptionType type) {
    // Black-Scholes-Merton with continuous dividend yield q:
    //
    //   Call = S*e^(-qT)*Phi(d1) - K*e^(-rT)*Phi(d2)
    //   Put  = K*e^(-rT)*Phi(-d2) - S*e^(-qT)*Phi(-d1)
    //
    // Reading the call formula: (expected value of the stock you receive,
    // counted only when you exercise) minus (expected strike you pay,
    // counted only when you exercise), both discounted to today.
    const double D1 = d1(p);
    const double D2 = D1 - p.volatility * std::sqrt(p.timeToExpiry);
    const double discountedSpot =
        p.spot * std::exp(-p.dividendYield * p.timeToExpiry);
    const double discountedStrike =
        p.strike * std::exp(-p.riskFreeRate * p.timeToExpiry);

    if (type == OptionType::CALL)
        return discountedSpot * normCdf(D1) - discountedStrike * normCdf(D2);
    return discountedStrike * normCdf(-D2) - discountedSpot * normCdf(-D1);
}

PricingResult BlackScholes::price(const OptionParams& p, OptionType type) {
    p.validate();
    const auto t0 = std::chrono::steady_clock::now();

    PricingResult result;
    result.price = priceRaw(p, type);

    result.computeTimeMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    return result;
}

}  // namespace pricer
