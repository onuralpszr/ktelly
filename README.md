<!--
SPDX-FileCopyrightText: 2026 Telly contributors
SPDX-License-Identifier: CC0-1.0
-->

<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/telly-banner-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="assets/telly-banner-light.svg">
  <img src="assets/telly-banner-light.svg" width="560" alt="Telly, share your screen to a TV or display from KDE Plasma">
</picture>

<br>

[![CI](https://img.shields.io/github/actions/workflow/status/onuralpszr/telly/ci.yml?branch=main&label=CI&logo=githubactions&logoColor=white)](https://github.com/onuralpszr/telly/actions/workflows/ci.yml)
[![Status: beta](https://img.shields.io/badge/status-beta-f67400?logo=kde&logoColor=white)](#-what-it-does)
[![Release](https://img.shields.io/github/v/release/onuralpszr/telly?sort=semver&label=release&logo=github&logoColor=white&color=3daee9)](https://github.com/onuralpszr/telly/releases/latest)
[![License](https://img.shields.io/badge/license-GPL--3.0--or--later-blue?logo=gnu&logoColor=white)](LICENSES/GPL-3.0-or-later.txt)
[![REUSE](https://api.reuse.software/badge/github.com/onuralpszr/telly)](https://api.reuse.software/info/github.com/onuralpszr/telly)

[![COPR](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fcopr.fedorainfracloud.org%2Fapi_3%2Fpackage%2F%3Fownername%3Dthunderbirdtr%26projectname%3Dtelly%26packagename%3Dtelly%26with_latest_build%3Dtrue&query=%24.builds.latest.state&label=COPR&logo=fedora&logoColor=white&color=51a2da)](https://copr.fedorainfracloud.org/coprs/thunderbirdtr/telly/)
[![Fedora review](https://img.shields.io/badge/Fedora-in%20review-51a2da?logo=fedora&logoColor=white)](https://bugzilla.redhat.com/show_bug.cgi?id=2600011)
[![build result](https://build.opensuse.org/projects/home:osezer/packages/telly/badge.svg?type=default)](https://build.opensuse.org/package/show/home:osezer/telly)
[![Tumbleweed](https://img.shields.io/obs/home:osezer/telly/openSUSE_Tumbleweed/x86_64?label=Tumbleweed&logo=opensuse&logoColor=white)](https://build.opensuse.org/package/show/home:osezer/telly)
[![Leap 16](https://img.shields.io/obs/home:osezer/telly/openSUSE_Leap_16.0/x86_64?label=Leap%2016&logo=opensuse&logoColor=white)](https://build.opensuse.org/package/show/home:osezer/telly)
[![Flatpak](https://img.shields.io/badge/Flatpak-bundle-4a90d9?logo=flatpak&logoColor=white)](https://github.com/onuralpszr/telly/releases/latest)

[![KDE Plasma 6](https://img.shields.io/badge/KDE%20Plasma-6-1d99f3?logo=kde&logoColor=white)](https://kde.org/plasma-desktop/)
[![Qt 6](https://img.shields.io/badge/Qt-6-41cd52?logo=qt&logoColor=white)](https://www.qt.io/)
[![GStreamer](https://img.shields.io/badge/GStreamer-1.x-e2343e?logo=gstreamer&logoColor=white)](https://gstreamer.freedesktop.org/)
[![C++17](https://img.shields.io/badge/C%2B%2B-17-00599c?logo=cplusplus&logoColor=white)](https://en.cppreference.com/w/cpp/17)

</div>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="screenshots/devices-dark.png">
    <img src="screenshots/devices-light.png" width="460" alt="The Telly window with TVs, a Chromecast and a projector, each in its own group">
  </picture>
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="screenshots/widget-dark.png">
    <img src="screenshots/widget-light.png" width="400" alt="The Telly widget in the Plasma system tray">
  </picture>
</p>

> [!NOTE]
> 🚧 **Telly is in beta.** It works well on the TVs we have tried, but things can still change or break between releases. If something goes wrong, please [open an issue](https://github.com/onuralpszr/telly/issues) with a [debug log](#-reporting-problems).

## ✨ What it does

Telly puts your screen on the TV. It finds the TVs and other screens on your home network, and you pick one and press **Share**. No cables, no extra box, and no app on the TV.

- 🖥️ **Share your screen** or a single window, with sound.
- 🎬 **Play video and music files** on the TV, with subtitles.
- 🔎 **Finds devices on its own.** If one hides, type its IP address.
- 📌 **Lives in the system tray** on Plasma, like the Bluetooth and Network widgets.
- ⚡ **Uses your graphics card** to encode the video when it can, so the computer stays cool.

You always pick the device first and then what to share, so you know where your screen is going.

## 📺 Works with

| | Device | How Telly talks to it |
|:---:|---|---|
| <img src="src/icons/devices/device-tv.svg" width="40" alt=""> | **Smart TVs** from Samsung, LG, Sony, Philips and others | DLNA, which almost every smart TV has. Tested on a Samsung 7 Series. |
| <img src="src/icons/devices/device-cast.svg" width="40" alt=""> | **Chromecast**, Google TV Streamer and TVs with Chromecast built in | Google Cast. If one does not show up, add it as `cast://` and its address, like `cast://192.168.1.42`. |
| <img src="src/icons/devices/device-projector.svg" width="40" alt=""> | **Projectors** with network playback | DLNA |
| <img src="src/icons/devices/device-display.svg" width="40" alt=""> | **Other screens and media players** | DLNA |

### 🧪 Miracast (experimental)

Miracast is the Screen Mirroring many TVs have, over Wi-Fi Direct instead of your home network. Telly can find Miracast TVs now, and sharing to them is the next step.

- 🔘 **Turn it on:** Settings, Experimental, **Find Miracast TVs over Wi-Fi Direct**.
- 📺 **On the TV:** open Source, then Screen Mirroring, and search again.
- 📶 **Your Wi-Fi:** stays connected. Telly only looks, it does not connect yet.
- 💻 **Needs:** NetworkManager and a Wi-Fi card that can do Wi-Fi Direct. If `iw list` shows `P2P-client` under the supported modes, yours can.

#### 🙋 Help us test

We only have a few TVs here, so every report helps. Turn on the debug log, turn on Miracast, search with the TV in Screen Mirroring mode, and [open an issue](https://github.com/onuralpszr/telly/issues) with:

- 📺 the TV brand and model
- 💻 your Wi-Fi card (`lspci` or `lsusb` shows it) and distribution
- 📄 the debug log, and whether the TV showed up

Ideas and pull requests for the Miracast part are welcome too. [docs/miracast.md](docs/miracast.md) has what is done and what is left.

### ⏱️ About the delay

TVs keep a few seconds of video in a buffer before they play it, so the picture on the TV is a few seconds behind your screen. On Google Cast it is about five seconds. That is fine for films, videos and slides, but not for games. If the picture stutters, pick **Low** quality in Settings: Telly also lowers the quality on its own when the Wi-Fi cannot keep up.

## 🎬 Playing files

Press the film button next to a TV, or right click a file in Dolphin and open it with Telly.

- The TV plays the file itself at full quality, so you can pause and skip with its remote or from the Telly window.
- Subtitles next to the film, like `Film.srt` or `Film.en.srt`, are found on their own, even older ones that are not in UTF-8.
- If the TV cannot play a file, for example a film with DTS sound, Telly converts it while it plays. Skipping does not work then.
- Pick several videos and songs to make a small playlist. They play one after another, and the ⏮️ and ⏭️ buttons jump between them. From a terminal: `telly --cast 192.168.1.9 song1.mp3 song2.mp3 film.mkv`.

## 📦 Install

### Fedora (COPR)

```bash
sudo dnf copr enable thunderbirdtr/telly
sudo dnf install telly
```

After installing, log out and back in once so Plasma finds the tray widget.

Telly used to be called Ktelly. If you have Ktelly installed, switch to the new repository and your saved TVs and settings come along:

```bash
sudo dnf copr remove thunderbirdtr/ktelly
sudo dnf copr enable thunderbirdtr/telly
sudo dnf install telly
```

### openSUSE

From the [openSUSE Build Service](https://build.opensuse.org/package/show/home:osezer/telly).

Tumbleweed:

```bash
sudo zypper addrepo https://download.opensuse.org/repositories/home:osezer/openSUSE_Tumbleweed/home:osezer.repo
sudo zypper refresh
sudo zypper install telly
```

Leap 16:

```bash
sudo zypper addrepo https://download.opensuse.org/repositories/home:osezer/openSUSE_Leap_16.0/home:osezer.repo
sudo zypper refresh
sudo zypper install telly
```

- 🔑 The first refresh asks to trust the repository key; answer `a`.
- 🖱️ Prefer clicking? Use the [one click install](https://software.opensuse.org/download.html?project=home:osezer&package=telly) page.
- 🔄 Log out and back in once after installing, so Plasma finds the tray widget.

### Flatpak

Download `telly.flatpak` from the [latest release](https://github.com/onuralpszr/telly/releases/latest), then:

```bash
flatpak install ./telly.flatpak
```

- 📌 **Tray:** the Plasma widget cannot come with a Flatpak, so Telly shows a classic tray icon with the same menu.
- 🔄 **Updates:** after an update, Telly switches to the new version on its own once nothing is being shared.
- 🧱 **Firewall:** open the ports by hand, see [Firewall](#-firewall).
- 📁 **Debug logs:** in `~/.var/app/io.github.onuralpszr.telly/.local/state/telly/`.

### 🎞️ Video encoder

Telly needs an H.264 encoder for GStreamer. It picks the fastest one that works: your graphics card first, then x264, then OpenH264, which Fedora and openSUSE ship by default. You can choose one yourself in Settings.

#### Faster sharing with your graphics card

Encoding on the graphics card keeps the delay low and the computer cool. It needs a driver that can encode H.264:

| Graphics card | Fedora |
|---|---|
| NVIDIA | the NVIDIA driver and `gstreamer1-plugins-bad-free` |
| AMD | `mesa-va-drivers-freeworld` from [RPM Fusion](https://rpmfusion.org) |
| Intel | `intel-media-driver` from [RPM Fusion](https://rpmfusion.org) |

On openSUSE, `sudo zypper install opi && opi codecs` sets up Packman, which has the full AMD and Intel drivers.

Fedora's own AMD driver leaves H.264 encoding out, which is why it comes from RPM Fusion. If your graphics card is not listed in Settings after installing, run `rm ~/.cache/gstreamer-1.0/registry.*.bin` and start Telly again.

## 🛠️ Build from source

You need CMake, Extra CMake Modules, Qt 6, KDE Frameworks 6 (Config, CoreAddons, I18n, StatusNotifierItem and Kirigami), GStreamer and PipeWire development files.

```bash
cmake -S . -B build
cmake --build build
./build/bin/telly
```

Some handy options:

```bash
telly --list                # print the devices on your network
telly --cast 192.168.1.9    # share to a device without the window
telly --cast cast://192.168.1.42   # share to a Chromecast
telly --cast 192.168.1.9 --test   # send a test picture with a clock
telly --hidden              # start in the tray
telly --debug               # log everything and save it to a file
```

To run the same test CI runs, which shares a test picture to a pretend TV and a pretend Chromecast on your own machine:

```bash
tests/smoke-test.sh build/bin/telly
```

## 🧱 Firewall

The TV connects back to your computer to play the video, so a firewall has to let it in. Telly uses two fixed ports:

| Port | Used for |
|---|---|
| TCP 47800 | the TV plays the video from here |
| UDP 47801 | devices answer the search here, Chromecasts too |

openSUSE turns on firewalld by default, as do some other distributions. With the Telly package installed, allow it in your current zone with:

```bash
sudo firewall-cmd --add-service=telly
sudo firewall-cmd --permanent --add-service=telly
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

When the firewall blocks Telly, devices may not show up in the search, and a TV may say it could not play, or Telly reports that Play timed out.

## 🐞 Reporting problems

Device missing or not playing? Turn on the debug log and try again:

```bash
telly --debug          # restarts Telly with logging on
telly --list --debug   # only searching, for a device that does not show up
```

- 🔘 **Or from the app:** turn on **Save a debug log** in Settings or the tray menu.
- 📁 **Where:** `~/.local/state/telly/`, one file per run, like `telly-2026-12-16_22-38-59.log`
- 📺 **Per TV:** each TV gets its own file next to it, like `telly-2026-12-16_22-38-59-Living Room TV.log`
- 🧹 **Cleanup:** logs older than two weeks are deleted.
- 🐛 **Send it:** attach the file to a [new issue](https://github.com/onuralpszr/telly/issues).
- 🔒 **Privacy:** the log has the names and addresses of devices on your network, so look it over first.

## 🤝 Contributing

Bug reports and pull requests are welcome. The code follows the KDE style, and `cmake --build build --target clang-format` formats it for you. Every file carries an SPDX license header, which the [REUSE](https://reuse.software) check in CI looks for.

Releases and packaging are described in [docs/releasing.md](docs/releasing.md).

## 📄 License

Telly is free software under the [GNU General Public License v3.0 or later](LICENSES/GPL-3.0-or-later.txt).

## 🍻 openSUSE Bar

[![openSUSE Bar](https://img.shields.io/badge/meetup-openSUSE%20Bar-6da741?logo=opensuse&logoColor=white)](https://meet.opensuse.org/bar)
[![Code of Conduct](https://img.shields.io/badge/code%20of%20conduct-openSUSE-6da741?logo=opensuse&logoColor=white)](https://en.opensuse.org/Code_of_Conduct)

This project is developed mostly at the [openSUSE Bar](https://en.opensuse.org/openSUSE:Bar), a place where everyone from the community can hang out, meet new people and just have a good time. We fix stuff together, contribute, talk about basically everything, help others and have a lot of fun.

The openSUSE Bar operates under the [openSUSE Code of Conduct](https://en.opensuse.org/Code_of_Conduct).
