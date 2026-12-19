# SPDX-FileCopyrightText: 2026 Telly contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# One spec for Fedora, COPR and openSUSE (OBS).

Name:           telly
Version:        0.7.0
Release:        1%{?dist}
Summary:        Share your screen to a TV or another display
License:        GPL-3.0-or-later
URL:            https://github.com/onuralpszr/telly
Source0:        %{url}/archive/v%{version}/%{name}-%{version}.tar.gz

BuildRequires:  cmake >= 3.22
BuildRequires:  gcc-c++
BuildRequires:  cmake(Qt6Core)
BuildRequires:  cmake(Qt6DBus)
BuildRequires:  cmake(Qt6Gui)
BuildRequires:  cmake(Qt6Network)
BuildRequires:  cmake(Qt6Qml)
BuildRequires:  cmake(Qt6Quick)
BuildRequires:  cmake(Qt6QuickControls2)
BuildRequires:  cmake(Qt6Widgets)
BuildRequires:  cmake(Qt6Test)
BuildRequires:  cmake(KF6Config)
BuildRequires:  cmake(KF6CoreAddons)
BuildRequires:  cmake(KF6I18n)
BuildRequires:  cmake(KF6StatusNotifierItem)
BuildRequires:  pkgconfig(gstreamer-1.0)
BuildRequires:  pkgconfig(gstreamer-app-1.0)
BuildRequires:  pkgconfig(gstreamer-pbutils-1.0)
BuildRequires:  pkgconfig(libpipewire-0.3)
BuildRequires:  desktop-file-utils
%if 0%{?suse_version}
BuildRequires:  firewall-macros
BuildRequires:  kf6-extra-cmake-modules
BuildRequires:  appstream-glib
%else
BuildRequires:  firewalld-filesystem
BuildRequires:  extra-cmake-modules
BuildRequires:  libappstream-glib
%endif


# Runtime pieces: the window, screen capture and the video pipeline

%if 0%{?suse_version}
Requires:       kf6-kcoreaddons-imports
Requires:       kf6-kirigami-imports
Requires:       qt6-declarative-imports
Requires:       xdg-desktop-portal
Requires:       pipewire
Requires:       gstreamer-plugin-pipewire
Requires:       gstreamer-plugins-base
Requires:       gstreamer-plugins-good
Requires:       gstreamer-plugins-bad
Recommends:     gstreamer-plugin-openh264
# On Plasma, screen sharing goes through the KDE portal. Other desktops bring their own.
Recommends:     (xdg-desktop-portal-kde if plasma6-workspace)
%else
Requires:       firewalld-filesystem
Requires:       kf6-kirigami
Requires:       qt6-qtdeclarative
Requires:       xdg-desktop-portal
Requires:       pipewire-gstreamer
Requires:       gstreamer1-plugins-base
Requires:       gstreamer1-plugins-good
Requires:       gstreamer1-plugins-bad-free
Recommends:     gstreamer1-plugin-openh264
# On Plasma, screen sharing goes through the KDE portal. Other desktops bring their own.
Recommends:     (xdg-desktop-portal-kde if plasma-workspace)
%endif

%description
Telly finds TVs and other displays on your home network and shows your
screen or a single window on them. Pick a device first, then choose what to
share. You can also share straight from the tray icon.

%prep
%autosetup -p1

%build
%cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTING=ON
%cmake_build

%install
%cmake_install
# Translations come from Weblate. Until the first one lands the list would be empty,
# which rpm refuses, so the README goes in it instead.
%find_lang %{name} --all-name || echo "%%doc README.md" > %{name}.lang
grep -q README %{name}.lang || echo "%%doc README.md" >> %{name}.lang

%check
%ctest
desktop-file-validate %{buildroot}%{_datadir}/applications/io.github.onuralpszr.telly.desktop
appstream-util validate-relax --nonet %{buildroot}%{_datadir}/metainfo/io.github.onuralpszr.telly.metainfo.xml

%post
# Let a running firewalld know about the telly service right away.
%firewalld_reload

%files -f %{name}.lang
%license LICENSES/GPL-3.0-or-later.txt
%{_bindir}/telly
%{_datadir}/applications/io.github.onuralpszr.telly.desktop
%{_datadir}/metainfo/io.github.onuralpszr.telly.metainfo.xml
%{_datadir}/icons/hicolor/scalable/apps/io.github.onuralpszr.telly.svg
%{_datadir}/icons/hicolor/scalable/apps/io.github.onuralpszr.telly-symbolic.svg
%{_datadir}/dbus-1/services/io.github.onuralpszr.telly.service
%if 0%{?suse_version}
%dir %{_prefix}/lib/firewalld
%dir %{_prefix}/lib/firewalld/services
%endif
%{_prefix}/lib/firewalld/services/telly.xml
%{_datadir}/plasma/plasmoids/io.github.onuralpszr.telly.applet/

%changelog
* Sat Dec 19 2026 Telly contributors - 0.7.0-1
- Experimental: share the screen to Miracast TVs over Wi-Fi Direct, with home Wi-Fi kept connected.
- telly --miracast shares to a Miracast TV from a terminal.
- Every Miracast try is saved in a debug log.
- Warnings have a Dismiss button, and playing a file from a TV no longer asks which TV.

* Thu Dec 17 2026 Telly contributors - 0.6.3-1
- Same as 0.6.2, released again because the GitHub release could not be built.

* Wed Dec 16 2026 Telly contributors - 0.6.2-1
- The tray icon and window icon show up again when the icon theme does not have Telly's icon, for example inside the Flatpak.

* Wed Dec 16 2026 Telly contributors - 0.6.1-1
- A new Breeze blue icon with a Plasma titlebar, the license file in the Flatpak, and shorter app store text with a firewall note.

* Wed Dec 16 2026 Telly contributors - 0.6.0-1
- New app ID io.github.onuralpszr.telly for Flathub, an experimental Miracast search, screenshots, and Flatpak updates that restart Telly on their own.

* Wed Dec 16 2026 Telly contributors - 0.5.4-1
- The telly firewall service shows up right after installing.

* Wed Dec 16 2026 Telly contributors - 0.5.3-1
- The tray widget shows the right version, author and description.

* Wed Dec 16 2026 Telly contributors - 0.5.2-1
- Telly restarts into the new version after an update, and has an About page.

* Wed Dec 16 2026 Telly contributors - 0.5.1-1
- Telly no longer pulls Plasma onto other desktops, and the screen sharing error names the right package for GNOME, Sway, Hyprland and others.

* Wed Dec 16 2026 Telly contributors - 0.5.0-1
- Play several videos and songs one after another, with next and previous buttons.

* Wed Dec 16 2026 Telly contributors - 0.4.1-1
- Chromecast plays a shared screen smoothly and with sound again, and every debug log now has the date and time in its name.

* Tue Dec 15 2026 Telly contributors - 0.4.0-1
- Sharing stays smoother on slow Wi-Fi.

* Tue Dec 15 2026 Telly contributors - 0.3.4-1
- Play video and music files on a TV with subtitles, and much less delay on Samsung and other DLNA TVs.

* Tue Dec 15 2026 Telly contributors - 0.3.3-1
- Screen sharing works again (broken in 0.3.1 and 0.3.2), no more freezing when the video cannot start, faster updates when the screen stops changing, TVs show the computer's name, and a log file for each TV

* Tue Dec 15 2026 Telly contributors - 0.3.2-1
- Graphics card encoding for NVIDIA, AMD and Intel, a settings page for the encoder, smoothness and quality, a debug log switch with a button to open its folder, and faster sound and picture

* Tue Dec 15 2026 Telly contributors - 0.3.1-1
- Sound on Chromecast, shorter delay, no more stretched picture, Cast connection retries and a tray icon right after installing

* Tue Dec 15 2026 Telly contributors - 0.3.0-1
- Google Cast support: share to Chromecast, Google TV and TVs with Cast built in

* Tue Dec 15 2026 Telly contributors - 0.2.0-1
- Debug mode with a log file, better support for LG TVs, fixed ports with a firewalld service, unit tests and translation templates

* Tue Dec 15 2026 Telly contributors - 0.1.0-1
- First release
