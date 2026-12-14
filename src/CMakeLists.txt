# SPDX-FileCopyrightText: 2026 Ktelly contributors
# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(ktelly
    main.cpp
    backend.cpp backend.h
    discovery.cpp discovery.h
    renderer.cpp renderer.h
    portal.cpp portal.h
    stream.cpp stream.h
    tray.cpp tray.h
)

qt_add_qml_module(ktelly
    URI io.github.ktelly
    VERSION 1.0
    QML_FILES qml/Main.qml
)

target_include_directories(ktelly PRIVATE ${CMAKE_BINARY_DIR})

target_link_libraries(ktelly PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::DBus
    KF6::CoreAddons KF6::I18n KF6::I18nQml KF6::StatusNotifierItem
    PkgConfig::GST
    PkgConfig::PIPEWIRE
)

install(TARGETS ktelly ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
