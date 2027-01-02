# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.16)
# The installers read the version and the tagline from the next two lines.
project(post73 VERSION 0.6.0 LANGUAGES C CXX)
set(TAGLINE "The modern Winlink-compatible email client")

# What the app calls itself. The release workflow gives the name of its tag, such as
# 0.6.0 or 0.6.0-rc.1. Every other build is a development build and says so, with the
# commit: 0.6.0-dev+1a2b3c4. The packaging scripts read it from version.txt.
set(VERSION_NAME "" CACHE STRING "Name of a release, such as 0.6.0-rc.1. Empty for a development build")
set(APP_VERSION "${VERSION_NAME}")
if(APP_VERSION STREQUAL "")
    set(APP_VERSION "${PROJECT_VERSION}-dev")
    execute_process(COMMAND git rev-parse --short=7 HEAD WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    execute_process(COMMAND git rev-parse --git-path logs/HEAD WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE HEAD_LOG OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(COMMIT)
        string(APPEND APP_VERSION "+${COMMIT}")
    endif()
    get_filename_component(HEAD_LOG "${HEAD_LOG}" ABSOLUTE)
    if(COMMIT AND EXISTS "${HEAD_LOG}")   # It changes with every commit and checkout.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${HEAD_LOG}")
    endif()
endif()
string(REPLACE "." "\\." NUMBER "${PROJECT_VERSION}")
if(NOT APP_VERSION MATCHES "^${NUMBER}(-[0-9A-Za-z.+-]+)?$")
    message(FATAL_ERROR "VERSION_NAME is ${VERSION_NAME}, but the version in desktop/CMakeLists.txt is ${PROJECT_VERSION}")
endif()
set(FILE_FLAGS 0)
if(NOT APP_VERSION STREQUAL PROJECT_VERSION)
    set(FILE_FLAGS 2)   # VS_FF_PRERELEASE
endif()
message(STATUS "Post73 ${APP_VERSION}")
configure_file(version.h.in version.h @ONLY)
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/version.txt "${APP_VERSION}\n")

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
    appversion.cpp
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
    ${CMAKE_CURRENT_BINARY_DIR} ${ARDOP_ROOT} ${ARDOP_ROOT}/core ${ARDOP_ROOT}/gui)
target_link_libraries(post73 PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Svg)
if(TARGET Qt6::PrintSupport)
    target_link_libraries(post73 PRIVATE Qt6::PrintSupport)
    target_compile_definitions(post73 PRIVATE HAVE_PRINTING)
endif()
target_compile_definitions(post73 PRIVATE QT_NO_CAST_FROM_BYTEARRAY APP_TAGLINE="${TAGLINE}")
if(NOT MSVC)
    target_compile_options(post73 PRIVATE -Wall -Wextra)
endif()
if(WIN32)
    set_target_properties(post73 PROPERTIES WIN32_EXECUTABLE ON)
    enable_language(RC)
    configure_file(windows/post73.rc.in post73.rc @ONLY)
    target_sources(post73 PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/post73.rc)
    target_link_libraries(post73 PRIVATE setupapi winmm)
endif()

option(BUILD_TESTING "Build desktop/test" OFF)
if(BUILD_TESTING)
    enable_testing()
    add_executable(mailtest test/mailtest.cpp
        addressbook.cpp appversion.cpp devices.cpp gateways.cpp grib.cpp heard.cpp mailfolders.cpp patclient.cpp positions.cpp propagation.cpp requestdialog.cpp settings.cpp signalreport.cpp updates.cpp websocket.cpp
        ${ARDOP_ROOT}/shell/serialports.c)
    target_include_directories(mailtest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_BINARY_DIR} ${ARDOP_ROOT} ${ARDOP_ROOT}/core ${ARDOP_ROOT}/gui)
    target_link_libraries(mailtest PRIVATE Qt6::Widgets Qt6::Network)
    if(WIN32)
        target_link_libraries(mailtest PRIVATE setupapi winmm)
    endif()
    add_test(NAME mailtest COMMAND mailtest)
    add_executable(waterfalltest test/waterfalltest.cpp waterfall.cpp)
    target_include_directories(waterfalltest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${ARDOP_ROOT}/gui)
    target_link_libraries(waterfalltest PRIVATE Qt6::Widgets)
    add_test(NAME waterfalltest COMMAND waterfalltest)
endif()
