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

    m_timeout.setSingleShot(true);
    m_timeout.setInterval(START_TIMEOUT_MS);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        finish(false, i18n("The device did not start playing in time"));
    });
}

void CastPlayer::play(const QString &url, const QString &title)
{
    m_url = url;
    m_title = title;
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
    const QJsonObject metadata{{QStringLiteral("metadataType"), 0}, {QStringLiteral("title"), m_title}};
    const QJsonObject media{{QStringLiteral("contentId"), m_url},
                            {QStringLiteral("contentType"), QStringLiteral("application/x-mpegURL")},
                            {QStringLiteral("streamType"), QStringLiteral("LIVE")},
                            {QStringLiteral("hlsSegmentFormat"), QStringLiteral("ts")},
                            {QStringLiteral("hlsVideoSegmentFormat"), QStringLiteral("mpeg2_ts")},
                            {QStringLiteral("metadata"), metadata}};
    send(m_transport,
         Cast::MediaNamespace,
         {{QStringLiteral("type"), QStringLiteral("LOAD")}, {QStringLiteral("autoplay"), true}, {QStringLiteral("media"), media}});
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
    if (state == QLatin1String("PLAYING") || state == QLatin1String("BUFFERING")) {
        finish(true, {});
    } else if (state == QLatin1String("IDLE")) {
        const QString reason = status.value(QStringLiteral("idleReason")).toString();
        if (!m_reported && reason == QLatin1String("ERROR"))
            finish(false, i18n("The device could not play the video"));
        else if (m_reported && !m_stopping && !reason.isEmpty())
            Q_EMIT ended();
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
