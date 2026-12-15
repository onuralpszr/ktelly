// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QLoggingCategory>

// Turn them on with ktelly --debug, or with QT_LOGGING_RULES="io.github.ktelly.*.debug=true".
Q_DECLARE_LOGGING_CATEGORY(KTELLY_APP)
Q_DECLARE_LOGGING_CATEGORY(KTELLY_DISCOVERY)
Q_DECLARE_LOGGING_CATEGORY(KTELLY_RENDERER)
Q_DECLARE_LOGGING_CATEGORY(KTELLY_STREAM)
Q_DECLARE_LOGGING_CATEGORY(KTELLY_PORTAL)

namespace DebugLog
{

// Turns on every Ktelly debug message and copies all output to a log file, which is
// cleared first. Returns the file path, or an empty string when it could not be opened.
QString start();

// Stops writing the log file and turns the debug messages off again.
void stop();

// Whether the log file is being written.
bool isOn();

// Opens the folder of the log in the file manager, with the file selected where it can.
void showInFileManager();

// Puts the device being shared to, like [Salon TV 192.168.2.232], in front of every line
// until it is cleared, so lines from different TVs can be told apart. Empty clears it.
void setDevice(const QString &device);

// Sends GStreamer warnings, and more detail about screen capture, to the debug log.
void forwardGStreamer();

// Where the debug log goes: ~/.local/state/ktelly/ktelly.log
QString path();

} // namespace DebugLog
