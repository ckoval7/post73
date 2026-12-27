cmake_minimum_required(VERSION 3.16)
project(better-ardop VERSION 0.4.5 LANGUAGES C CXX)   # The installers read this version.

#
# The Better ARDOP desktop app: Winlink mail over ARDOP in one window.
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

add_executable(better-ardop
    main.cpp
    addressbook.cpp
    composewindow.cpp
    devices.cpp
    formsdialog.cpp
    gateways.cpp
    gatewaydialog.cpp
    heard.cpp
    livelog.cpp
    logdialog.cpp
    mailfolders.cpp
    mailmodel.cpp
    mainwindow.cpp
    patclient.cpp
    photodialog.cpp
    propagation.cpp
    radiopanel.cpp
    requestdialog.cpp
    settings.cpp
    settingsdialog.cpp
    signalreport.cpp
    station.cpp
    waterfall.cpp
    websocket.cpp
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
target_include_directories(better-ardop PRIVATE
    ${ARDOP_ROOT} ${ARDOP_ROOT}/core ${ARDOP_ROOT}/gui)
target_link_libraries(better-ardop PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Svg)
if(TARGET Qt6::PrintSupport)
    target_link_libraries(better-ardop PRIVATE Qt6::PrintSupport)
    target_compile_definitions(better-ardop PRIVATE HAVE_PRINTING)
endif()
target_compile_definitions(better-ardop PRIVATE QT_NO_CAST_FROM_BYTEARRAY APP_VERSION="${PROJECT_VERSION}")
if(NOT MSVC)
    target_compile_options(better-ardop PRIVATE -Wall -Wextra)
endif()
if(WIN32)
    set_target_properties(better-ardop PROPERTIES WIN32_EXECUTABLE ON)
    enable_language(RC)
    configure_file(windows/better-ardop.rc.in better-ardop.rc @ONLY)
    target_sources(better-ardop PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/better-ardop.rc)
    target_link_libraries(better-ardop PRIVATE setupapi)
endif()

option(BUILD_TESTING "Build desktop/test" OFF)
if(BUILD_TESTING)
    enable_testing()
    add_executable(mailtest test/mailtest.cpp
        addressbook.cpp heard.cpp mailfolders.cpp patclient.cpp requestdialog.cpp settings.cpp signalreport.cpp websocket.cpp
        ${ARDOP_ROOT}/core/link/quality.c)
    target_include_directories(mailtest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
        ${ARDOP_ROOT}/core ${ARDOP_ROOT}/gui)
    target_link_libraries(mailtest PRIVATE Qt6::Widgets Qt6::Network)
    add_test(NAME mailtest COMMAND mailtest)
endif()
