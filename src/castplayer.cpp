// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "castplayer.h"
#include "logging.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <KLocalizedString>

namespace
{

const QString Sender = QStringLiteral("sender-ktelly");
const QString Receiver = QStringLiteral("receiver-0");

// Opening the player and filling its buffer takes a while on older Chromecasts.
constexpr int START_TIMEOUT_MS = 40000;
constexpr int HEARTBEAT_MS = 5000;
// Some TVs leave the first connection hanging, so give up on one quickly and try again.
constexpr int CONNECT_TIMEOUT_MS = 8000;
constexpr int CONNECT_ATTEMPTS = 3;
// How often to ask where the player is in a file.
constexpr int STATUS_MS = 2000;

} // namespace

CastPlayer::CastPlayer(const QString &address, quint16 port, QObject *parent)
    : Player(parent)
    , m_address(address)
    , m_port(port)
{
    // Cast devices use certificates of their own that no one else signs.
    m_socket.setPeerVerifyMode(QSslSocket::VerifyNone);
    connect(&m_socket, &QSslSocket::encrypted, this, [this] {
        m_connectTimer.stop();
        m_connected = true;
        qCDebug(KTELLY_RENDERER) << "connected to the Cast device at" << m_address;
        send(Receiver, Cast::ConnectionNamespace, {{QStringLiteral("type"), QStringLiteral("CONNECT")}});
        send(Receiver, Cast::ReceiverNamespace, {{QStringLiteral("type"), QStringLiteral("LAUNCH")}, {QStringLiteral("appId"), Cast::MediaReceiverApp}});
        m_heartbeat.start();
    });
    connect(&m_socket, &QSslSocket::readyRead, this, &CastPlayer::onReadyRead);
    connect(&m_socket, &QSslSocket::errorOccurred, this, [this] {
        qCDebug(KTELLY_RENDERER) << "Cast connection:" << m_socket.errorString();
        if (!m_connected && !m_stopping && m_attempt < CONNECT_ATTEMPTS) {
            m_connectTimer.stop();
            QTimer::singleShot(1000, this, &CastPlayer::connectToDevice);
            return;
        }
        if (!m_reported)
            finish(false, m_socket.errorString());
        else if (!m_stopping)
            Q_EMIT ended();
        m_heartbeat.stop();
    });

    m_connectTimer.setSingleShot(true);
    m_connectTimer.setInterval(CONNECT_TIMEOUT_MS);
    connect(&m_connectTimer, &QTimer::timeout, this, [this] {
        qCDebug(KTELLY_RENDERER) << "connecting to the Cast device took too long, attempt" << m_attempt;
        m_socket.abort();
        if (m_attempt < CONNECT_ATTEMPTS)
            connectToDevice();
        else
            finish(false, i18n("Could not connect to the device"));
    });

    m_heartbeat.setInterval(HEARTBEAT_MS);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] {
        send(Receiver, Cast::HeartbeatNamespace, {{QStringLiteral("type"), QStringLiteral("PING")}});
    });

    m_statusPoll.setInterval(STATUS_MS);
    connect(&m_statusPoll, &QTimer::timeout, this, [this] {
        if (m_mediaSession >= 0)
            send(m_transport,
                 Cast::MediaNamespace,
                 {{QStringLiteral("type"), QStringLiteral("GET_STATUS")}, {QStringLiteral("mediaSessionId"), m_mediaSession}});
    });

    m_timeout.setSingleShot(true);
    m_timeout.setInterval(START_TIMEOUT_MS);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        finish(false, i18n("The device did not start playing in time"));
    });
}

void CastPlayer::play(const Media &media)
{
    m_media = media;
    m_duration = media.durationMs;
    // A file is there from the start; the screen stream waits for its first segments.
    if (!media.live)
        m_mediaReady = true;
    m_timeout.start();
    connectToDevice();
}

void CastPlayer::connectToDevice()
{
    if (m_stopping || m_reported)
        return;
    ++m_attempt;
    m_socket.abort();
    m_connectTimer.start();
    m_socket.connectToHostEncrypted(m_address, m_port);
}

void CastPlayer::setMediaReady()
{
    m_mediaReady = true;
    load();
}

void CastPlayer::stop()
{
    m_stopping = true;
    m_timeout.stop();
    m_connectTimer.stop();
    m_heartbeat.stop();
    m_statusPoll.stop();
    if (m_socket.state() != QAbstractSocket::ConnectedState) {
        m_socket.abort();
        return;
    }
    // Closing the player app returns the device to what it showed before.
    if (!m_session.isEmpty())
        send(Receiver, Cast::ReceiverNamespace, {{QStringLiteral("type"), QStringLiteral("STOP")}, {QStringLiteral("sessionId"), m_session}});
    QTimer::singleShot(1000, &m_socket, &QSslSocket::disconnectFromHost);
}

void CastPlayer::send(const QString &destination, const QString &nameSpace, QJsonObject payload)
{
    if (m_socket.state() != QAbstractSocket::ConnectedState)
        return;
    if (nameSpace == Cast::ReceiverNamespace || nameSpace == Cast::MediaNamespace)
        payload.insert(QStringLiteral("requestId"), ++m_requestId);
    const QString json = QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact));
    if (nameSpace != Cast::HeartbeatNamespace)
        qCDebug(KTELLY_RENDERER).noquote() << "Cast send to" << destination << nameSpace << json;
    m_socket.write(Cast::encode({Sender, destination, nameSpace, json}));
}

void CastPlayer::onReadyRead()
{
    m_buffer += m_socket.readAll();
    bool error = false;
    while (auto message = Cast::takeMessage(m_buffer, &error))
        handle(*message);
    if (error) {
        qCWarning(KTELLY_RENDERER) << "the Cast device sent something Ktelly cannot read";
        m_socket.abort();
    }
}

void CastPlayer::handle(const Cast::Message &message)
{
    const QJsonObject payload = QJsonDocument::fromJson(message.payload.toUtf8()).object();
    const QString type = payload.value(QStringLiteral("type")).toString();

    if (message.nameSpace == Cast::HeartbeatNamespace) {
        if (type == QLatin1String("PING"))
            send(message.source, Cast::HeartbeatNamespace, {{QStringLiteral("type"), QStringLiteral("PONG")}});
        return;
    }
    qCDebug(KTELLY_RENDERER).noquote() << "Cast answer from" << message.source << message.nameSpace << message.payload;

    if (message.nameSpace == Cast::ReceiverNamespace) {
        if (type == QLatin1String("RECEIVER_STATUS"))
            onReceiverStatus(payload.value(QStringLiteral("status")).toObject());
        else if (type == QLatin1String("LAUNCH_ERROR"))
            finish(false, i18n("The device could not open its media player (%1)", payload.value(QStringLiteral("reason")).toString()));
    } else if (message.nameSpace == Cast::MediaNamespace) {
        onMediaStatus(payload);
    } else if (message.nameSpace == Cast::ConnectionNamespace && type == QLatin1String("CLOSE")) {
        if (!m_reported)
            finish(false, i18n("The device closed the connection"));
        else if (!m_stopping)
            Q_EMIT ended();
    }
}

void CastPlayer::onReceiverStatus(const QJsonObject &status)
{
    QString transport;
    for (const QJsonValue &value : status.value(QStringLiteral("applications")).toArray()) {
        const QJsonObject app = value.toObject();
        if (app.value(QStringLiteral("appId")).toString() == Cast::MediaReceiverApp) {
            transport = app.value(QStringLiteral("transportId")).toString();
            m_session = app.value(QStringLiteral("sessionId")).toString();
        }
    }
    if (transport.isEmpty()) {
        // Our player app went away, someone opened something else on the device.
        if (m_reported && !m_stopping && !m_transport.isEmpty())
            Q_EMIT ended();
        return;
    }
    if (transport != m_transport) {
        m_transport = transport;
        send(m_transport, Cast::ConnectionNamespace, {{QStringLiteral("type"), QStringLiteral("CONNECT")}});
        load();
    }
}

void CastPlayer::load()
{
    if (m_loadSent || !m_mediaReady || m_transport.isEmpty())
        return;
    m_loadSent = true;
    // Generic metadata for videos, music metadata for songs.
    const QJsonObject metadata{{QStringLiteral("metadataType"), m_media.video ? 0 : 3}, {QStringLiteral("title"), m_media.title}};
    QJsonObject media{{QStringLiteral("contentId"), m_media.url}, {QStringLiteral("metadata"), metadata}};
    QJsonObject load{{QStringLiteral("type"), QStringLiteral("LOAD")}, {QStringLiteral("autoplay"), true}};
    if (m_media.live) {
        media.insert(QStringLiteral("contentType"), QStringLiteral("application/x-mpegURL"));
        media.insert(QStringLiteral("streamType"), QStringLiteral("LIVE"));
        media.insert(QStringLiteral("hlsSegmentFormat"), QStringLiteral("ts"));
        media.insert(QStringLiteral("hlsVideoSegmentFormat"), QStringLiteral("mpeg2_ts"));
    } else {
        media.insert(QStringLiteral("contentType"), m_media.mimeTypes.value(0));
        media.insert(QStringLiteral("streamType"), QStringLiteral("BUFFERED"));
        if (m_media.durationMs > 0)
            media.insert(QStringLiteral("duration"), double(m_media.durationMs) / 1000);
        if (!m_media.vttUrl.isEmpty()) {
            QJsonObject track{{QStringLiteral("trackId"), 1},
                              {QStringLiteral("type"), QStringLiteral("TEXT")},
                              {QStringLiteral("subtype"), QStringLiteral("SUBTITLES")},
                              {QStringLiteral("trackContentId"), m_media.vttUrl},
                              {QStringLiteral("trackContentType"), QStringLiteral("text/vtt")},
                              {QStringLiteral("name"), i18n("Subtitles")}};
            if (!m_media.subtitleLanguage.isEmpty())
                track.insert(QStringLiteral("language"), m_media.subtitleLanguage);
            media.insert(QStringLiteral("tracks"), QJsonArray{track});
            load.insert(QStringLiteral("activeTrackIds"), QJsonArray{1});
        }
    }
    load.insert(QStringLiteral("media"), media);
    send(m_transport, Cast::MediaNamespace, load);
}

void CastPlayer::setPaused(bool paused)
{
    if (m_media.live || m_mediaSession < 0)
        return;
    send(m_transport,
         Cast::MediaNamespace,
         {{QStringLiteral("type"), paused ? QStringLiteral("PAUSE") : QStringLiteral("PLAY")}, {QStringLiteral("mediaSessionId"), m_mediaSession}});
}

void CastPlayer::seek(qint64 positionMs)
{
    if (m_media.live || m_mediaSession < 0)
        return;
    send(m_transport,
         Cast::MediaNamespace,
         {{QStringLiteral("type"), QStringLiteral("SEEK")},
          {QStringLiteral("mediaSessionId"), m_mediaSession},
          {QStringLiteral("currentTime"), double(positionMs) / 1000}});
}

void CastPlayer::onMediaStatus(const QJsonObject &payload)
{
    const QString type = payload.value(QStringLiteral("type")).toString();
    if (type == QLatin1String("LOAD_FAILED") || type == QLatin1String("LOAD_CANCELLED") || type == QLatin1String("INVALID_REQUEST")) {
        finish(false, i18n("The device could not play the video (%1)", type));
        return;
    }
    if (type != QLatin1String("MEDIA_STATUS"))
        return;
    const QJsonArray statuses = payload.value(QStringLiteral("status")).toArray();
    if (statuses.isEmpty())
        return;
    const QJsonObject status = statuses.first().toObject();
    const QString state = status.value(QStringLiteral("playerState")).toString();
    if (status.contains(QStringLiteral("mediaSessionId")))
        m_mediaSession = status.value(QStringLiteral("mediaSessionId")).toInt();
    const double duration = status.value(QStringLiteral("media")).toObject().value(QStringLiteral("duration")).toDouble();
    if (duration > 0)
        m_duration = qint64(duration * 1000);
    if (!m_media.live && state != QLatin1String("IDLE") && status.contains(QStringLiteral("currentTime"))) {
        Q_EMIT progress(qint64(status.value(QStringLiteral("currentTime")).toDouble() * 1000), m_duration, state == QLatin1String("PAUSED"));
        if (!m_statusPoll.isActive() && !m_stopping)
            m_statusPoll.start();
    }
    if (state == QLatin1String("PLAYING") || state == QLatin1String("BUFFERING") || state == QLatin1String("PAUSED")) {
        finish(true, {});
    } else if (state == QLatin1String("IDLE")) {
        const QString reason = status.value(QStringLiteral("idleReason")).toString();
        if (!m_reported && reason == QLatin1String("ERROR"))
            finish(false, i18n("The device could not play the video"));
        else if (m_reported && !m_stopping && !reason.isEmpty()) {
            m_statusPoll.stop();
            Q_EMIT ended();
        }
    }
}

void CastPlayer::finish(bool ok, const QString &error)
{
    if (m_reported)
        return;
    m_reported = true;
    m_timeout.stop();
    Q_EMIT done(ok, error);
}
