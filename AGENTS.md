# Behave repository guidelines

Behave is a C++ wildland fire modeling library that implements the extended
Rothermel model and related fire behavior and effects models. Prioritize
scientific correctness, reproducibility, maintainability, and compatibility
across supported platforms.

## Project structure

- `src/behave/` contains the modeling core. Start with `behaveRun.h` for the
  public interface and `behaveUnits.h` for unit conversions.
- `src/testBehave/testBehave.cpp` contains regression tests for surface fire,
  crown fire, containment, and other models. `src/testMortality/` contains the
  mortality test client and FOFEM reference data.
- `src/rawsBatch/` and `src/spotDistance*/` contain standalone tools.

## Build and test

Use CMake and a C++14 compiler. CI uses Clang. From the repository root,
build before running the tests.

```sh
make
make test
make test_mortality
```

The Makefile uses `build/`. The mortality test writes `results.csv` in the
repository root. Report the commands used, test results, and any validation gaps.

## Development and numerical validation

- Preserve existing worktree changes and keep diffs focused. Match surrounding
  C++ conventions.
- Preserve public API behavior, scientific defaults, and supported builds
  unless the task calls for a change. Trace inputs through unit conversions
  and the relevant model before editing.
- Check fuel moisture and slope units, wind height, and direction conventions
  as relevant. Add regression cases for changed behavior.
- For numerical changes, state whether the goal is bitwise equivalence,
  agreement within a justified tolerance, or an intentional model change.
  Explain the scientific basis for any changes to expected results.
- For performance work, establish a baseline and repeat measurements with
  matching inputs, optimized build settings, and hardware.
