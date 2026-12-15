// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QtGlobal>

// Fixed ports, so a firewall can let them through. src/firewalld/ktelly.xml lists the same.
namespace Ports
{
// TVs connect here to play the video.
constexpr quint16 Stream = 47800;
// Devices answer a search here.
constexpr quint16 Search = 47801;
}
