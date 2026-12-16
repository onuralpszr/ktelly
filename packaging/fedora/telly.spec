# SPDX-FileCopyrightText: 2026 Telly contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The spec for Fedora itself. COPR and openSUSE use packaging/rpm/telly.spec.

Name:           telly
Version:        0.6.0
Release:        %autorelease
Summary:        Share your screen, videos and music to a TV or Chromecast

# The program is GPL-3.0-or-later. The icons, desktop entry, AppStream data,
# D-Bus service file and widget metadata are CC0-1.0.
License:        GPL-3.0-or-later AND CC0-1.0
URL:            https://github.com/onuralpszr/telly
Source:         %{url}/archive/v%{version}/%{name}-%{version}.tar.gz

BuildRequires:  cmake
BuildRequires:  extra-cmake-modules
BuildRequires:  gcc-c++
BuildRequires:  cmake(Qt6Core)
BuildRequires:  cmake(Qt6DBus)
BuildRequires:  cmake(Qt6Gui)
BuildRequires:  cmake(Qt6Network)
BuildRequires:  cmake(Qt6Qml)
BuildRequires:  cmake(Qt6Quick)
BuildRequires:  cmake(Qt6QuickControls2)
BuildRequires:  cmake(Qt6Test)
BuildRequires:  cmake(Qt6Widgets)
BuildRequires:  cmake(KF6Config)
BuildRequires:  cmake(KF6CoreAddons)
BuildRequires:  cmake(KF6I18n)
BuildRequires:  cmake(KF6StatusNotifierItem)
BuildRequires:  pkgconfig(gstreamer-1.0)
BuildRequires:  pkgconfig(gstreamer-app-1.0)
BuildRequires:  pkgconfig(gstreamer-pbutils-1.0)
BuildRequires:  pkgconfig(libpipewire-0.3)
BuildRequires:  desktop-file-utils
BuildRequires:  firewalld-filesystem
BuildRequires:  libappstream-glib

# QML modules the window and the tray widget load at run time
Requires:       kf6-kirigami
Requires:       qt6-qtdeclarative
# Screen capture
Requires:       xdg-desktop-portal
Requires:       pipewire-gstreamer
# The video pipeline: H.264 and AAC encoders, MPEG-TS and HLS
Requires:       gstreamer1-plugins-base
Requires:       gstreamer1-plugins-good
Requires:       gstreamer1-plugins-bad-free
# Owns the folder of the firewalld service
Requires:       firewalld-filesystem
Recommends:     gstreamer1-plugin-openh264
# On Plasma, screen sharing goes through the KDE portal. Other desktops bring their own.
Recommends:     (xdg-desktop-portal-kde if plasma-workspace)

%description
Telly finds TVs, Chromecasts and other screens on your home network and
shows your screen, a single window, or a video or music file on them. It
talks DLNA to smart TVs and Google Cast to Chromecast and Google TV, and
comes with a window and a Plasma tray widget.

%prep
%autosetup -p1

%build
%cmake -DBUILD_TESTING=ON
%cmake_build

%install
%cmake_install

%check
%ctest
desktop-file-validate %{buildroot}%{_datadir}/applications/io.github.onuralpszr.telly.desktop
appstream-util validate-relax --nonet %{buildroot}%{_metainfodir}/io.github.onuralpszr.telly.metainfo.xml

%post
# Let a running firewalld know about the telly service right away.
%firewalld_reload

%files
%license LICENSES/GPL-3.0-or-later.txt LICENSES/CC0-1.0.txt
%doc README.md
%{_bindir}/telly
%{_mandir}/man1/telly.1*
%{_datadir}/applications/io.github.onuralpszr.telly.desktop
%{_metainfodir}/io.github.onuralpszr.telly.metainfo.xml
%{_datadir}/icons/hicolor/scalable/apps/io.github.onuralpszr.telly.svg
%{_datadir}/icons/hicolor/scalable/apps/io.github.onuralpszr.telly-symbolic.svg
%{_datadir}/dbus-1/services/io.github.onuralpszr.telly.service
%{_prefix}/lib/firewalld/services/telly.xml
%dir %{_datadir}/plasma
%dir %{_datadir}/plasma/plasmoids
%{_datadir}/plasma/plasmoids/io.github.onuralpszr.telly.applet/

%changelog
%autochangelog
