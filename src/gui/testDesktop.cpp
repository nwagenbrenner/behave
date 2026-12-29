#include "window.h"
#include <QTimer>
#include <QTemporaryDir>
#include <gdal_priv.h>
#include <iostream>
#include <cmath>
#include <stdexcept>

void require(bool ok)
{
    if (!ok)
        throw std::runtime_error("Desktop regression failed");
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    GDALAllRegister();
    QTemporaryDir temp;
    auto path = temp.filePath("input.tif");
    auto ds = GetGDALDriverManager()->GetDriverByName("GTiff")->Create(path.toUtf8(), 40, 40, 8, GDT_Int16,
                                                                       nullptr);
    double gt[] = {-114, .0005, 0, 46, 0, -.0005};
    require(ds && ds->SetGeoTransform(gt) == CE_None && ds->SetProjection("EPSG:4326") == CE_None);
    int values[] = {1000, 10, 90, 101, 55, 200, 30, 12};
    for (int i = 0; i < 8; ++i)
        require(ds->GetRasterBand(i + 1)->Fill(values[i]) == CE_None);
    auto lcpPath = temp.filePath("input.lcp");
    auto lcpDriver = GetGDALDriverManager()->GetDriverByName("LCP");
    if (lcpDriver)
    {
        double utm[] = {500000, 30, 0, 5100000, 0, -30};
        require(ds->SetGeoTransform(utm) == CE_None && ds->SetProjection("EPSG:32611") == CE_None);
        auto lcp = lcpDriver->CreateCopy(lcpPath.toUtf8(), ds, false, nullptr, nullptr, nullptr);
        require(lcp);
        GDALClose(lcp);
        require(ds->SetGeoTransform(gt) == CE_None && ds->SetProjection("EPSG:4326") == CE_None);
    }
    GDALClose(ds);
    auto point = simulate(path, {-113.9901, 45.9901, -113.9901, 45.9901}, {}, false);
    if (lcpDriver)
    {
        auto bounds = inspect(lcpPath);
        auto lcpGrid = simulate(lcpPath, bounds, {}, false);
        require(lcpGrid.width == 40 && lcpGrid.height == 40 &&
                lcpGrid.results[820].values == point.results[0].values);
        float maximum;
        require(!lcpGrid.preview(FireResult::FinalRate, maximum).isNull() && maximum > 0);
    }
    auto area = simulate(path, {-113.9951, 45.9851, -113.9851, 45.9951}, {}, false);
    require(point.results.size() == 1 && area.width == 21 && area.height == 21);
    require(point.results[0].values == area.results[10 * 21 + 10].values);
    require(area.results.front().values[0] == FireResult::missing());
    auto out = temp.filePath("output.tif");
    area.save(out);
    ds = static_cast<GDALDataset*>(GDALOpen(out.toUtf8(), GA_ReadOnly));
    require(ds && ds->GetRasterCount() == 8 && ds->GetSpatialRef() && ds->GetGeoTransform(gt) == CE_None);
    require(std::abs(gt[0] - (-114 + .0005 * 9)) < 1e-9 && std::abs(gt[3] - (46 - .0005 * 9)) < 1e-9);
    for (int i = 0; i < 8; ++i)
    {
        float value;
        auto band = ds->GetRasterBand(i + 1);
        require(band->GetNoDataValue() == FireResult::missing());
        require(band->RasterIO(GF_Read, 10, 10, 1, 1, &value, 1, 1, GDT_Float32, 0, 0) == CE_None);
        require(value == point.results[0].values[i]);
    }
    GDALClose(ds);
    if (app.arguments().contains("--raster-only"))
        return 0;

    Window window(path);
    window.show();
    auto map = window.findChild<QWebEngineView*>();
    auto combos = window.findChildren<QComboBox*>();
    QPushButton *run = nullptr, *save = nullptr;
    for (auto button : window.findChildren<QPushButton*>())
    {
        if (button->text().startsWith("Run"))
            run = button;
        if (button->text().startsWith("Export"))
            save = button;
    }
    require(map && run && save && combos.size() == 2);
    int stage = 0;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, [&] {
        auto click = [&](QString xy) {
            map->page()->runJavaScript("map.fire('click',{lngLat:new maplibregl.LngLat(" + xy + ")})");
        };
        if (stage == 0 && combos.first()->isEnabled())
        {
            click("-113.99,45.99");
            stage++;
        }
        else if (stage == 1 && save->isEnabled())
        {
            combos.first()->setCurrentIndex(1);
            click("-113.9951,45.9851");
            click("-113.9851,45.9951");
            stage++;
        }
        else if (stage == 2 && run->isEnabled())
        {
            run->click();
            stage++;
        }
        else if (stage == 3 && save->isEnabled())
        {
            map->page()->runJavaScript("Boolean(map.getSource('result')?.loaded())", [&](QVariant ok) {
                if (ok.toBool())
                {
                    app.exit(0);
                }
            });
        }
    });
    poll.start(250);
    QTimer::singleShot(20000, [&] {
        std::cerr << "Map smoke timed out at stage " << stage << std::endl;
        app.exit(1);
    });
    return app.exec();
}
