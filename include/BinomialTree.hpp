#pragma once
//
// BinomialTree.hpp — Cox-Ross-Rubinstein (CRR) binomial tree pricer.
//
// The idea: chop time-to-expiry into N small steps. Each step, the price
// either moves UP by a factor u or DOWN by a factor d. Start from the
// possible prices at expiry (where the option's value is just its payoff)
// and roll BACKWARD to today, discounting the expected value one step at a
// time under the risk-neutral probability.
//
// Why bother when Black-Scholes is exact and instant? AMERICAN exercise.
// At every node of the tree we can ask "is exercising right now worth more
// than holding on?" — that early-exercise comparison has no closed form,
// but drops out of the tree for free. For European options the tree simply
// converges to Black-Scholes as N grows, which is exactly what
// tests/convergence_test.cpp verifies.
//
// Implementation note: ITERATIVE backward induction over a single array,
// O(N^2) time / O(N) memory. A naive recursive tree re-expands shared
// subtrees and is O(2^N) — unusable beyond ~30 steps.
//

#include "OptionTypes.hpp"

#include <cstddef>

namespace pricer {

class BinomialTree {
public:
    // 500 steps prices a European option within ~0.001 of Black-Scholes for
    // typical parameters (see convergence test) at sub-millisecond cost.
    explicit BinomialTree(std::size_t steps = 500);

    PricingResult price(const OptionParams& p, OptionType type,
                        ExerciseStyle style = ExerciseStyle::EUROPEAN) const;

    std::size_t steps() const { return steps_; }

private:
    std::size_t steps_;
};

}  // namespace pricer
