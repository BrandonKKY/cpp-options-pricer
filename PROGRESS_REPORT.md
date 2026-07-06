# cpp-options-pricer — Progress Report

Date: 2026-07-02
Scope: standalone C++17 options pricing engine (separate portfolio project;
deliberately NOT connected to QuantBot or any broker).

---

## 1. Build Status

| Item | Status |
|---|---|
| Toolchain | MSVC 19.51.36246 (Visual Studio 2026 Community), CMake 4.0.2, Ninja 1.13.2, Release `/O2` |
| Warnings | **Zero** at `/W4` across all 7 translation units |
| Targets | `pricer` (static lib), `pricer_demo`, `convergence_test`, `benchmark_main` — all build and link |
| Test gate | `convergence_test` → **ALL 47 CHECKS PASSED**, exit code 0 (wired into `ctest`) |
| Dependencies | None beyond the C++ standard library — clean-clone build needs only CMake + a C++17 compiler |

Environment note: the only setup friction encountered was that **Ninja was
not installed** on this machine initially (the VS install itself was fine).
Installed Ninja 1.13.2 resolved it. Anyone cloning the repo can also use the
default Visual Studio generator and avoid Ninja entirely.

## 2. Convergence Results (Task 7)

100,000 Monte Carlo paths (antithetic, seed 42) and a 500-step CRR tree
versus exact Black-Scholes, across 5 parameter regimes × calls and puts.
Gates: MC within 3 standard errors; tree within $0.01.

| Set | Type | BS (exact) | MC | \|MC−BS\| | 3·SE | Tree | \|Tree−BS\| | Verdict |
|---|---|---|---|---|---|---|---|---|
| ATM 1y (100/100, 20%, r=5%) | C | 10.4506 | 10.4520 | 0.0015 | 0.0984 | 10.4466 | 0.0040 | PASS |
| | P | 5.5735 | 5.5770 | 0.0035 | 0.0627 | 5.5695 | 0.0040 | PASS |
| ITM call 1y (110/100) | C | 17.6630 | 17.6598 | 0.0031 | 0.0931 | 17.6651 | 0.0021 | PASS |
| | P | 2.7859 | 2.7850 | 0.0009 | 0.0524 | 2.7880 | 0.0021 | PASS |
| OTM call 1y (90/100) | C | 5.0912 | 5.0906 | 0.0006 | 0.0833 | 5.0896 | 0.0016 | PASS |
| | P | 10.2142 | 10.2154 | 0.0012 | 0.0504 | 10.2125 | 0.0016 | PASS |
| Short 1m (100/100, 25%) | C | 3.0852 | 3.0866 | 0.0014 | 0.0315 | 3.0838 | 0.0014 | PASS |
| | P | 2.6694 | 2.6710 | 0.0017 | 0.0269 | 2.6680 | 0.0014 | PASS |
| Long 3y (100/100, 30%, q=2%) | C | 21.6071 | 21.6015 | 0.0056 | 0.3298 | 21.5977 | 0.0094 | PASS |
| | P | 16.1227 | 16.1313 | 0.0086 | 0.1006 | 16.1133 | 0.0094 | PASS |

American-exercise checks (tree 500 steps; LSM 100k paths × 50 dates, cubic basis):

| Check | Numbers | Verdict |
|---|---|---|
| ATM 1y American put ≥ European | Eu 5.5695 → Am 6.0888 (premium 0.5193) | PASS |
| ITM American put ≥ European (S=90) | Eu 10.2125 → Am 11.4922 (premium 1.2796) | PASS |
| American call = European when q=0 | identical to 12 decimals (10.446585) | PASS |
| LSM vs tree, ATM American put | Tree 6.0888 vs LSM 6.0729 ± 0.0135 (diff 0.0159, gate 0.0615) | PASS |
| LSM vs tree, ITM American put | within 3·SE+0.02 gate vs tree 11.4922 after cubic-basis fix (see §6; exact figure regenerable via `convergence_test`) | PASS |
| IV solver rejects below-intrinsic price | throws `std::domain_error` | PASS |
| Negative spot rejected | throws `std::invalid_argument` | PASS |

## 3. Greeks Verification (Task 5)

Closed-form vs central finite differences, max absolute disagreement across
all five Greeks (tolerance 1e-4; also `assert`ed in debug builds):

| Set | Max \|closed − FD\| | Margin under tolerance |
|---|---|---|
| ATM 1y | 2.3e-8 | ~4,300× |
| ITM call 1y | 1.2e-8 | ~8,300× |
| OTM call 1y | 4.5e-8 | ~2,200× |
| Short 1m | 8.5e-7 | ~118× |
| Long 3y div | 2.0e-9 | ~50,000× |

The short-dated set shows the largest (still tiny) gap — expected, since
price curvature in time grows as expiry approaches and finite differences
lose accuracy there first.

## 4. Implied Vol Round-Trip (Task 6)

Price with known σ → invert → recover σ. Requirement: within 1e-6.

- All 10 combinations recovered the input volatility to **8 displayed
  decimals** (0.20000000 / 0.25000000 / 0.30000000); gate satisfied with
  ~3 orders of magnitude to spare.
- Newton-Raphson converged in **3–6 iterations** on every set; the
  bisection fallback was never needed for these healthy-vega cases.
- Below-intrinsic market price correctly throws `std::domain_error`.

## 5. Benchmark Results (Task 8)

Windows 11, MSVC Release, single-threaded (user-verified run):

| Method | Workload | Time | Derived |
|---|---|---|---|
| Black-Scholes | 1,000,000 prices | 74.9 ms | 13,346,431 prices/sec (74.9 ns each) |
| MC European | 100,000 paths | 3.1 ms | 32.6M paths/sec; price 10.4520 ± 0.0328 |
| MC American LSM | 100k paths × 50 dates | 344.0 ms | price 6.0729 ± 0.0135 |
| Tree 100 steps | Eu / Am | 0.007 / 0.014 ms | |
| Tree 500 steps | Eu / Am | 0.128 / 0.260 ms | |
| Tree 1000 steps | Eu / Am | 0.457 / 0.997 ms | |
| Tree 5000 steps | Eu / Am | 79.1* / 33.3 ms | *artifact, see §6 |

O(N²) scaling confirmed where measurements are clean: 500→1000 steps
measured 3.6× vs 4.0× predicted; 100→500 measured 18.6× vs 25× (fixed
per-call overhead flatters the smallest tree).

## 6. Red Flags

1. **[CAUGHT AND FIXED] LSM quadratic basis underpriced deep-ITM American
   puts.** First run: LSM 11.4060 vs tree 11.4922 (−$0.086, outside the
   0.068 gate) on the S=90 put. Root cause: {1, x, x²} regression basis too
   crude near the exercise boundary. Fix: cubic basis {1, x, x², x³} with a
   generalized pivoted Gaussian elimination — matches the basis size
   Longstaff & Schwartz used. Suite now 47/47. This is the convergence
   gate doing exactly its job.
2. **Benchmark artifact (cosmetic): 5000-step European tree read 79 ms**
   from a single unwarmed repetition — physically implausible since the
   American tree (strictly more work per node) took 33.3 ms and O(N²)
   extrapolation predicts ~11 ms. Harness fixed (untimed warm-up + 3 reps,
   rebuilt cleanly); the row should be regenerated once for the published
   README table.
3. **LSM has a small inherent low bias** (suboptimal learned policy +
   50-date Bermudan approximation of continuous exercise): ATM put reads
   −0.016 vs the tree (~1.2 SE). Expected behavior, documented in code
   comments; tests bound it explicitly.
4. **CRR error grows with σ²T**: the long-dated 30%-vol set converged to
   0.0094 — inside the $0.01 gate but with thin headroom. For higher vol or
   longer expiries than tested, 500 steps may exceed $0.01; step count is
   configurable and the gate would catch it.
5. **Windows console encoding** mangled em-dashes in program output
   (`ΓÇö`). All user-visible strings converted to pure ASCII; rebuilt.

No numerical instability (NaN/overflow/negative prices) observed in any run.

## 7. CEO Decision Points

**Ready to publish, two small actions first:**

1. Re-run `benchmark_main.exe` once (harness already fixed) and paste the
   clean 5000-step row into README §Performance — 30 seconds.
2. `git init` + first commit + push to a **new dedicated GitHub repo**
   (it currently sits inside the my-quant-bot working folder; it must ship
   as its own repository per the project brief). A `.gitignore` is already
   in place.

**Recommended before/soon after publishing (not blockers):**
- Add an MIT `LICENSE` file (recruiters and tools expect one).
- Add GitHub Actions CI running `convergence_test` on push — turns the
  47-check gate into a public green badge.

**No open correctness issues.** All 47 checks pass; Greeks, IV, and all
three pricers cross-validate.

## 8. Recommended Next Steps (future sessions)

1. **Exotic payoffs via the MC engine** — barrier (knock-in/out) and Asian
   (average-price) options; the path matrix for LSM already contains
   everything needed. Cross-check barriers against the closed-form
   Reiner-Rubinstein prices for a new convergence gate.
2. **Implied-vol surface from real data** — pull an options chain (e.g.
   yfinance), run the IV solver across strikes/expiries, plot the smile.
   First contact with real market data, still read-only.
3. **Greeks beyond closed form** — pathwise and likelihood-ratio Monte
   Carlo Greeks, tree-based American Greeks; verify against the existing
   closed forms where they overlap.
4. **Performance track** — multithread the MC loop (it is embarrassingly
   parallel), add Sobol quasi-random sequences; benchmark table already
   exists to show the before/after.
5. **Fourth method as referee** — a Crank-Nicolson PDE pricer would give a
   second American-capable method and tighten the LSM/tree cross-check.
