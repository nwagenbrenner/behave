#include "landscape.h"
#include <gdal_priv.h>
#include <cmath>
#include <memory>
#include <algorithm>
#include <stdexcept>

const char* const layers[] = {"Surface spread (m/min)",   "Surface direction (deg)", "Surface flame (m)",
                              "Surface intensity (kW/m)", "Final spread (m/min)",    "Final flame (m)",
                              "Final intensity (kW/m)",   "Surface spotting (m)"};

namespace
{
using Dataset = std::unique_ptr<GDALDataset, decltype(&GDALClose)>;
using Transform = std::unique_ptr<OGRCoordinateTransformation, decltype(&OCTDestroyCoordinateTransformation)>;

void check(bool ok, const char* message)
{
    if (!ok)
        throw std::runtime_error(message);
}

Transform makeTransform(OGRSpatialReference source, OGRSpatialReference target)
{
    source.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    target.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    Transform t(OGRCreateCoordinateTransformation(&source, &target), OCTDestroyCoordinateTransformation);
    check(bool(t), "Cannot transform landscape coordinates.");
    return t;
}

OGRSpatialReference epsg(int code)
{
    OGRSpatialReference s;
    check(s.importFromEPSG(code) == OGRERR_NONE, "Check PROJ data installation.");
    return s;
}

Bounds project(Transform& t, Bounds b)
{
    Bounds out;
    if (b.point())
    {
        check(t->Transform(1, &b.west, &b.south), "Invalid point.");
        return {b.west, b.south, b.west, b.south};
    }
    check(t->TransformBounds(b.west, b.south, b.east, b.north, &out.west, &out.south, &out.east, &out.north,
                             41) &&
              out.west < out.east && out.south < out.north,
          "Invalid extent or antimeridian crossing.");
    return out;
}

Dataset open(const QString& path, double* gt)
{
    const char* drivers[] = {"GTiff", "LCP", nullptr};
    Dataset ds(
        static_cast<GDALDataset*>(GDALOpenEx(path.toUtf8(), GDAL_OF_RASTER, drivers, nullptr, nullptr)),
        GDALClose);
    check(ds && ds->GetSpatialRef() && ds->GetGeoTransform(gt) == CE_None && gt[1] > 0 && gt[5] < 0 &&
              !gt[2] && !gt[4],
          "Expected a north-up, georeferenced landscape. Check the .prj file for LCP.");
    check(ds->GetRasterCount() >= 8, "An eight-band landscape with canopy layers is required.");
    check(QString(ds->GetRasterBand(1)->GetDescription()) != layers[0],
          "Choose an input landscape instead of a result raster.");
    return ds;
}

Bounds extent(double* gt, int width, int height, Transform& toMap)
{
    return project(toMap, {gt[0], gt[3] + height * gt[5], gt[0] + width * gt[1], gt[3]});
}

int unit(GDALDataset& ds, int band, const char* key, int fallback)
{
    auto value = ds.GetRasterBand(band)->GetMetadataItem(key);
    return value ? QString(value).toInt() : fallback;
}
} // namespace

Bounds inspect(const QString& path)
{
    double gt[6];
    auto ds = open(path, gt);
    auto toMap = makeTransform(*ds->GetSpatialRef(), epsg(4326));
    return extent(gt, ds->GetRasterXSize(), ds->GetRasterYSize(), toMap);
}

Grid simulate(const QString& path, Bounds selection, const FireWeather& weather, bool swapCanopy)
{
    Grid grid;
    auto gt = grid.transform;
    auto ds = open(path, gt);
    grid.projection = ds->GetProjectionRef();
    auto fromMap = makeTransform(epsg(4326), *ds->GetSpatialRef());
    auto toMap = makeTransform(*ds->GetSpatialRef(), epsg(4326));
    Bounds b = project(fromMap, selection);
    const int cols = ds->GetRasterXSize(), rows = ds->GetRasterYSize();
    auto col = [&](double x) { return std::clamp((x - gt[0]) / gt[1], 0., double(cols)); };
    auto row = [&](double y) { return std::clamp((y - gt[3]) / gt[5], 0., double(rows)); };
    int x = int(col(b.west)), y = int(row(b.north));
    if (selection.point())
        check(b.west >= gt[0] && b.north <= gt[3] && x < cols && y < rows, "Point outside landscape.");
    int w = grid.width = selection.point() ? 1 : int(std::ceil(col(b.east))) - x;
    int h = grid.height = selection.point() ? 1 : int(std::ceil(row(b.south))) - y;
    check(w > 0 && h > 0, "Selection outside landscape.");
    check(double(w) * h <= 4000000, "Select a smaller area (up to 4 million cells).");
    gt[0] += x * gt[1];
    gt[3] += y * gt[5];
    grid.extent = extent(gt, w, h, toMap);
    const int n = w * h;
    std::vector<FireCell> cells(n);
    std::vector<float> data(n);
    std::vector<bool> valid(n, true);
    const bool lcp = QString(ds->GetDriver()->GetDescription()) == "LCP";
    if (lcp)
        swapCanopy = false;
    check(unit(*ds, 4, "FUEL_MODEL_OPTION", 0) == 0,
          "Custom fuel models and conversion tables are unsupported.");
    check(unit(*ds, 3, "ASPECT_UNIT", 2) == 2 && unit(*ds, 5, "CANOPY_COV_UNIT", 1) == 1,
          "Convert aspect to azimuth degrees and canopy cover to percent first.");
    const double lengths[] = {0, 1, .3048, .1, .03048};
    const double densities[] = {0, 1, 16.018463, .01, .016018463};
    for (int i = 2; i <= 8; ++i)
    {
        int band = swapCanopy && i >= 7 ? 15 - i : i;
        auto r = ds->GetRasterBand(band);
        int hasMissing;
        double missing = r->GetNoDataValue(&hasMissing);
        check(r->RasterIO(GF_Read, x, y, w, h, data.data(), w, h, GDT_Float32, 0, 0) == CE_None,
              "Reading landscape failed.");
        int code = i < 6 ? 1
                         : unit(*ds, band,
                                i == 6   ? "CANOPY_HT_UNIT"
                                : i == 7 ? "CBH_UNIT"
                                         : "CBD_UNIT",
                                3);
        check(code >= 1 && code <= 4, "Unknown canopy units.");
        const bool percent = unit(*ds, 2, "SLOPE_UNIT", 0) == 1;
        for (int j = 0; j < n; ++j)
        {
            auto& c = cells[j];
            double v = data[j];
            if (!std::isfinite(v) || (hasMissing && v == missing))
            {
                valid[j] = false;
                continue;
            }
            switch (i)
            {
            case 2:
                c.slopeDegrees = percent ? std::atan(v / 100) * 57.29577951308232 : v;
                break;
            case 3:
                c.aspectDegrees = v == -1 && !c.slopeDegrees ? 0 : v;
                break;
            case 4:
                if (v >= 1 && v <= 256 && v == std::floor(v))
                    c.fuel = int(v);
                break;
            case 5:
                c.cover = v;
                break;
            case 6:
                c.heightM = v * lengths[code];
                break;
            case 7:
                c.baseM = v * lengths[code];
                break;
            case 8:
                c.densityKgM3 = v * densities[code];
                break;
            }
        }
    }
    // A projected bounding box includes corners outside the geographic selection.
    std::vector<double> lon(w), lat(w);
    for (int rowIndex = 0; rowIndex < h; ++rowIndex)
    {
        for (int k = 0; k < w; ++k)
        {
            lon[k] = gt[0] + (k + .5) * gt[1];
            lat[k] = gt[3] + (rowIndex + .5) * gt[5];
        }
        check(toMap->Transform(w, lon.data(), lat.data()), "Cannot locate grid cells.");
        for (int k = 0; k < w; ++k)
        {
            int j = rowIndex * w + k;
            if (!valid[j] || (!selection.point() && (lon[k] < selection.west || lon[k] > selection.east ||
                                                     lat[k] < selection.south || lat[k] > selection.north)))
                cells[j].fuel = 0;
        }
    }
    grid.results.resize(n);
    runFireGrid(cells.data(), grid.results.data(), n, weather);
    check(std::any_of(grid.results.begin(), grid.results.end(),
                      [](const FireResult& r) { return r.values[0] != FireResult::missing(); }),
          "No valid burnable cell centers. Check selection, fuel, canopy units and band order.");
    return grid;
}

void Grid::save(const QString& path) const
{
    auto driver = GetGDALDriverManager()->GetDriverByName("GTiff");
    check(driver, "Missing GeoTIFF driver.");
    Dataset ds(driver->Create(path.toUtf8(), width, height, FireResult::Count, GDT_Float32, nullptr),
               GDALClose);
    double gt[6];
    std::copy_n(transform, 6, gt);
    check(ds && ds->SetGeoTransform(gt) == CE_None && ds->SetProjection(projection.toUtf8()) == CE_None,
          "Cannot create GeoTIFF.");
    std::vector<float> data(results.size());
    for (int i = 0; i < FireResult::Count; ++i)
    {
        auto band = ds->GetRasterBand(i + 1);
        band->SetDescription(layers[i]);
        band->SetNoDataValue(FireResult::missing());
        for (size_t j = 0; j < data.size(); ++j)
            data[j] = results[j].values[i];
        check(band->RasterIO(GF_Write, 0, 0, width, height, data.data(), width, height, GDT_Float32, 0, 0) ==
                  CE_None,
              "GeoTIFF write failed.");
    }
    CPLErrorReset();
    ds.reset();
    check(CPLGetLastErrorType() < CE_Failure, "GeoTIFF finalization failed.");
}

// Sample the native grid on a regular Web Mercator lattice for MapLibre.
QImage Grid::preview(int layer, float& maximum) const
{
    maximum = 0;
    for (const auto& r : results)
        maximum = std::max(maximum, r.values[layer]);
    if (layer == FireResult::SurfaceDirection)
        maximum = 360;
    OGRSpatialReference native;
    check(native.SetFromUserInput(projection.toUtf8()) == OGRERR_NONE, "Invalid projection.");
    auto mercator = makeTransform(epsg(4326), epsg(3857));
    auto source = makeTransform(epsg(3857), native);
    Bounds b = project(mercator, extent);
    int w = std::min(width, 1200), h = std::min(height, 1200);
    QImage image(w, h, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    std::vector<double> x(w), y(w);
    for (int j = 0; j < h; ++j)
    {
        for (int i = 0; i < w; ++i)
        {
            x[i] = b.west + (i + .5) * (b.east - b.west) / w;
            y[i] = b.north - (j + .5) * (b.north - b.south) / h;
        }
        check(source->Transform(w, x.data(), y.data()), "Cannot project preview.");
        for (int i = 0; i < w; ++i)
        {
            double col = (x[i] - transform[0]) / transform[1], row = (y[i] - transform[3]) / transform[5];
            if (col < 0 || col >= width || row < 0 || row >= height)
                continue;
            float value = results[int(row) * width + int(col)].values[layer];
            if (value == FireResult::missing())
                continue;
            double f = maximum > 0 ? value / maximum : 0;
            image.setPixelColor(
                i, j,
                QColor::fromHsvF((layer == FireResult::SurfaceDirection ? 1. : .62) * (1 - f), .84, .95));
        }
    }
    return image;
}
