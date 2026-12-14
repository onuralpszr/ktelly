cmake_minimum_required(VERSION 3.20)
project(ktelly VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

include(GNUInstallDirs)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Qml Quick Network DBus)
find_package(KF6StatusNotifierItem REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0)

qt_standard_project_setup(REQUIRES 6.5)

qt_add_executable(ktelly
    src/main.cpp
    src/backend.cpp src/backend.h
    src/discovery.cpp src/discovery.h
    src/renderer.cpp src/renderer.h
    src/portal.cpp src/portal.h
    src/stream.cpp src/stream.h
    src/tray.cpp src/tray.h
)

qt_add_qml_module(ktelly
    URI io.github.ktelly
    VERSION 1.0
    QML_FILES qml/Main.qml
)

target_compile_definitions(ktelly PRIVATE KTELLY_VERSION="${PROJECT_VERSION}")

target_link_libraries(ktelly PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::Network Qt6::DBus
    KF6::StatusNotifierItem
    PkgConfig::GST
)

install(TARGETS ktelly RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/io.github.ktelly.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES packaging/io.github.ktelly.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
