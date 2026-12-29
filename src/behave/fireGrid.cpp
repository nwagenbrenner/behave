#include "fireGrid.h"
#include "crown.h"
#include "spot.h"
#include <algorithm>
#include <cmath>
#include <future>
#include <stdexcept>
#include <thread>
#include <vector>

namespace
{
class Worker
{
    FuelModels fuels;
    Crown crown{fuels};
    Surface surface{fuels};
    Spot spot;

  public:
    FireResult run(const FireCell& c, const FireWeather& w)
    {
        FireResult result;
        if (c.fuel <= 0 || c.fuel >= FuelConstants::MaxFuelModels || !fuels.isFuelModelDefined(c.fuel) ||
            fuels.isAllFuelLoadZero(c.fuel) || !(c.slopeDegrees >= 0 && c.slopeDegrees < 90) ||
            !(c.aspectDegrees >= 0 && c.aspectDegrees <= 360) ||
            !(c.cover >= 0 && c.cover <= 100 && c.heightM >= 0 && c.baseM >= 0 && c.baseM <= c.heightM &&
              c.densityKgM3 >= 0) ||
            !std::isfinite(c.heightM + c.densityKgM3))
            return result;

        const double ratio = c.heightM > 0 ? 1 - c.baseM / c.heightM : 0;
        const auto percent = FractionUnits::Percent;
        const auto speed = SpeedUnits::MetersPerSecond;
        const auto height = WindHeightInputMode::TwentyFoot;
        const auto north = WindAndSpreadOrientationMode::RelativeToNorth;
        const auto meters = LengthUnits::Meters;
        const auto rate = SpeedUnits::MetersPerMinute;
        const auto intensity = FirelineIntensityUnits::KilowattsPerMeter;
        const Surface* s = &surface;
        auto& v = result.values;
        if (c.cover > 0 && ratio > 0 && c.densityKgM3 > 0)
        {
            crown.updateCrownInputs(c.fuel, w.dead1, w.dead10, w.dead100, w.herb, w.woody, w.foliar, percent,
                                    w.wind20ftMps, speed, height, w.windFromDegrees, north, c.slopeDegrees,
                                    SlopeUnits::Degrees, c.aspectDegrees, c.cover, percent, c.heightM,
                                    c.baseM, meters, ratio, FractionUnits::Fraction, c.densityKgM3,
                                    DensityUnits::KilogramsPerCubicMeter);
            crown.doCrownRunScottAndReinhardt();
            s = &crown.getSurfaceRun();
            v[FireResult::FinalRate] = crown.getFinalSpreadRate(rate);
            v[FireResult::FinalFlame] = crown.getFinalFlameLength(meters);
            v[FireResult::FinalIntensity] = crown.getFinalFirelineIntesity(intensity);
        }
        else
        {
            surface.updateSurfaceInputs(c.fuel, w.dead1, w.dead10, w.dead100, w.herb, w.woody, percent,
                                        w.wind20ftMps, speed, height, w.windFromDegrees, north,
                                        c.slopeDegrees, SlopeUnits::Degrees, c.aspectDegrees, c.cover,
                                        percent, c.heightM, meters, ratio, FractionUnits::Fraction);
            surface.doSurfaceRunInDirectionOfMaxSpread();
            v[FireResult::FinalRate] = s->getSpreadRate(rate);
            v[FireResult::FinalFlame] = s->getFlameLength(meters);
            v[FireResult::FinalIntensity] = s->getFirelineIntensity(intensity);
        }
        v[FireResult::SurfaceRate] = s->getSpreadRate(rate);
        v[FireResult::SurfaceDirection] = s->getDirectionOfMaxSpread();
        v[FireResult::SurfaceFlame] = s->getFlameLength(meters);
        v[FireResult::SurfaceIntensity] = s->getFirelineIntensity(intensity);
        spot.updateSpotInputsForSurfaceFire(SpotFireLocation::RIDGE_TOP, 0, meters, 0, meters, c.heightM,
                                            meters, SpotDownWindCanopyMode::CLOSED, w.wind20ftMps, speed,
                                            s->getFlameLength(meters), meters);
        spot.calculateSpottingDistanceFromSurfaceFire();
        v[FireResult::SpotDistance] = spot.getMaxFlatTerrainSpottingDistanceFromSurfaceFire(meters);
        for (float& value : v)
            if (!std::isfinite(value) || value < 0)
                value = FireResult::missing();
        return result;
    }
};
} // namespace

void runFireGrid(const FireCell* cells, FireResult* results, std::size_t count, const FireWeather& weather,
                 unsigned workers)
{
    if (!count)
        return;
    if (!cells || !results)
        throw std::invalid_argument("Missing grid buffer");
    for (double v : {weather.wind20ftMps, weather.windFromDegrees, weather.dead1, weather.dead10,
                     weather.dead100, weather.herb, weather.woody, weather.foliar})
        if (!std::isfinite(v) || v < 0)
            throw std::invalid_argument("Wind and moisture must be finite and nonnegative");
    if (weather.windFromDegrees > 360)
        throw std::invalid_argument("Wind direction must be between 0 and 360");
    if (!workers)
        workers = std::min(32u, std::max(1u, std::thread::hardware_concurrency()));
    workers = std::min<std::size_t>(workers, 1 + (count - 1) / 256);
    auto run = [&](std::size_t start, std::size_t end) {
        Worker worker;
        for (auto i = start; i < end; ++i)
            results[i] = worker.run(cells[i], weather);
    };
    std::vector<std::future<void>> tasks;
    for (unsigned i = 1; i < workers; ++i)
        tasks.emplace_back(
            std::async(std::launch::async, run, count * i / workers, count * (i + 1) / workers));
    run(0, count / workers);
    for (auto& task : tasks)
        task.get();
}
