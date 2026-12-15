# SPDX-FileCopyrightText: 2026 Ktelly contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Everything except the user interface, shared by the app and the tests.
add_library(ktellycore STATIC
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
)
target_include_directories(ktellycore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_BINARY_DIR})
target_link_libraries(ktellycore PUBLIC
    Qt6::Core Qt6::Network Qt6::DBus
    KF6::ConfigCore KF6::I18n
    PkgConfig::GST
    PkgConfig::GSTPBUTILS
    PkgConfig::PIPEWIRE
)

add_executable(ktelly
    main.cpp
    notifier.cpp notifier.h
    tray.cpp tray.h
)

qt_add_qml_module(ktelly
    URI io.github.ktelly
    VERSION 1.0
    QML_FILES qml/Main.qml
    RESOURCES icons/io.github.ktelly.svg icons/io.github.ktelly-symbolic.svg
)

target_include_directories(ktelly PRIVATE ${CMAKE_BINARY_DIR})

target_link_libraries(ktelly PRIVATE
    ktellycore
    Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2
    KF6::CoreAddons KF6::I18nQml KF6::StatusNotifierItem
)

install(TARGETS ktelly ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
install(FILES io.github.ktelly.desktop DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES ${PROJECT_SOURCE_DIR}/docs/ktelly.1 DESTINATION ${KDE_INSTALL_MANDIR}/man1)
install(FILES io.github.ktelly.metainfo.xml DESTINATION ${KDE_INSTALL_METAINFODIR})
install(FILES icons/io.github.ktelly.svg icons/io.github.ktelly-symbolic.svg DESTINATION ${KDE_INSTALL_FULL_ICONDIR}/hicolor/scalable/apps)

# A firewalld service, so "firewall-cmd --add-service=ktelly" opens the ports Ktelly uses.
option(INSTALL_FIREWALLD_SERVICE "Install a firewalld service definition" ON)
if(INSTALL_FIREWALLD_SERVICE)
    install(FILES firewalld/ktelly.xml DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/firewalld/services)
endif()

# Lets the Plasma widget start Ktelly in the background when it needs it.
configure_file(io.github.ktelly.service.in ${CMAKE_CURRENT_BINARY_DIR}/io.github.ktelly.service)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/io.github.ktelly.service DESTINATION ${KDE_INSTALL_DBUSSERVICEDIR})

option(BUILD_PLASMA_WIDGET "Install the Ktelly widget for the Plasma system tray" ON)
if(BUILD_PLASMA_WIDGET)
    install(DIRECTORY plasmoid/ DESTINATION ${KDE_INSTALL_DATADIR}/plasma/plasmoids/io.github.ktelly.applet)
endif()
