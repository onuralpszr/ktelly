// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "castprotocol.h"
#include "player.h"

#include <QJsonObject>
#include <QSslSocket>
#include <QTimer>

// Plays our stream on a Google Cast device (Chromecast, Google TV and TVs with Cast built in)
// with the media player app that every Cast device has.
class CastPlayer : public Player
{
    Q_OBJECT
public:
    CastPlayer(const QString &address, quint16 port, QObject *parent = nullptr);

    // Connects and opens the media player right away. The video is sent to it once
    // setMediaReady() was called too.
    void play(const Media &media) override;
    void stop() override;
    void setPaused(bool paused) override;
    void seek(qint64 positionMs) override;

    // The stream has enough video for the player to start.
    void setMediaReady();

private:
    void connectToDevice();
    void send(const QString &destination, const QString &nameSpace, QJsonObject payload);
    void onReadyRead();
    void handle(const Cast::Message &message);
    void onReceiverStatus(const QJsonObject &status);
    void onMediaStatus(const QJsonObject &payload);
    void load();
    void finish(bool ok, const QString &error);

    QSslSocket m_socket;
    QByteArray m_buffer;
    QTimer m_heartbeat;
    QTimer m_timeout;
    QTimer m_connectTimer;
    int m_attempt = 0;
    bool m_connected = false;
    QString m_address;
    quint16 m_port;
    Media m_media;
    QTimer m_statusPoll;
    int m_mediaSession = -1;
    qint64 m_duration = 0;
    QString m_transport; // the running media player app, once it started
    QString m_session;
    int m_requestId = 0;
    bool m_mediaReady = false;
    bool m_loadSent = false;
    bool m_reported = false;
    bool m_stopping = false;
};
