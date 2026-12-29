cmake_minimum_required(VERSION 3.21)
find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets WebEngineWidgets WebChannel Concurrent Network)
find_package(GDAL 3.4 REQUIRED)
set(CMAKE_AUTOMOC ON)

add_library(behave_desktop STATIC window.h landscape.cpp landfire.cpp)
target_compile_features(behave_desktop PUBLIC cxx_std_17)
target_link_libraries(behave_desktop PUBLIC behave_grid GDAL::GDAL Qt6::Widgets
    Qt6::WebEngineWidgets Qt6::WebChannel Qt6::Concurrent Qt6::Network)
if(MSVC)
    target_compile_options(behave_desktop PUBLIC /utf-8)
endif()
qt_add_resources(behave_desktop map PREFIX "/" FILES map.html maplibre/maplibre-gl.js
    maplibre/maplibre-gl.css maplibre/LICENSE.txt)
qt_add_executable(BehaveDesktop WIN32 MACOSX_BUNDLE main.cpp)
target_link_libraries(BehaveDesktop PRIVATE behave_desktop)

if(TEST_BEHAVE)
    add_executable(testDesktop testDesktop.cpp)
    target_link_libraries(testDesktop PRIVATE behave_desktop)
    add_test(NAME landscape COMMAND testDesktop --raster-only)
    set_tests_properties(landscape PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
