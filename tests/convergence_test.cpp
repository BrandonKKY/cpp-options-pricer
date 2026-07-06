//
// convergence_test.cpp — the regression gate for this project.
//
// Three independent implementations (closed form, binomial tree, Monte
// Carlo) price the SAME options. They share no numerical code beyond the
// input structs, so agreement across many parameter regimes is the
// project's proof of correctness:
//
//   1. Monte Carlo must land within 3 standard errors of Black-Scholes
//      (a statistical convergence check — 3 sigma ~ 99.7% band).
//   2. The 500-step binomial tree must land within $0.01 of Black-Scholes
//      (a deterministic numerical convergence check, European only —
//      American has no closed form to compare against).
//   3. The implied-vol solver must round-trip: price with a known sigma,
//      invert the price, recover sigma to within 1e-6.
//   4. Closed-form Greeks must match finite-difference Greeks within 1e-4.
//   5. American-exercise sanity: early exercise adds value to puts, adds
//      nothing to calls on a non-dividend payer, and Longstaff-Schwartz
//      agrees with the tree.
//
// All of it runs across 5 parameter sets (ATM / ITM / OTM, short- and
// long-dated, with and without dividends), calls AND puts, so convergence
// is demonstrated as a property of the implementations, not a coincidence
// of one lucky parameter choice.
//
// Exits non-zero on any failure — wire it into CI as the merge gate.
//

#include "BlackScholes.hpp"
#include "BinomialTree.hpp"
#include "Greeks.hpp"
#include "ImpliedVol.hpp"
#include "MonteCarlo.hpp"

#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace pricer;

namespace {

struct CheckResult {
    std::string name;
    bool pass;
    std::string details;
};

std::vector<CheckResult> g_checks;

void record(const std::string& name, bool pass, const std::string& details) {
    g_checks.push_back({name, pass, details});
}

std::string fmt(double v, int prec = 6) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(prec) << v;
    return os.str();
}

struct ParamSet {
    const char* label;
    OptionParams p;
};

const char* typeName(OptionType t) {
    return t == OptionType::CALL ? "CALL" : "PUT ";
}

// Fixed seed: makes the Monte Carlo checks deterministic. With a random
// seed a correct implementation would still land outside 3 standard errors
// ~0.3% of the time per check — a flaky gate is worse than a pinned one.
constexpr std::uint64_t kSeed = 42;

void runConvergenceChecks(const ParamSet& set) {
    for (OptionType type : {OptionType::CALL, OptionType::PUT}) {
        const std::string tag = std::string(set.label) + " " + typeName(type);

        const PricingResult bs = BlackScholes::price(set.p, type);

        // --- Monte Carlo within 3 standard errors of Black-Scholes ---
        MonteCarloConfig cfg;
        cfg.numPaths = 100'000;
        cfg.seed = kSeed;
        const PricingResult mc =
            MonteCarlo(cfg).price(set.p, type, ExerciseStyle::EUROPEAN);
        {
            const double diff = std::fabs(mc.price - bs.price);
            const double band = 3.0 * mc.standardError.value();
            record(tag + " | MC within 3 SE of BS", diff <= band,
                   "BS=" + fmt(bs.price, 4) + " MC=" + fmt(mc.price, 4) +
                   " |diff|=" + fmt(diff, 4) + " 3SE=" + fmt(band, 4));
        }

        // --- Binomial tree within $0.01 of Black-Scholes (European) ---
        const PricingResult tree =
            BinomialTree(500).price(set.p, type, ExerciseStyle::EUROPEAN);
        {
            const double diff = std::fabs(tree.price - bs.price);
            record(tag + " | Tree(500) within 0.01 of BS", diff <= 0.01,
                   "BS=" + fmt(bs.price, 4) + " Tree=" + fmt(tree.price, 4) +
                   " |diff|=" + fmt(diff, 6));
        }

        // --- Implied vol round-trip: BS price back to the input sigma ---
        {
            const ImpliedVolResult iv =
                ImpliedVol::solve(set.p, type, bs.price);
            const double diff = std::fabs(iv.impliedVol - set.p.volatility);
            record(tag + " | IV round-trip within 1e-6", diff <= 1e-6,
                   "true=" + fmt(set.p.volatility, 6) +
                   " solved=" + fmt(iv.impliedVol, 8) +
                   " iters=" + std::to_string(iv.iterations) +
                   (iv.usedBisectionFallback ? " (bisection)" : " (newton)"));
        }

        // --- Closed-form Greeks vs finite differences ---
        {
            const double maxDiff = Greeks::verify(set.p, type);
            record(tag + " | Greeks closed-form vs FD within 1e-4",
                   maxDiff <= 1e-4, "max |closed-FD|=" + fmt(maxDiff, 9));
        }
    }
}

void runAmericanChecks() {
    // ATM 1y — the canonical parameter set.
    OptionParams atm{100.0, 100.0, 0.05, 0.20, 1.0, 0.0};
    // ITM put (spot below strike) — where early exercise matters most.
    OptionParams itmPut{90.0, 100.0, 0.05, 0.20, 1.0, 0.0};

    const BinomialTree tree(500);

    // American put must be worth at least the European put: the right to
    // exercise early can only ADD value (it is an extra option).
    for (const auto& [label, p] : {std::pair<const char*, OptionParams>
                                       {"ATM 1y", atm}, {"ITM put", itmPut}}) {
        const double eu = tree.price(p, OptionType::PUT,
                                     ExerciseStyle::EUROPEAN).price;
        const double am = tree.price(p, OptionType::PUT,
                                     ExerciseStyle::AMERICAN).price;
        record(std::string(label) +
               " PUT  | American premium >= European (tree)",
               am >= eu - 1e-12,
               "Eu=" + fmt(eu, 4) + " Am=" + fmt(am, 4) +
               " premium=" + fmt(am - eu, 4));
    }

    // American CALL on a non-dividend payer: early exercise is NEVER optimal
    // (exercising forfeits remaining time value and pays the strike early),
    // so the tree's American and European prices must coincide exactly.
    {
        const double eu = tree.price(atm, OptionType::CALL,
                                     ExerciseStyle::EUROPEAN).price;
        const double am = tree.price(atm, OptionType::CALL,
                                     ExerciseStyle::AMERICAN).price;
        record("ATM 1y CALL | American == European when q=0 (tree)",
               std::fabs(am - eu) <= 1e-9,
               "Eu=" + fmt(eu, 6) + " Am=" + fmt(am, 6) +
               " |diff|=" + fmt(std::fabs(am - eu), 12));
    }

    // Longstaff-Schwartz vs the tree's American price. LSM is a statistical
    // estimate of a (slightly) suboptimal exercise policy, so the tolerance
    // is 3 standard errors plus a small bias allowance.
    MonteCarloConfig cfg;
    cfg.numPaths = 100'000;
    cfg.numTimeSteps = 50;
    cfg.seed = kSeed;
    const MonteCarlo mc(cfg);
    for (const auto& [label, p] : {std::pair<const char*, OptionParams>
                                       {"ATM 1y", atm}, {"ITM put", itmPut}}) {
        const PricingResult lsm =
            mc.price(p, OptionType::PUT, ExerciseStyle::AMERICAN);
        const double treeAm = tree.price(p, OptionType::PUT,
                                         ExerciseStyle::AMERICAN).price;
        const double diff = std::fabs(lsm.price - treeAm);
        const double tol = 3.0 * lsm.standardError.value() + 0.02;
        record(std::string(label) + " PUT  | LSM matches tree American",
               diff <= tol,
               "Tree=" + fmt(treeAm, 4) + " LSM=" + fmt(lsm.price, 4) +
               " +/-" + fmt(lsm.standardError.value(), 4) +
               " |diff|=" + fmt(diff, 4) + " tol=" + fmt(tol, 4));
    }
}

void runEdgeCaseChecks() {
    // A market price below discounted intrinsic value admits no implied
    // vol — the solver must refuse loudly, not return garbage.
    {
        OptionParams p{110.0, 100.0, 0.05, 0.20, 1.0, 0.0};
        bool threw = false;
        try {
            ImpliedVol::solve(p, OptionType::CALL, 5.0);  // intrinsic ~ 14.88
        } catch (const std::domain_error&) {
            threw = true;
        }
        record("Edge | IV solver rejects price below intrinsic", threw,
               threw ? "threw std::domain_error as required"
                     : "accepted an arbitrage-violating price");
    }

    // Invalid inputs must be rejected at the door with a clear exception.
    {
        OptionParams bad{-5.0, 100.0, 0.05, 0.20, 1.0, 0.0};
        bool threw = false;
        try {
            BlackScholes::price(bad, OptionType::CALL);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        record("Edge | negative spot rejected", threw,
               threw ? "threw std::invalid_argument as required"
                     : "accepted a negative spot price");
    }
}

}  // namespace

int main() {
    std::cout << "=== cpp-options-pricer convergence test ===\n"
              << "Cross-validating three independent pricing methods,\n"
              << "MC: 100,000 paths (seed 42) | Tree: 500 steps\n\n";

    // Five regimes: at/in/out of the money, short- and long-dated, the
    // last with a dividend yield so the q-terms are exercised too. Each
    // runs both call and put.
    const std::vector<ParamSet> sets = {
        {"ATM 1y      ", {100.0, 100.0, 0.05, 0.20, 1.0, 0.0}},
        {"ITM-call 1y ", {110.0, 100.0, 0.05, 0.20, 1.0, 0.0}},
        {"OTM-call 1y ", { 90.0, 100.0, 0.05, 0.20, 1.0, 0.0}},
        {"Short 1m    ", {100.0, 100.0, 0.05, 0.25, 1.0 / 12.0, 0.0}},
        {"Long 3y div ", {100.0, 100.0, 0.04, 0.30, 3.0, 0.02}},
    };

    try {
        for (const auto& s : sets) runConvergenceChecks(s);
        runAmericanChecks();
        runEdgeCaseChecks();
    } catch (const std::exception& e) {
        std::cerr << "FATAL: unexpected exception: " << e.what() << "\n";
        return 2;
    }

    // --- Report ---
    std::size_t failures = 0;
    std::cout << std::left << std::setw(58) << "Check" << std::setw(8)
              << "Result" << "Details\n"
              << std::string(140, '-') << "\n";
    for (const auto& c : g_checks) {
        if (!c.pass) ++failures;
        std::cout << std::left << std::setw(58) << c.name << std::setw(8)
                  << (c.pass ? "PASS" : "FAIL") << c.details << "\n";
    }
    std::cout << std::string(140, '-') << "\n";

    if (failures == 0) {
        std::cout << "ALL " << g_checks.size() << " CHECKS PASSED\n";
        return 0;
    }
    std::cout << failures << " OF " << g_checks.size() << " CHECKS FAILED\n";
    return 1;
}
