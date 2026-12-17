// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QLoggingCategory>

// Turn them on with telly --debug, or with QT_LOGGING_RULES="io.github.onuralpszr.telly.*.debug=true".
Q_DECLARE_LOGGING_CATEGORY(TELLY_APP)
Q_DECLARE_LOGGING_CATEGORY(TELLY_DISCOVERY)
Q_DECLARE_LOGGING_CATEGORY(TELLY_RENDERER)
Q_DECLARE_LOGGING_CATEGORY(TELLY_STREAM)
Q_DECLARE_LOGGING_CATEGORY(TELLY_PORTAL)
Q_DECLARE_LOGGING_CATEGORY(TELLY_MIRACAST)

namespace DebugLog
{

// Turns on every Telly debug message and copies all output to a log file, which is
// cleared first. Returns the file path, or an empty string when it could not be opened.
QString start();

// Stops writing the log file and turns the debug messages off again.
void stop();

// Whether the log file is being written.
bool isOn();

// Opens the folder of the log in the file manager, with the file selected where it can.
void showInFileManager();

// Puts the device being shared to, like [Salon TV 192.168.2.232], in front of every line
// until it is cleared, so lines from different TVs can be told apart. The lines also go to a
// file of the device's own, like telly-2026-12-16_22-38-59-Salon TV.log next to the main log.
// Empty clears it.
void setDevice(const QString &name, const QString &address = {});

// Sends GStreamer warnings, and more detail about screen capture, to the debug log.
void forwardGStreamer();

// Where the debug log of this run goes, like ~/.local/state/telly/telly-2026-12-16_22-38-59.log
QString path();

} // namespace DebugLog
