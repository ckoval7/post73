# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.16)
# The installers read the version and the tagline from the next two lines.
project(post73 VERSION 0.5.0 LANGUAGES C CXX)
set(TAGLINE "The modern Winlink-compatible email client")

#
# The Post73 desktop app: Winlink mail over ARDOP in one window.
#
#   make ardopb
#   cmake -S desktop -B desktop/build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build desktop/build
#
# At run time it needs two programs beside it: ardopb (this repository) and pat
# (https://github.com/la5nta/pat). See README.md.
#

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTORCC_OPTIONS --no-zstd)   # A Qt built without zstd cannot read it.

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Svg)
find_package(Qt6 QUIET OPTIONAL_COMPONENTS PrintSupport)   # Without it, no File > Print.

set(ARDOP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)

add_executable(post73
    main.cpp
    about.cpp
    addressbook.cpp
    composewindow.cpp
    devices.cpp
    formsdialog.cpp
    gateways.cpp
    gatewaydialog.cpp
    gatewaymap.cpp
    grib.cpp
    heard.cpp
    livelog.cpp
    logdialog.cpp
    mailactions.cpp
    mailfolders.cpp
    mailforms.cpp
    mailmodel.cpp
    mailreader.cpp
    mailview.cpp
    mainwindow.cpp
    mapwindow.cpp
    patclient.cpp
    patprompts.cpp
    photodialog.cpp
    positions.cpp
    promptdialog.cpp
    propagation.cpp
    radiopanel.cpp
    requestdialog.cpp
    resultstrip.cpp
    session.cpp
    sessionreport.cpp
    sessionwords.cpp
    settings.cpp
    settingsdialog.cpp
    signalreport.cpp
    station.cpp
    stationstatus.cpp
    updates.cpp
    waterfall.cpp
    weathermap.cpp
    weatherwindow.cpp
    websocket.cpp
    worldmap.cpp
    app.qrc
    # The telemetry reader and its wire format, shared with the other panels.
    ${ARDOP_ROOT}/gui/telemetryclient.cpp
    ${ARDOP_ROOT}/gui/panelsource.h
    ${ARDOP_ROOT}/shell/telemetry.c
    ${ARDOP_ROOT}/core/codec/frame.c
    ${ARDOP_ROOT}/core/link/quality.c
    # Finds serial ports, for Settings.
    ${ARDOP_ROOT}/shell/serialports.c
)
target_include_directories(post73 PRIVATE
    ${ARDOP_ROOT} ${ARDOP_ROOT}/core ${ARDOP_ROOT}/gui)
target_link_libraries(post73 PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Svg)
if(TARGET Qt6::PrintSupport)
    target_link_libraries(post73 PRIVATE Qt6::PrintSupport)
    target_compile_definitions(post73 PRIVATE HAVE_PRINTING)
endif()
target_compile_definitions(post73 PRIVATE QT_NO_CAST_FROM_BYTEARRAY APP_VERSION="${PROJECT_VERSION}"
    APP_TAGLINE="${TAGLINE}")
if(NOT MSVC)
    target_compile_options(post73 PRIVATE -Wall -Wextra)
endif()
if(WIN32)
    set_target_properties(post73 PROPERTIES WIN32_EXECUTABLE ON)
    enable_language(RC)
    configure_file(windows/post73.rc.in post73.rc @ONLY)
    target_sources(post73 PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/post73.rc)
    target_link_libraries(post73 PRIVATE setupapi)
endif()

option(BUILD_TESTING "Build desktop/test" OFF)
if(BUILD_TESTING)
    enable_testing()
    add_executable(mailtest test/mailtest.cpp
        addressbook.cpp grib.cpp heard.cpp mailfolders.cpp patclient.cpp positions.cpp propagation.cpp requestdialog.cpp settings.cpp signalreport.cpp updates.cpp websocket.cpp
        ${ARDOP_ROOT}/core/link/quality.c)
    target_include_directories(mailtest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
        ${ARDOP_ROOT}/core ${ARDOP_ROOT}/gui)
    target_link_libraries(mailtest PRIVATE Qt6::Widgets Qt6::Network)
    add_test(NAME mailtest COMMAND mailtest)
    add_executable(waterfalltest test/waterfalltest.cpp waterfall.cpp)
    target_include_directories(waterfalltest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${ARDOP_ROOT}/gui)
    target_link_libraries(waterfalltest PRIVATE Qt6::Widgets)
    add_test(NAME waterfalltest COMMAND waterfalltest)
endif()
