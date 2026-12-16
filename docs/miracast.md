<!--
SPDX-FileCopyrightText: 2026 Telly contributors
SPDX-License-Identifier: CC0-1.0
-->

# Miracast

Miracast (Wi-Fi Display, WFD) lets a TV show your screen without being on your home network. The laptop and the TV talk directly over Wi-Fi Direct (P2P). This is work in progress on the `wifi-direct` branch.

## What works

Finding TVs. `WifiDirectDiscovery` in `src/wfdiscovery.cpp` talks to NetworkManager over D-Bus:

1. Looks for a device of type wifi-p2p (30), like `p2p-dev-wlP6s6`.
2. Calls `StartFind` on `org.freedesktop.NetworkManager.Device.WifiP2P`, and again every 20 seconds because a find ends after 30.
3. Reads `WfdIEs` of each peer from `PeerAdded`, and listens for `PropertiesChanged` because a TV often shows up before its WFD data does.
4. Parses the WFD Device Information subelement (ID 0): device type, whether a session is possible right now, HDCP, the RTSP port and the max throughput.
5. Reports peers that are a primary sink or dual role. `StopFind` when done.

In the app it is off until **Find Miracast TVs over Wi-Fi Direct** is turned on in Settings, Experimental. The TVs then show up under their own heading, without a Share button yet. `telly --list` uses it when the machine has a Wi-Fi Direct device, and prints Miracast TVs next to the DLNA and Cast ones. `telly --debug --list` also logs every peer and its raw WFD bytes.

The parser is covered by `autotests/wfdtest.cpp`.

Nothing here changes the Wi-Fi connection or saves any NetworkManager setting. The home Wi-Fi stays up during a find.

## How it was tested

- Fedora 45 aarch64, kernel 7.3, MediaTek MT7925 (mt7925e), NetworkManager 1.58.1, wpa_supplicant 2.12.
- `iw list` allows `managed + P2P-client <= 2, P2P-GO <= 1, P2P-device <= 1, channels <= 2`, so P2P runs next to the home Wi-Fi.
- `StartFind` works as a normal user (no root, no polkit prompt) and NetworkManager runs the find.
- Test TV: Samsung UE55NU7300 (2018, Tizen). During testing it did not answer DLNA either, so it was off or asleep. No Wi-Fi Direct peer showed up in 30 and 60 second finds, so the full path has not been seen with a real TV yet. Next try: turn the TV on and open Source, Screen Mirroring before running `telly --debug --list`.

## Things to know

- We do not announce ourselves as a Miracast source while searching. NetworkManager only hands our own WFD data (`wifi-p2p.wfd-ies`) to wpa_supplicant while a wifi-p2p connection is being activated. Setting it on wpa_supplicant directly (`WFDIEs`) needs root. gnome-network-displays works the same way and TVs still answer, but if a TV ignores us, this is the first thing to look at.
- Samsung TVs usually only say "session available" while the Screen Mirroring screen is open.

## Phase 2: sharing the screen

1. **Connect.** `AddAndActivateConnection2` on NetworkManager with a volatile connection, so nothing is saved:
   - `connection.type = wifi-p2p`, `wifi-p2p.peer = <TV MAC>`, `wifi-p2p.wfd-ies = 00 00 06 00 10 1c 44 00 c8` (source, available, port 7236, 200 Mbit/s; gnome-network-displays sends `00 90`, which also sets the "prefer TDLS" bit), `ipv4.method = auto`, `ipv6.method = ignore`
   - device = the wifi-p2p device, specific object = the peer path, options `{persist: "volatile"}`
   - It uses WPS push button. The TV shows an "allow" prompt. Watch the active connection state, then read the new `p2p-wlP6s6-N` interface and its address.
2. **RTSP server on TCP 7236** on the P2P interface. We are the source, so the TV connects to us. If the TV is group owner, it connects to our DHCP address; if we are, NetworkManager's shared mode hands out the TV's address.
3. **Capability exchange (M1 to M7):**
   - M1: we send `OPTIONS` with `Require: org.wfa.wfd1.0`. M2: the TV sends its own `OPTIONS`, we answer with `GET_PARAMETER, SET_PARAMETER`.
   - M3: we ask with `GET_PARAMETER` for `wfd_video_formats`, `wfd_audio_codecs`, `wfd_client_rtp_ports`, `wfd_content_protection`.
   - M4: we pick a format with `SET_PARAMETER` (start with 1920x1080p30 H.264 Constrained High, LPCM 48 kHz stereo) plus `wfd_presentation_URL` and the TV's RTP port.
   - M5: `SET_PARAMETER wfd_trigger_method: SETUP`. M6 and M7: the TV sends `SETUP` and `PLAY`.
   - Keep alive with an empty `GET_PARAMETER` (M16) well inside the timeout, and send `TEARDOWN` when sharing stops.
4. **Stream.** Reuse the DLNA pipeline up to the MPEG-TS mux, then `rtpmp2tpay ! udpsink host=<TV> port=<rtp port>`. H.264 with SPS and PPS on every keyframe, short GOP, low latency encoder settings. LPCM is the one audio format every sink must take; AAC is optional. HDCP is out of scope, so protected content will not show.
5. **Firewall.** Open TCP 7236 on the P2P interface, and add it to `src/firewalld/telly.xml`.
6. **UI.** Show Miracast TVs in the device list with their own icon, and explain on screen that the TV must be in Screen Mirroring mode.

gnome-network-displays (`nd-wfd-p2p-provider.c`, `nd-wfd-p2p-sink.c` and its `wfd/` folder) is a good reference for each step.
