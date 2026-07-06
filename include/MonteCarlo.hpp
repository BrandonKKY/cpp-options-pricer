#pragma once
//
// MonteCarlo.hpp — Monte Carlo pricer under geometric Brownian motion.
//
// The idea: simulate many possible futures for the underlying, compute the
// option payoff in each one, and average the discounted payoffs. The average
// converges to the true price at a rate of 1/sqrt(N) — slow, but the method
// is by far the most FLEXIBLE: exotic payoffs, path dependence, and multiple
// underlyings all fit the same template, where trees and closed forms break
// down.
//
// Two modes:
//  * EUROPEAN — only the terminal price matters, so each path is a single
//    draw of S_T. Fast and exactly comparable to Black-Scholes (which is how
//    the convergence test validates it).
//  * AMERICAN — approximated with the Longstaff-Schwartz (2001) least-squares
//    method: simulate full paths, then work backward through time deciding
//    at each date whether immediate exercise beats the (regression-estimated)
//    value of continuing to hold. See the .cpp for the commented algorithm.
//
// Variance reduction: antithetic variates (each random draw is paired with
// its negation). Cuts the standard error meaningfully at zero extra cost in
// random-number generation — see the .cpp comment for why it is unbiased.
//

#include "OptionTypes.hpp"

#include <cstdint>
#include <cstddef>
#include <optional>

namespace pricer {

struct MonteCarloConfig {
    // Total simulated paths (rounded down to an even number, since paths
    // come in antithetic pairs).
    std::size_t numPaths = 100'000;

    // Time discretization for the AMERICAN (Longstaff-Schwartz) pricer:
    // the option is treated as exercisable at each of these dates. European
    // pricing ignores this — only the terminal price is needed there.
    std::size_t numTimeSteps = 50;

    // Fixed seed => bit-for-bit reproducible prices (used by the tests and
    // the demo, so documented numbers can be reproduced exactly).
    // Empty     => seeded from std::random_device for production-style runs.
    std::optional<std::uint64_t> seed = std::nullopt;
};

class MonteCarlo {
public:
    explicit MonteCarlo(MonteCarloConfig config = {});

    // Returns price, standard error (the +/- on the estimate), path count
    // and compute time. 95% confidence interval ~= price +/- 2*standardError.
    PricingResult price(const OptionParams& p, OptionType type,
                        ExerciseStyle style = ExerciseStyle::EUROPEAN) const;

private:
    PricingResult priceEuropean(const OptionParams& p, OptionType type) const;
    PricingResult priceAmericanLSM(const OptionParams& p, OptionType type) const;
    std::uint64_t resolveSeed() const;

    MonteCarloConfig config_;
};

}  // namespace pricer
