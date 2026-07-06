#pragma once
//
// ImpliedVol.hpp — invert Black-Scholes: given a MARKET price, find the
// volatility that reproduces it.
//
// Why this matters: volatility is the one Black-Scholes input nobody can
// observe. The market solves this in reverse — option prices are quoted,
// and the volatility BACKED OUT of them ("implied vol") is the market's
// consensus forecast of how much the underlying will move. Traders quote,
// compare and chart options in implied-vol terms, not dollar terms, so this
// inversion is one of the most-executed computations in options trading.
//
// Method: Newton-Raphson using vega (dPrice/dVol) as the exact derivative —
// quadratic convergence, typically 3-6 iterations. If Newton misbehaves
// (vega ~ 0, iterate escaping the valid range, or no convergence within 50
// iterations) we fall back to BISECTION, which is slower but cannot fail:
// price is strictly increasing in volatility, so the root is bracketed.
// Newton's failure mode is real, not theoretical: deep in-/out-of-the-money
// options have vega ~ 0 (see the .cpp comment), which makes the Newton step
// price-error/vega explode.
//

#include "OptionTypes.hpp"

namespace pricer {

struct ImpliedVolResult {
    double impliedVol = 0.0;
    int iterations = 0;                // total, across Newton + any fallback
    bool usedBisectionFallback = false;
};

class ImpliedVol {
public:
    // Solves for the volatility at which Black-Scholes reproduces
    // marketPrice. The volatility field of `p` is IGNORED (it is the
    // unknown being solved for).
    //
    // Throws std::domain_error when no implied volatility exists:
    //  * marketPrice at/below the option's arbitrage lower bound
    //    (discounted intrinsic value) — no sigma > 0 prices that low;
    //  * marketPrice at/above the upper bound (the spot leg for a call,
    //    the discounted strike for a put) — no finite sigma prices that high.
    static ImpliedVolResult solve(const OptionParams& p, OptionType type,
                                  double marketPrice);
};

}  // namespace pricer
