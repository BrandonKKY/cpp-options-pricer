#pragma once
//
// BlackScholes.hpp — closed-form Black-Scholes-Merton pricer for EUROPEAN
// options, with continuous dividend yield support.
//
// What the model assumes, in plain English, and why each assumption matters:
//
//  * LOGNORMAL PRICES / CONSTANT VOLATILITY — the underlying follows
//    geometric Brownian motion with one fixed volatility until expiry.
//    Real markets violate this (volatility clusters and spikes in crashes),
//    which is why traders quote a volatility *smile* across strikes instead
//    of one number. The formula is still the market's common language: quotes
//    are expressed as the Black-Scholes implied volatility (see ImpliedVol).
//
//  * NO ARBITRAGE + CONTINUOUS FRICTIONLESS HEDGING — you can trade the
//    underlying at any instant with no transaction costs, so the option's
//    risk can be perfectly hedged away. This is the key trick: it means the
//    option can be priced by REPLICATION, without knowing the stock's
//    expected return. Only volatility matters, not direction.
//
//  * CONSTANT RISK-FREE RATE AND DIVIDEND YIELD — money grows at a fixed
//    rate r, dividends leak out of the stock at a fixed continuous yield q.
//    Fine for short-dated equity options; shaky for long-dated ones.
//
//  * EUROPEAN EXERCISE ONLY — the formula prices a payoff that can occur
//    only at expiry. American options (exercisable early) need a numerical
//    method instead — that is exactly why BinomialTree.hpp exists.
//
// Complexity: O(1) per price — a handful of exp/log/erfc calls. This is the
// speed baseline the numerical methods in this library are measured against.
//

#include "OptionTypes.hpp"

namespace pricer {

class BlackScholes {
public:
    // Standard normal density phi(x) — shared by the Greeks and the
    // implied-vol solver (vega is built from it).
    static double normPdf(double x);

    // Standard normal CDF Phi(x), implemented via std::erfc.
    // See the .cpp for the exact identity and why erfc (not erf) is used.
    static double normCdf(double x);

    // d1 and d2 — the two "standardized moneyness" terms of the formula.
    static double d1(const OptionParams& p);
    static double d2(const OptionParams& p);

    // Price WITHOUT validation or timing overhead. Used inside hot loops:
    // the implied-vol iteration, finite-difference Greeks, and benchmarks.
    static double priceRaw(const OptionParams& p, OptionType type);

    // Public entry point: validates inputs and reports compute time.
    static PricingResult price(const OptionParams& p, OptionType type);
};

}  // namespace pricer
