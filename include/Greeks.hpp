#pragma once
//
// Greeks.hpp — the five standard risk sensitivities of an option price,
// from the Black-Scholes closed-form derivatives.
//
// The Greeks answer "if X moves, how much does my option's value move?"
// They are what market-makers and risk systems actually watch — the price
// itself is almost secondary to its sensitivities.
//
// Units used here (chosen to match how desks quote them):
//   delta       — price change per $1 move in the underlying
//   gamma       — delta change per $1 move in the underlying
//   vega        — price change per 1 PERCENTAGE POINT of volatility
//                 (e.g. vol 20% -> 21%), i.e. the raw derivative / 100
//   thetaPerDay — price change per CALENDAR DAY of time passing
//                 (raw per-year derivative / 365); normally negative
//   rho         — price change per 1 PERCENTAGE POINT of the risk-free rate
//
// Every closed form is cross-checked against a central finite difference
// (bump the input, reprice, take the slope). The two computations share no
// code beyond the pricer itself, so their agreement (within 1e-4, asserted
// in debug builds and verified by the convergence test) is strong evidence
// both are correct.
//

#include "OptionTypes.hpp"

namespace pricer {

struct GreeksResult {
    double delta = 0.0;
    double gamma = 0.0;
    double vega = 0.0;         // per 1 vol point
    double thetaPerDay = 0.0;  // per calendar day
    double rho = 0.0;          // per 1 rate point
};

class Greeks {
public:
    // Analytic derivatives of the Black-Scholes-Merton formula.
    static GreeksResult closedForm(const OptionParams& p, OptionType type);

    // Independent numerical check: central finite differences on the
    // Black-Scholes price. Slower (2 pricings per Greek) — exists to
    // VERIFY closedForm, not to replace it.
    static GreeksResult finiteDifference(const OptionParams& p, OptionType type);

    // Largest absolute disagreement across the five Greeks.
    static double maxAbsDifference(const GreeksResult& a, const GreeksResult& b);

    // Computes both versions; assert()s agreement within 1e-4 in debug
    // builds. Returns the max difference so release-mode tests can check
    // it explicitly too.
    static double verify(const OptionParams& p, OptionType type);
};

}  // namespace pricer
