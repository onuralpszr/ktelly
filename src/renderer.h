// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "player.h"

#include <QNetworkAccessManager>
#include <QTimer>

#include <functional>

// Tells a DLNA screen to open and play a URL, using UPnP AVTransport.
class Renderer : public Player
{
    Q_OBJECT
public:
    explicit Renderer(const QString &controlUrl, QObject *parent = nullptr);

    // Stop whatever plays, set our stream and press play. Ends with done().
    void play(const Media &media) override;
    void stop() override;
    void setPaused(bool paused) override;
    void seek(qint64 positionMs) override;

    // The DLNA features of the live screen stream and of a file.
    static const char *features();
    static const char *fileFeatures();

    // The metadata that goes with SetAVTransportURI, for the media at protocolMime.
    static QString metadata(const Media &media, const QString &mime);
    // H:MM:SS for a time in milliseconds, and back.
    static QString clock(qint64 ms);
    static qint64 parseClock(const QString &text);
    // The MIME type out of candidates that the screen lists in sinkProtocols, the answer
    // to GetProtocolInfo. The first candidate when the list names none of them.
    static QString pickMime(const QStringList &candidates, const QString &sinkProtocols);

Q_SIGNALS:
    // The MIME type the TV gets told the file is, out of the ones in the media.
    void mimeChosen(const QString &mime);

private:
    using Reply = std::function<void(bool, const QString &, const QByteArray &)>;
    void call(const QString &action, const QString &args, Reply next, bool quiet = false);
    void callService(const QString &url, const QString &service, const QString &action, const QString &args, Reply next, bool quiet);
    void start(const QString &mime);
    void poll();

    QString m_control;
    QNetworkAccessManager m_net;
    Media m_media;
    QTimer m_poll;
    bool m_seenPlaying = false;
    bool m_stopped = false;
    int m_pollFailures = 0;
    int m_stoppedPolls = 0;
    qint64 m_duration = 0;
};
