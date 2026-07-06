#pragma once
//
// OptionTypes.hpp — core types shared by every pricing engine in this
// library. Deliberately dependency-free: plain enums and small structs of
// doubles, so anything can include this without pulling in more than the
// C++ standard library.
//

#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>

namespace pricer {

// Which right the contract grants: to BUY the underlying (call) or to
// SELL it (put), at the strike price.
enum class OptionType { CALL, PUT };

// WHEN the holder may exercise that right: only at expiry (European) or
// at any moment up to and including expiry (American).
enum class ExerciseStyle { EUROPEAN, AMERICAN };

// Market and contract inputs shared by all pricing models.
// Rates and volatility are annualized; time is measured in years.
struct OptionParams {
    double spot;                 // S — current price of the underlying
    double strike;               // K — agreed exercise price
    double riskFreeRate;         // r — continuously compounded, annualized
    double volatility;           // sigma — annualized std-dev of log returns
    double timeToExpiry;         // T — years until expiry
    double dividendYield = 0.0;  // q — continuous dividend yield, annualized

    // Throws std::invalid_argument with a specific message on bad input.
    // Note: rates may legitimately be negative (e.g. EUR rates 2014-2022),
    // so only spot / strike / volatility / time must be strictly positive.
    // The `!(x > 0.0)` form also rejects NaN, which fails every comparison.
    void validate() const {
        if (!(spot > 0.0) || !std::isfinite(spot))
            throw std::invalid_argument(
                "OptionParams: spot must be positive and finite, got " +
                std::to_string(spot));
        if (!(strike > 0.0) || !std::isfinite(strike))
            throw std::invalid_argument(
                "OptionParams: strike must be positive and finite, got " +
                std::to_string(strike));
        if (!(volatility > 0.0) || !std::isfinite(volatility))
            throw std::invalid_argument(
                "OptionParams: volatility must be positive and finite, got " +
                std::to_string(volatility));
        if (!(timeToExpiry > 0.0) || !std::isfinite(timeToExpiry))
            throw std::invalid_argument(
                "OptionParams: timeToExpiry must be positive and finite, got " +
                std::to_string(timeToExpiry));
        if (!std::isfinite(riskFreeRate))
            throw std::invalid_argument(
                "OptionParams: riskFreeRate must be finite, got " +
                std::to_string(riskFreeRate));
        if (!std::isfinite(dividendYield))
            throw std::invalid_argument(
                "OptionParams: dividendYield must be finite, got " +
                std::to_string(dividendYield));
    }
};

// Uniform result type returned by every pricing engine.
struct PricingResult {
    double price = 0.0;

    // Monte Carlo produces a STATISTICAL estimate, so it also reports the
    // standard error (the +/- one-sigma uncertainty of the estimate).
    // Closed-form and tree methods are deterministic and leave this empty.
    std::optional<double> standardError;

    double computeTimeMs = 0.0;
    std::size_t pathsUsed = 0;  // set by Monte Carlo
    std::size_t stepsUsed = 0;  // set by the binomial tree
};

}  // namespace pricer
