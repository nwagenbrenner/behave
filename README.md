# Behave
A new implementation of the extended Rothermel model

## Dependencies
- [CMake](https://cmake.org/download/)
- [LLVM/Clang](https://clang.llvm.org/)
- [Doxygen](doxygen.nl)

## Building
```bash
make
```

## Creating Docs + Tags
```bash
make dev
```

## Testing

### Surface / Crown / Contain
```bash
make test
```

### Mortality
```
make test_mortality
```

## Behave Desktop

The optional desktop app uses Qt 6.5 or newer (Widgets, WebEngineWidgets,
WebChannel, Network and Concurrent), GDAL 3.4 or newer with PROJ data, CMake
3.21 or newer, and a C++17 compiler. Install GDAL with GeoTIFF and LCP support.
The core library still uses C++14. The default build has no Qt or GDAL dependency.

Use a Qt installation matching the compiler and architecture. Set
`CMAKE_PREFIX_PATH` to its kit directory if CMake cannot locate Qt. On Windows
with vcpkg, also pass `-DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake`
on the first configure. Make the Qt and GDAL runtime libraries available on PATH
and set PROJ_DATA and GDAL_DATA if the installation does not locate them.

```sh
cmake -S . -B build -DBEHAVE_GUI=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

With the default native generators, launch the executable below. An optional
first argument opens an existing landscape.

| Platform | Application |
| --- | --- |
| Linux | `build/src/gui/BehaveDesktop` |
| Windows (Visual Studio) | `build/src/gui/Release/BehaveDesktop.exe` |
| macOS (Makefiles) | `build/src/gui/BehaveDesktop.app` |

Run the adjacent `testDesktop` executable on a WebGL-capable display to exercise
point selection, rectangle selection and map rendering. CTest runs the raster
checks without a display. MapLibre GL JS 5.15.0 is bundled with its
[license](src/gui/maplibre/LICENSE.txt). USGS topographic tiles require internet
access. The model calculations run locally.

### Running a landscape

1. Open a georeferenced LCP or landscape GeoTIFF. Alternatively, choose
   **Rectangle**, click opposite corners and choose **Download LANDFIRE**.
   The app sends the extent and email you enter to the USGS LANDFIRE Product
   Service and saves the resulting landscape as a GeoTIFF. The request uses
   LF2020 terrain, LF2024 fuels and canopy, and a northern UTM zone.
2. Check band order and set the uniform 20-foot wind and fuel moistures.
   Wind is the direction **from**, clockwise from north. The initial values
   are illustrative. Enter local conditions before running.
3. Choose **Point** and click inside the green extent for a cell readout.
   For a grid, choose **Rectangle**, select opposite corners and click
   **Run selection**. Changing weather or band order requires a new run.
4. Select a result layer to update the map. **Export GeoTIFF** saves all
   eight Float32 bands at native resolution, including for a single cell.

Use a north-up raster with a known CRS (supply the matching .prj for LCP).
GeoTIFF inputs use raw landscape values in this order.

| Band | Input | Units |
| --- | --- | --- |
| 1 | Elevation | Unused by these calculations |
| 2 | Slope | Degrees |
| 3 | Downslope aspect | Azimuth degrees |
| 4 | Standard fuel model | Integer ID |
| 5 | Canopy cover | Percent |
| 6 | Canopy height | Metres × 10 |
| 7 | Canopy base height | Metres × 10 |
| 8 | Canopy bulk density | kg/m³ × 100 |

For TIFFs with the final two bands reversed, check **TIFF band 7 is bulk
density**. LCP unit metadata also supports percent slope and imperial height
and density. Crown layers are required. Categorical cover, GRASS aspect,
custom fuels and conversion tables are unsupported.

### Models and grid API

[fireGrid.h](src/behave/fireGrid.h) exposes `runFireGrid` through the
`behave_grid` CMake target. Pass contiguous input and output arrays, a cell
count, shared weather and an optional worker count. A point is a one-cell
batch. Each worker reuses its model instances. The original point API remains
available. The grid computes independent cells without ignition or time
progression. Desktop runs accept up to four million cells in the clipped
bounding window and include cell centers within the selection.

The first four outputs are surface spread rate (m/min), direction of maximum
surface spread (clockwise degrees from north), flame length (m) and fireline
intensity (kW/m). Bands 5–7 contain final spread rate, flame length and intensity
from Scott and Reinhardt where canopy cover, crown depth and bulk density are
positive. Otherwise they equal the surface results. Band 8 is maximum flat
terrain spotting distance (m) from a surface fire, using local canopy height
as closed downwind cover. The map uses a resampled preview. Missing, invalid,
nonburnable and unselected cells use NoData (-9999).
