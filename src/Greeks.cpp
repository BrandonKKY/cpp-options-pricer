#include "Greeks.hpp"

#include "BlackScholes.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace pricer {

GreeksResult Greeks::closedForm(const OptionParams& p, OptionType type) {
    p.validate();

    const double S = p.spot, K = p.strike, r = p.riskFreeRate;
    const double q = p.dividendYield, sig = p.volatility, T = p.timeToExpiry;

    const double sqrtT = std::sqrt(T);
    const double D1 = BlackScholes::d1(p);
    const double D2 = D1 - sig * sqrtT;
    const double expQT = std::exp(-q * T);  // dividend discount on the spot leg
    const double expRT = std::exp(-r * T);  // rate discount on the strike leg
    const double pdfD1 = BlackScholes::normPdf(D1);

    GreeksResult g;

    if (type == OptionType::CALL) {
        // delta_call = e^(-qT) * Phi(d1)
        g.delta = expQT * BlackScholes::normCdf(D1);
        // theta (per YEAR) = -S*e^(-qT)*phi(d1)*sigma/(2*sqrt(T))   [time-value melt]
        //                    - r*K*e^(-rT)*Phi(d2)                  [strike leg accrues]
        //                    + q*S*e^(-qT)*Phi(d1)                  [dividend leg accrues]
        const double thetaPerYear =
            -S * expQT * pdfD1 * sig / (2.0 * sqrtT)
            - r * K * expRT * BlackScholes::normCdf(D2)
            + q * S * expQT * BlackScholes::normCdf(D1);
        g.thetaPerDay = thetaPerYear / 365.0;
        // rho_call = K*T*e^(-rT)*Phi(d2), reported per 1% rate move
        g.rho = K * T * expRT * BlackScholes::normCdf(D2) / 100.0;
    } else {
        // delta_put = e^(-qT) * (Phi(d1) - 1)  — negative: puts gain when spot falls
        g.delta = expQT * (BlackScholes::normCdf(D1) - 1.0);
        const double thetaPerYear =
            -S * expQT * pdfD1 * sig / (2.0 * sqrtT)
            + r * K * expRT * BlackScholes::normCdf(-D2)
            - q * S * expQT * BlackScholes::normCdf(-D1);
        g.thetaPerDay = thetaPerYear / 365.0;
        // rho_put = -K*T*e^(-rT)*Phi(-d2), per 1% rate move
        g.rho = -K * T * expRT * BlackScholes::normCdf(-D2) / 100.0;
    }

    // Gamma and vega are IDENTICAL for calls and puts (both follow from
    // put-call parity: C - P is linear in S, so second derivatives and
    // vol derivatives match).
    //   gamma = e^(-qT) * phi(d1) / (S * sigma * sqrt(T))
    g.gamma = expQT * pdfD1 / (S * sig * sqrtT);
    //   vega  = S * e^(-qT) * phi(d1) * sqrt(T), reported per 1 vol point
    g.vega = S * expQT * pdfD1 * sqrtT / 100.0;

    return g;
}

GreeksResult Greeks::finiteDifference(const OptionParams& p, OptionType type) {
    p.validate();

    // Central differences: f'(x) ~ [f(x+h) - f(x-h)] / (2h), accurate to
    // O(h^2). Bump sizes balance truncation error (wants small h) against
    // floating-point cancellation (wants large h); relative bumps keep the
    // scheme scale-independent.
    auto priceAt = [type](const OptionParams& params) {
        return BlackScholes::priceRaw(params, type);
    };

    GreeksResult g;
    OptionParams up = p, dn = p;

    // Delta: bump spot by 1bp of itself.
    const double hS = p.spot * 1e-4;
    up = p; up.spot += hS;
    dn = p; dn.spot -= hS;
    g.delta = (priceAt(up) - priceAt(dn)) / (2.0 * hS);

    // Gamma: second central difference, [f(x+h) - 2f(x) + f(x-h)] / h^2.
    // Larger bump than delta's — dividing by h^2 amplifies rounding noise,
    // so the balance point sits at a coarser h.
    const double hG = p.spot * 1e-3;
    up = p; up.spot += hG;
    dn = p; dn.spot -= hG;
    g.gamma = (priceAt(up) - 2.0 * priceAt(p) + priceAt(dn)) / (hG * hG);

    // Vega: bump volatility; scale to per-1-vol-point to match closedForm.
    const double hV = 1e-5;
    up = p; up.volatility += hV;
    dn = p; dn.volatility -= hV;
    g.vega = (priceAt(up) - priceAt(dn)) / (2.0 * hV) / 100.0;

    // Theta: theta measures value lost as time PASSES, i.e. -dP/dT
    // (T is time REMAINING, which shrinks as the clock runs). Guard the
    // down-bump so a very short-dated option never goes to T <= 0.
    const double hT = std::min(1e-5, 0.5 * p.timeToExpiry);
    up = p; up.timeToExpiry += hT;
    dn = p; dn.timeToExpiry -= hT;
    g.thetaPerDay = -(priceAt(up) - priceAt(dn)) / (2.0 * hT) / 365.0;

    // Rho: bump the risk-free rate; per-1%-point scaling as above.
    const double hR = 1e-5;
    up = p; up.riskFreeRate += hR;
    dn = p; dn.riskFreeRate -= hR;
    g.rho = (priceAt(up) - priceAt(dn)) / (2.0 * hR) / 100.0;

    return g;
}

double Greeks::maxAbsDifference(const GreeksResult& a, const GreeksResult& b) {
    double m = std::fabs(a.delta - b.delta);
    m = std::max(m, std::fabs(a.gamma - b.gamma));
    m = std::max(m, std::fabs(a.vega - b.vega));
    m = std::max(m, std::fabs(a.thetaPerDay - b.thetaPerDay));
    m = std::max(m, std::fabs(a.rho - b.rho));
    return m;
}

double Greeks::verify(const OptionParams& p, OptionType type) {
    const GreeksResult cf = closedForm(p, type);
    const GreeksResult fd = finiteDifference(p, type);
    const double maxDiff = maxAbsDifference(cf, fd);
    // Debug builds hard-stop on disagreement: the closed forms and the
    // numerical derivatives are independent computations, so a mismatch
    // means one of them has a real bug, not a tolerance problem.
    assert(maxDiff < 1e-4 &&
           "closed-form Greeks disagree with finite differences");
    return maxDiff;
}

}  // namespace pricer
