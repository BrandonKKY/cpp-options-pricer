//
// main.cpp — command-line demo: price one option three ways, show the
// Greeks, and (optionally) back out implied volatility from a market price.
//
//   pricer_demo                                # sensible ATM defaults
//   pricer_demo --spot 105 --strike 100 --vol 0.25 --time 0.5 --type put
//   pricer_demo --market 10.50                 # adds the implied-vol solve
//   pricer_demo --style american --type put    # early-exercise pricing
//

#include "BlackScholes.hpp"
#include "BinomialTree.hpp"
#include "Greeks.hpp"
#include "ImpliedVol.hpp"
#include "MonteCarlo.hpp"

#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>

using namespace pricer;

namespace {

void printUsage() {
    std::cout <<
        "Usage: pricer_demo [options]\n"
        "  --spot X      underlying price        (default 100)\n"
        "  --strike X    strike price            (default 100)\n"
        "  --rate X      risk-free rate, decimal (default 0.05)\n"
        "  --vol X       volatility, decimal     (default 0.20)\n"
        "  --time X      years to expiry         (default 1.0)\n"
        "  --div X       dividend yield, decimal (default 0.0)\n"
        "  --type T      call | put              (default call)\n"
        "  --style S     european | american     (default european)\n"
        "  --market X    observed market price -> solve implied vol\n"
        "  --paths N     Monte Carlo paths       (default 100000)\n"
        "  --steps N     binomial tree steps     (default 500)\n"
        "  --seed N      MC seed; 'random' for OS entropy (default 42,\n"
        "                fixed so demo output is reproducible)\n";
}

}  // namespace

int main(int argc, char** argv) {
    OptionParams p{100.0, 100.0, 0.05, 0.20, 1.0, 0.0};
    OptionType type = OptionType::CALL;
    ExerciseStyle style = ExerciseStyle::EUROPEAN;
    std::optional<double> marketPrice;
    MonteCarloConfig mcCfg;
    mcCfg.seed = 42;  // reproducible demo output; --seed random overrides
    std::size_t treeSteps = 500;

    try {
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--help" || arg == "-h") { printUsage(); return 0; }
            if (i + 1 >= argc)
                throw std::invalid_argument("missing value after " + arg);
            const std::string val = argv[++i];

            if      (arg == "--spot")   p.spot = std::stod(val);
            else if (arg == "--strike") p.strike = std::stod(val);
            else if (arg == "--rate")   p.riskFreeRate = std::stod(val);
            else if (arg == "--vol")    p.volatility = std::stod(val);
            else if (arg == "--time")   p.timeToExpiry = std::stod(val);
            else if (arg == "--div")    p.dividendYield = std::stod(val);
            else if (arg == "--market") marketPrice = std::stod(val);
            else if (arg == "--paths")  mcCfg.numPaths = std::stoul(val);
            else if (arg == "--steps")  treeSteps = std::stoul(val);
            else if (arg == "--seed") {
                if (val == "random") mcCfg.seed = std::nullopt;
                else mcCfg.seed = std::stoull(val);
            }
            else if (arg == "--type") {
                if (val == "call") type = OptionType::CALL;
                else if (val == "put") type = OptionType::PUT;
                else throw std::invalid_argument("--type must be call or put");
            }
            else if (arg == "--style") {
                if (val == "european") style = ExerciseStyle::EUROPEAN;
                else if (val == "american") style = ExerciseStyle::AMERICAN;
                else throw std::invalid_argument(
                    "--style must be european or american");
            }
            else throw std::invalid_argument("unknown option: " + arg);
        }
        p.validate();
    } catch (const std::exception& e) {
        std::cerr << "Argument error: " << e.what() << "\n\n";
        printUsage();
        return 1;
    }

    const bool american = (style == ExerciseStyle::AMERICAN);
    std::cout << std::fixed << std::setprecision(2)
              << "=== Options Pricing Engine ===\n"
              << "Option: " << (american ? "American" : "European") << " "
              << (type == OptionType::CALL ? "Call" : "Put")
              << " | Spot: " << p.spot << " | Strike: " << p.strike
              << " |\n        Rate: " << p.riskFreeRate * 100.0
              << "% | Vol: " << p.volatility * 100.0
              << "% | Time: " << p.timeToExpiry << "y"
              << " | Div yield: " << p.dividendYield * 100.0 << "%\n\n";

    try {
        // Black-Scholes only prices European exercise; for an American
        // option it is still printed as the European reference value the
        // numerical methods' early-exercise premium can be read against.
        const PricingResult bs = BlackScholes::price(p, type);
        const PricingResult mc = MonteCarlo(mcCfg).price(p, type, style);
        const PricingResult tree = BinomialTree(treeSteps).price(p, type, style);

        std::cout << std::setprecision(4)
                  << "Black-Scholes Price:  $" << bs.price
                  << (american ? "  (European reference -- closed form "
                                 "cannot price early exercise)"
                               : "")
                  << "  (" << std::setprecision(4) << bs.computeTimeMs << "ms)\n"
                  << std::setprecision(4)
                  << "Monte Carlo Price:    $" << mc.price << "  +/- "
                  << mc.standardError.value() << "  (" << mc.pathsUsed
                  << " paths, " << std::setprecision(1) << mc.computeTimeMs
                  << "ms)" << (american ? "  [Longstaff-Schwartz]" : "") << "\n"
                  << std::setprecision(4)
                  << "Binomial Tree Price:  $" << tree.price << "  ("
                  << tree.stepsUsed << " steps, " << std::setprecision(1)
                  << tree.computeTimeMs << "ms)\n\n";

        const GreeksResult g = Greeks::closedForm(p, type);
        std::cout << std::setprecision(4)
                  << "Greeks (Black-Scholes closed form"
                  << (american ? ", European" : "") << "):\n"
                  << "  Delta:  " << g.delta
                  << "     (price move per $1 spot move)\n"
                  << "  Gamma:  " << g.gamma
                  << "     (delta move per $1 spot move)\n"
                  << "  Vega:   " << g.vega
                  << "     (price move per 1% vol move)\n"
                  << "  Theta:  " << g.thetaPerDay << "    per day\n"
                  << "  Rho:    " << g.rho
                  << "     (price move per 1% rate move)\n";

        if (marketPrice) {
            std::cout << "\nImplied Vol Solver:\n";
            try {
                const ImpliedVolResult iv =
                    ImpliedVol::solve(p, type, *marketPrice);
                std::cout << std::setprecision(2) << "  Market Price: $"
                          << *marketPrice << "  ->  Implied Vol: "
                          << iv.impliedVol * 100.0 << "%  ("
                          << iv.iterations << " iterations"
                          << (iv.usedBisectionFallback
                                  ? ", bisection fallback" : "")
                          << ")\n";
            } catch (const std::domain_error& e) {
                std::cout << "  No implied vol exists for this price:\n  "
                          << e.what() << "\n";
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "Pricing error: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
