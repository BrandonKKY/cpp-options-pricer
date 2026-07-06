//
// benchmark_main.cpp — timing characteristics of the three pricing methods.
//
// What this demonstrates beyond raw numbers:
//  * Black-Scholes is O(1) — millions of prices per second. This is why
//    closed forms are used everywhere they apply (risk scans, vol surface
//    fitting, real-time quoting).
//  * The binomial tree is O(N^2) in step count — the table verifies the
//    measured scaling against the theoretical ratio, not just asserts it.
//  * Monte Carlo is O(paths) with a large constant — the price you pay for
//    its flexibility, reported here as paths/second throughput.
//
// Build in Release; an unoptimized build is 10-100x slower and meaningless
// as a benchmark.
//

#include "BlackScholes.hpp"
#include "BinomialTree.hpp"
#include "MonteCarlo.hpp"

#include <chrono>
#include <iomanip>
#include <iostream>
#include <vector>

using namespace pricer;
using Clock = std::chrono::steady_clock;

namespace {

double elapsedMs(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

}  // namespace

int main() {
    std::cout << "=== cpp-options-pricer benchmarks (Release build) ===\n\n";
    std::cout << std::fixed;

    const OptionParams base{100.0, 100.0, 0.05, 0.20, 1.0, 0.0};

    // ------------------------------------------------------------------
    // 1. Black-Scholes: 1,000,000 closed-form prices.
    // The spot is varied per iteration and the prices are accumulated into
    // a printed checksum — both defeat the optimizer folding the loop into
    // a single computation (which would benchmark nothing).
    // ------------------------------------------------------------------
    {
        constexpr int kN = 1'000'000;
        OptionParams p = base;
        double checksum = 0.0;
        const auto t0 = Clock::now();
        for (int i = 0; i < kN; ++i) {
            p.spot = 80.0 + 0.04 * (i % 1001);  // sweeps spots 80..120
            checksum += BlackScholes::priceRaw(p, OptionType::CALL);
        }
        const double ms = elapsedMs(t0);
        std::cout << "Black-Scholes closed form\n"
                  << "  1,000,000 prices in " << std::setprecision(1) << ms
                  << " ms  ->  " << std::setprecision(0)
                  << (kN / ms * 1000.0) << " prices/sec ("
                  << std::setprecision(1) << (ms * 1e6 / kN)
                  << " ns per price)\n"
                  << "  [checksum " << std::setprecision(2) << checksum
                  << " -- printed so the optimizer cannot delete the loop]\n\n";
    }

    // ------------------------------------------------------------------
    // 2. Monte Carlo: European 100k paths, then American LSM 100k x 50.
    // ------------------------------------------------------------------
    {
        MonteCarloConfig cfg;
        cfg.numPaths = 100'000;
        cfg.seed = 42;
        const MonteCarlo mc(cfg);

        const PricingResult eu =
            mc.price(base, OptionType::CALL, ExerciseStyle::EUROPEAN);
        std::cout << "Monte Carlo (European, antithetic variates)\n"
                  << "  " << eu.pathsUsed << " paths in "
                  << std::setprecision(1) << eu.computeTimeMs << " ms  ->  "
                  << std::setprecision(0)
                  << (static_cast<double>(eu.pathsUsed) / eu.computeTimeMs * 1000.0)
                  << " paths/sec\n"
                  << "  price " << std::setprecision(4) << eu.price << " +/- "
                  << eu.standardError.value() << "\n\n";

        const PricingResult am =
            mc.price(base, OptionType::PUT, ExerciseStyle::AMERICAN);
        std::cout << "Monte Carlo (American put, Longstaff-Schwartz)\n"
                  << "  " << am.pathsUsed << " paths x " << am.stepsUsed
                  << " exercise dates in " << std::setprecision(1)
                  << am.computeTimeMs << " ms\n"
                  << "  price " << std::setprecision(4) << am.price << " +/- "
                  << am.standardError.value() << "\n\n";
    }

    // ------------------------------------------------------------------
    // 3. Binomial tree: scaling with step count. Doubling steps should
    // roughly quadruple the time (O(N^2) node updates). Small step counts
    // are repeated and averaged so the timer resolution doesn't dominate.
    // ------------------------------------------------------------------
    {
        struct Row { std::size_t steps; int reps; double euMs; double amMs; };
        std::vector<Row> rows = {
            {100, 400, 0, 0}, {500, 40, 0, 0}, {1000, 10, 0, 0}, {5000, 3, 0, 0}};

        double sink = 0.0;  // consumed below so the loops cannot be elided
        for (auto& row : rows) {
            const BinomialTree tree(row.steps);
            // Untimed warm-up: faults in the freshly allocated arrays and
            // warms the caches, so a single timed rep isn't polluted by
            // one-off startup costs.
            sink += tree.price(base, OptionType::CALL,
                               ExerciseStyle::EUROPEAN).price;
            auto t0 = Clock::now();
            for (int i = 0; i < row.reps; ++i)
                sink += tree.price(base, OptionType::CALL,
                                   ExerciseStyle::EUROPEAN).price;
            row.euMs = elapsedMs(t0) / row.reps;

            t0 = Clock::now();
            for (int i = 0; i < row.reps; ++i)
                sink += tree.price(base, OptionType::PUT,
                                   ExerciseStyle::AMERICAN).price;
            row.amMs = elapsedMs(t0) / row.reps;
        }

        std::cout << "Binomial tree scaling (per single pricing, averaged)\n"
                  << "  " << std::left << std::setw(8) << "steps"
                  << std::setw(16) << "European (ms)"
                  << std::setw(16) << "American (ms)"
                  << std::setw(18) << "measured x-prev"
                  << "O(N^2) predicts\n";
        for (std::size_t i = 0; i < rows.size(); ++i) {
            std::cout << "  " << std::left << std::setw(8) << rows[i].steps
                      << std::setw(16) << std::setprecision(3) << rows[i].euMs
                      << std::setw(16) << rows[i].amMs;
            if (i == 0) {
                std::cout << std::setw(18) << "-" << "-\n";
            } else {
                const double ratio = rows[i].euMs / rows[i - 1].euMs;
                const double expected =
                    static_cast<double>(rows[i].steps * rows[i].steps) /
                    static_cast<double>(rows[i - 1].steps * rows[i - 1].steps);
                std::cout << std::setw(18) << std::setprecision(1) << ratio
                          << std::setprecision(1) << expected << "x\n";
            }
        }
        std::cout << "  [sink " << std::setprecision(2) << sink << "]\n";
    }

    return 0;
}
