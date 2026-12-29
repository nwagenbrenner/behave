#include "fireGrid.h"
#include "crown.h"
#include "spot.h"
#include <vector>
#include <iostream>
#include <stdexcept>
#include <chrono>

int main()
{
    FireWeather weather;
    std::vector<FireCell> cases{
        {1},          {101, 20, 50, 45, 20, 2, .12}, {10, 30, 225, 80, 25, 4, .2}, {0}, {99}, {256},
        {4, 20, 120}, {165, 12, 160, 25, 10, 2, .18}};
    std::vector<FireResult> expected(cases.size());
    for (size_t i = 0; i < cases.size(); ++i)
        runFireGrid(&cases[i], &expected[i], 1, weather);
    if (expected[3].values[0] != FireResult::missing() || expected[4].values[0] != FireResult::missing() ||
        expected[5].values[0] != FireResult::missing())
        throw std::runtime_error("Invalid fuel");
    FuelModels fuels;
    for (int i : {0, 1, 2, 6, 7})
    {
        const auto& c = cases[i];
        Surface s(fuels);
        s.updateSurfaceInputs(
            c.fuel, 6, 7, 8, 60, 90, FractionUnits::Percent, 5, SpeedUnits::MetersPerSecond,
            WindHeightInputMode::TwentyFoot, 270, WindAndSpreadOrientationMode::RelativeToNorth,
            c.slopeDegrees, SlopeUnits::Degrees, c.aspectDegrees, c.cover, FractionUnits::Percent, c.heightM,
            LengthUnits::Meters, c.heightM ? 1 - c.baseM / c.heightM : 0, FractionUnits::Fraction);
        s.doSurfaceRunInDirectionOfMaxSpread();
        auto v = expected[i].values;
        if (v[0] != float(s.getSpreadRate(SpeedUnits::MetersPerMinute)) ||
            v[1] != float(s.getDirectionOfMaxSpread()) ||
            v[2] != float(s.getFlameLength(LengthUnits::Meters)) ||
            v[3] != float(s.getFirelineIntensity(FirelineIntensityUnits::KilowattsPerMeter)))
            throw std::runtime_error("Point mismatch " + std::to_string(i));
    }
    Crown crown(fuels);
    crown.updateCrownInputs(10, 6, 7, 8, 60, 90, 100, FractionUnits::Percent, 5, SpeedUnits::MetersPerSecond,
                            WindHeightInputMode::TwentyFoot, 270,
                            WindAndSpreadOrientationMode::RelativeToNorth, 30, SlopeUnits::Degrees, 225, 80,
                            FractionUnits::Percent, 25, 4, LengthUnits::Meters, .84, FractionUnits::Fraction,
                            .2, DensityUnits::KilogramsPerCubicMeter);
    crown.doCrownRunScottAndReinhardt();
    auto v = expected[2].values;
    if (v[4] != float(crown.getFinalSpreadRate(SpeedUnits::MetersPerMinute)) ||
        v[5] != float(crown.getFinalFlameLength(LengthUnits::Meters)) ||
        v[6] != float(crown.getFinalFirelineIntesity(FirelineIntensityUnits::KilowattsPerMeter)))
        throw std::runtime_error("Crown mismatch");
    Spot spot;
    spot.updateSpotInputsForSurfaceFire(
        SpotFireLocation::RIDGE_TOP, 0, LengthUnits::Meters, 0, LengthUnits::Meters, 25, LengthUnits::Meters,
        SpotDownWindCanopyMode::CLOSED, 5, SpeedUnits::MetersPerSecond,
        crown.getSurfaceRun().getFlameLength(LengthUnits::Meters), LengthUnits::Meters);
    spot.calculateSpottingDistanceFromSurfaceFire();
    if (v[7] != float(spot.getMaxFlatTerrainSpottingDistanceFromSurfaceFire(LengthUnits::Meters)))
        throw std::runtime_error("Spotting mismatch");
    std::vector<FireCell> cells;
    for (int i = 0; i < 4096; ++i)
        cells.insert(cells.end(), cases.begin(), cases.end());
    std::vector<FireResult> results(cells.size());
    for (unsigned workers : {1, 4})
    {
        auto start = std::chrono::steady_clock::now();
        runFireGrid(cells.data(), results.data(), cells.size(), weather, workers);
        std::cout << workers << " workers "
                  << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()
                  << " s\n";
        for (size_t i = 0; i < cells.size(); ++i)
            if (results[i].values != expected[i % cases.size()].values)
                throw std::runtime_error("Worker mismatch " + std::to_string(i));
    }
}
