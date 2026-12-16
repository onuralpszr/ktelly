# SPDX-FileCopyrightText: 2026 Telly contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Everything except the user interface, shared by the app and the tests.
add_library(tellycore STATIC
    backend.cpp backend.h
    castplayer.cpp castplayer.h
    castprotocol.cpp castprotocol.h
    dbusapi.cpp dbusapi.h
    discovery.cpp discovery.h
    fileserver.cpp fileserver.h
    logging.cpp logging.h
    mediainfo.cpp mediainfo.h
    ports.h
    player.h
    portal.cpp portal.h
    renderer.cpp renderer.h
    stream.cpp stream.h
    subtitles.cpp subtitles.h
    tsscanner.cpp tsscanner.h
    updatewatch.cpp updatewatch.h
    wfdiscovery.cpp wfdiscovery.h
)
target_include_directories(tellycore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_BINARY_DIR})
target_link_libraries(tellycore PUBLIC
    Qt6::Core Qt6::Network Qt6::DBus
    KF6::ConfigCore KF6::I18n
    PkgConfig::GST
    PkgConfig::GSTPBUTILS
    PkgConfig::PIPEWIRE
)

add_executable(telly
    main.cpp
    notifier.cpp notifier.h
    tray.cpp tray.h
)

qt_add_qml_module(telly
    URI io.github.onuralpszr.telly
    VERSION 1.0
    QML_FILES qml/Main.qml
    RESOURCES icons/io.github.onuralpszr.telly.svg icons/io.github.onuralpszr.telly-symbolic.svg
        icons/devices/device-tv.svg icons/devices/device-cast.svg icons/devices/device-projector.svg icons/devices/device-display.svg
)

target_include_directories(telly PRIVATE ${CMAKE_BINARY_DIR})

target_link_libraries(telly PRIVATE
    tellycore
    Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2
    KF6::CoreAddons KF6::I18nQml KF6::StatusNotifierItem
)

install(TARGETS telly ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
install(FILES io.github.onuralpszr.telly.desktop DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES ${PROJECT_SOURCE_DIR}/docs/telly.1 DESTINATION ${KDE_INSTALL_MANDIR}/man1)
install(FILES io.github.onuralpszr.telly.metainfo.xml DESTINATION ${KDE_INSTALL_METAINFODIR})
install(FILES icons/io.github.onuralpszr.telly.svg icons/io.github.onuralpszr.telly-symbolic.svg DESTINATION ${KDE_INSTALL_FULL_ICONDIR}/hicolor/scalable/apps)

# A firewalld service, so "firewall-cmd --add-service=telly" opens the ports Telly uses.
option(INSTALL_FIREWALLD_SERVICE "Install a firewalld service definition" ON)
if(INSTALL_FIREWALLD_SERVICE)
    install(FILES firewalld/telly.xml DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/firewalld/services)
endif()

# Lets the Plasma widget start Telly in the background when it needs it.
configure_file(io.github.onuralpszr.telly.service.in ${CMAKE_CURRENT_BINARY_DIR}/io.github.onuralpszr.telly.service)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/io.github.onuralpszr.telly.service DESTINATION ${KDE_INSTALL_DBUSSERVICEDIR})

option(BUILD_PLASMA_WIDGET "Install the Telly widget for the Plasma system tray" ON)
if(BUILD_PLASMA_WIDGET)
    install(DIRECTORY plasmoid/ DESTINATION ${KDE_INSTALL_DATADIR}/plasma/plasmoids/io.github.onuralpszr.telly.applet)
    # The widget shows the same version as the app.
    configure_file(plasmoid-metadata.json.in ${CMAKE_CURRENT_BINARY_DIR}/plasmoid/metadata.json @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/plasmoid/metadata.json DESTINATION ${KDE_INSTALL_DATADIR}/plasma/plasmoids/io.github.onuralpszr.telly.applet)
    install(DIRECTORY icons/devices/ DESTINATION ${KDE_INSTALL_DATADIR}/plasma/plasmoids/io.github.onuralpszr.telly.applet/contents/icons)
endif()
