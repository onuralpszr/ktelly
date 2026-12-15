<!--
SPDX-FileCopyrightText: 2026 Ktelly contributors
SPDX-License-Identifier: CC0-1.0
-->

<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/ktelly-banner-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="assets/ktelly-banner-light.svg">
  <img src="assets/ktelly-banner-light.svg" width="560" alt="Ktelly, share your screen to a TV or display from KDE Plasma">
</picture>

<br>

[![CI](https://github.com/onuralpszr/ktelly/actions/workflows/ci.yml/badge.svg)](https://github.com/onuralpszr/ktelly/actions/workflows/ci.yml)
[![COPR](https://copr.fedorainfracloud.org/coprs/thunderbirdtr/ktelly/package/ktelly/status_image/last_build.png)](https://copr.fedorainfracloud.org/coprs/thunderbirdtr/ktelly/)
[![Release](https://img.shields.io/github/v/release/onuralpszr/ktelly?sort=semver)](https://github.com/onuralpszr/ktelly/releases/latest)
[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue.svg)](LICENSES/GPL-3.0-or-later.txt)
[![REUSE status](https://api.reuse.software/badge/github.com/onuralpszr/ktelly)](https://api.reuse.software/info/github.com/onuralpszr/ktelly)
[![KDE Plasma 6](https://img.shields.io/badge/KDE%20Plasma-6-1d99f3?logo=kde&logoColor=white)](https://kde.org/plasma-desktop/)
[![Qt 6](https://img.shields.io/badge/Qt-6-41cd52?logo=qt&logoColor=white)](https://www.qt.io/)

</div>

## What it does

Ktelly finds the TVs and other displays on your home network and shows your screen or a single window on them, sound included.

You pick the device first and then choose what to share, so you always know where your screen is going. If a device does not show up on its own, type its IP address and Ktelly will find it.

It also plays video and music files on the TV, subtitles included. Press the film button next to a TV, or right click a file in Dolphin and open it with Ktelly. The TV plays the file itself, at full quality, so you can pause and skip with its remote or from the Ktelly window, and the laptop barely does any work. Subtitles next to the film, like `Film.srt` or `Film.en.srt`, are found on their own, and old Turkish, Greek, Russian and other subtitle files that are not in UTF-8 still show the right letters. When a TV cannot play a file, for example a film with DTS sound, Ktelly converts it while it plays and draws the subtitles into the picture; skipping does not work then.

On Plasma, Ktelly lives in the system tray like the Bluetooth and Network widgets. Click it, press Share next to your TV and choose a screen or window. It starts on its own when the widget needs it, so you never have to open the app first. On other desktops a classic tray icon with a menu does the same job.

## Works with

- **DLNA**, which most smart TVs from Samsung, LG, Sony, Philips and others support. Tested on a Samsung 7 Series TV.
- **Google Cast**: Chromecast, Google TV Streamer and TVs with Chromecast built in. If one does not show up, add it with `cast://` and its address, for example `cast://192.168.1.42`.

Miracast is not supported, since it needs Wi-Fi Direct instead of your home network.

There is a delay of a few seconds between your screen and the TV, because the TV buffers the video before it plays it. On Google Cast devices it is a little longer, about five seconds. That is fine for videos and slides, but not for games.

## Install

### Fedora (COPR)

```bash
sudo dnf copr enable thunderbirdtr/ktelly
sudo dnf install ktelly
```

After installing, log out and back in once so Plasma finds the tray widget.

### openSUSE

Tumbleweed:

```bash
sudo zypper addrepo https://copr.fedorainfracloud.org/coprs/thunderbirdtr/ktelly/repo/opensuse-tumbleweed/thunderbirdtr-ktelly-opensuse-tumbleweed.repo
sudo zypper --gpg-auto-import-keys refresh
sudo zypper install ktelly
```

Leap 16:

```bash
sudo zypper addrepo https://copr.fedorainfracloud.org/coprs/thunderbirdtr/ktelly/repo/opensuse-leap-16.0/thunderbirdtr-ktelly-opensuse-leap-16.0.repo
sudo zypper --gpg-auto-import-keys refresh
sudo zypper install ktelly
```

After installing, log out and back in once so Plasma finds the tray widget.

### Flatpak

Download `ktelly.flatpak` from the [latest release](https://github.com/onuralpszr/ktelly/releases/latest), then:

```bash
flatpak install ./ktelly.flatpak
```

### Video encoder

Ktelly needs an H.264 encoder for GStreamer. It picks the fastest one that works: your graphics card first, then x264, then OpenH264, which Fedora and openSUSE ship by default. You can choose one yourself in Settings.

#### Faster sharing with your graphics card

Encoding on the graphics card keeps the delay low and the computer cool. It needs a driver that can encode H.264:

| Graphics card | Fedora |
|---|---|
| NVIDIA | the NVIDIA driver and `gstreamer1-plugins-bad-free` |
| AMD | `mesa-va-drivers-freeworld` from [RPM Fusion](https://rpmfusion.org) |
| Intel | `intel-media-driver` from [RPM Fusion](https://rpmfusion.org) |

On openSUSE, `sudo zypper install opi && opi codecs` sets up Packman, which has the full AMD and Intel drivers.

Fedora's own AMD driver leaves H.264 encoding out, which is why it comes from RPM Fusion. If your graphics card is not listed in Settings after installing, run `rm ~/.cache/gstreamer-1.0/registry.*.bin` and start Ktelly again.

## Build from source

You need CMake, Extra CMake Modules, Qt 6, KDE Frameworks 6 (Config, CoreAddons, I18n, StatusNotifierItem and Kirigami), GStreamer and PipeWire development files.

```bash
cmake -S . -B build
cmake --build build
./build/bin/ktelly
```

Some handy options:

```bash
ktelly --list                # print the devices on your network
ktelly --cast 192.168.1.9    # share to a device without the window
ktelly --cast cast://192.168.1.42   # share to a Chromecast
ktelly --cast 192.168.1.9 --test   # send a test picture with a clock
ktelly --hidden              # start in the tray
ktelly --debug               # log everything and save it to a file
```

To run the same test CI runs, which shares a test picture to a pretend TV and a pretend Chromecast on your own machine:

```bash
tests/smoke-test.sh build/bin/ktelly
```

## Firewall

The TV connects back to your computer to play the video, so a firewall has to let it in. Ktelly uses two fixed ports:

| Port | Used for |
|---|---|
| TCP 47800 | the TV plays the video from here |
| UDP 47801 | devices answer the search here, Chromecasts too |

openSUSE turns on firewalld by default, as do some other distributions. With the Ktelly package installed, allow it in your current zone with:

```bash
sudo firewall-cmd --add-service=ktelly
sudo firewall-cmd --permanent --add-service=ktelly
```

Without the package, for example from Flatpak, open the ports instead:

```bash
sudo firewall-cmd --add-port=47800/tcp --add-port=47801/udp
sudo firewall-cmd --permanent --add-port=47800/tcp --add-port=47801/udp
```

On Ubuntu and others that use ufw:

```bash
sudo ufw allow 47800/tcp
sudo ufw allow 47801/udp
```

When the firewall blocks Ktelly, devices may not show up in the search, and a TV may say it could not play, or Ktelly reports that Play timed out.

## Reporting problems

If a device does not show up or will not play, run Ktelly in debug mode and try again:

```bash
ktelly --debug
```

This closes a Ktelly that is already running first. You can also turn on **Save a debug log** in Settings or in the tray menu; the notification that follows has a button to open the folder. Either way Ktelly logs everything it does and saves it to `~/.local/state/ktelly/ktelly.log`. Each TV also gets a file of its own next to it, like `ktelly-Living Room TV.log`, with only the lines from sharing to that TV. Attach that file to a [new issue](https://github.com/onuralpszr/ktelly/issues). `ktelly --list --debug` is enough when a device is missing: the log then lists every device on your network and why each one was left out, Chromecasts included.

The log holds the names and addresses of devices on your home network, so look it over before you share it.

## Contributing

Bug reports and pull requests are welcome. The code follows the KDE style, and `cmake --build build --target clang-format` formats it for you. Every file carries an SPDX license header, which the [REUSE](https://reuse.software) check in CI looks for.

Releases and packaging are described in [docs/releasing.md](docs/releasing.md).

## License

Ktelly is free software under the [GNU General Public License v3.0 or later](LICENSES/GPL-3.0-or-later.txt).
