// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QNetworkAccessManager>
#include <QObject>

#include <functional>

// Tells a DLNA screen to open and play a URL, using UPnP AVTransport.
class Renderer : public QObject
{
    Q_OBJECT
public:
    explicit Renderer(const QString &controlUrl, QObject *parent = nullptr);

    // Stop whatever plays, set our stream and press play. Ends with done().
    void play(const QString &url, const QString &title);
    void stop();

    static const char *mime();
    static const char *features();

Q_SIGNALS:
    void done(bool ok, const QString &error);

private:
    void call(const QString &action, const QString &args, std::function<void(bool, const QString &)> next);

    QString m_control;
    QNetworkAccessManager m_net;
};
