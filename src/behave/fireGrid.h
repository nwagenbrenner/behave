#pragma once

#include <array>
#include <cstddef>

// All moisture and cover values are percentages. Wind direction is the bearing from which wind blows, clockwise from north.
struct FireWeather
{
    double wind20ftMps = 5, windFromDegrees = 270;
    double dead1 = 6, dead10 = 7, dead100 = 8, herb = 60, woody = 90, foliar = 100;
};

struct FireCell
{
    int fuel = 0; // zero marks missing data
    double slopeDegrees = 0, aspectDegrees = 0, cover = 0;
    double heightM = 0, baseM = 0, densityKgM3 = 0;
};

struct FireResult
{
    enum Layer
    {
        SurfaceRate,
        SurfaceDirection,
        SurfaceFlame,
        SurfaceIntensity,
        FinalRate,
        FinalFlame,
        FinalIntensity,
        SpotDistance,
        Count
    };
    static constexpr float missing()
    {
        return -9999.f;
    }
    std::array<float, Count> values;
    FireResult()
    {
        values.fill(missing());
    }
};

// Row-major independent cells. Rates in m/min, azimuth in degrees clockwise
// from north, lengths in m and intensities in kW/m. Zero workers selects auto.
void runFireGrid(const FireCell* cells, FireResult* results, std::size_t count, const FireWeather& weather,
                 unsigned workers = 0);
