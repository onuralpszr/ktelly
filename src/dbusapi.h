// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>

#include <functional>

class Backend;

// The D-Bus interface the Plasma widget uses: io.github.onuralpszr.telly at /Telly.
// Arguments are strings and booleans only, so QML can call it without type helpers.
class DBusApi : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.onuralpszr.telly.Telly")
public:
    DBusApi(Backend *backend, std::function<void()> showWindow, QObject *parent = nullptr);

public Q_SLOTS:
    // Everything the widget shows, as JSON: state, message, warning, searching,
    // rememberChoice, deviceName and devices (name, address, location, model, icon, online).
    Q_SCRIPTABLE QString State();
    Q_SCRIPTABLE void Search();
    Q_SCRIPTABLE void Share(const QString &location);
    Q_SCRIPTABLE void Stop();
    Q_SCRIPTABLE void Show();
    Q_SCRIPTABLE void AddAddress(const QString &address);
    Q_SCRIPTABLE void Forget(const QString &location);
    Q_SCRIPTABLE void SetRememberChoice(bool on);
    // Play a video or music file on the device at location. subtitles is a file path,
    // empty to use the ones next to the file, or "none".
    Q_SCRIPTABLE void PlayFile(const QString &location, const QString &file, const QString &subtitles);
    // Show the window and ask where to play the file, a path or file:// URL.
    Q_SCRIPTABLE void OpenFile(const QString &file);
    // Stop sharing and quit. Used by telly --debug to take over from a running Telly.
    Q_SCRIPTABLE void Quit();

Q_SIGNALS:
    // Something in State() changed.
    Q_SCRIPTABLE void Changed();
    // The Plasma widget asked for the state, so it is loaded and showing in the tray.
    void widgetSeen();

private:
    int indexOf(const QString &location) const;

    Backend *m_backend;
    std::function<void()> m_showWindow;
};
