#pragma once
#include "fireGrid.h"
#include <QString>
#include <QImage>
#include <vector>
#include <atomic>

struct Bounds
{
    double west, south, east, north;
    bool point() const
    {
        return west == east && south == north;
    }
};

struct Grid
{
    int width, height;
    double transform[6];
    QString projection;
    Bounds extent;
    std::vector<FireResult> results;
    void save(const QString& path) const;
    QImage preview(int layer, float& maximum) const;
};

extern const char* const layers[FireResult::Count];
Bounds inspect(const QString& path);
Grid simulate(const QString& path, Bounds selection, const FireWeather& weather, bool swapCanopy);
void downloadLandscape(Bounds selection, QString email, QString destination, const std::atomic_bool& cancel);
