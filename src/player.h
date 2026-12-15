// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>

// Something that tells a screen to play our stream: a DLNA renderer or a Cast device.
class Player : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    // Start playing url. Ends with done().
    virtual void play(const QString &url, const QString &title) = 0;
    // Ask the screen to stop. The object should live a few seconds more so the request goes out.
    virtual void stop() = 0;

Q_SIGNALS:
    void done(bool ok, const QString &error);
    // The screen stopped on its own, for example someone closed it from a phone or remote.
    void ended();
};
