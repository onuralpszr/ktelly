// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracast.h"

#include "logging.h"

#include <KLocalizedString>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCall>
#include <QDateTime>
#include <QRegularExpression>
#include <QTcpSocket>

using namespace Qt::StringLiterals;

using NMConnection = QMap<QString, QVariantMap>;
Q_DECLARE_METATYPE(NMConnection)

namespace
{
const QString NM_SERVICE = u"org.freedesktop.NetworkManager"_s;
const QString NM_PATH = u"/org/freedesktop/NetworkManager"_s;
const QString NM_ACTIVE = u"org.freedesktop.NetworkManager.Connection.Active"_s;

// The Miracast RTSP port. The TV connects to it once it joined the group.
constexpr quint16 RTSP_PORT = 7236;

// What we tell the TV about ourselves while joining: a source (type 0) that has a session
// available (bits 4 and 5 = 01), RTSP on port 7236, up to 200 Mbit/s.
const QByteArray OUR_WFD_IES = QByteArray::fromHex(
    "000006"
    "0010"
    "1c44"
    "00c8");

// The TV shows a prompt to allow us, so give people time to find the remote.
constexpr int JOIN_TIMEOUT_MS = 90000;
// The source keeps the session alive; TVs drop it after about 60 seconds of silence.
constexpr int KEEP_ALIVE_MS = 20000;

enum ActiveState : uint {
    Activating = 1,
    Activated = 2,
    Deactivating = 3,
    Deactivated = 4,
};

struct CeaMode {
    int bit;
    int width;
    int height;
    int fps;
};
// The CEA modes we can send, best first. 640x480p60 is the one every TV must take.
constexpr CeaMode CEA_MODES[] = {{7, 1920, 1080, 30}, {5, 1280, 720, 30}, {6, 1280, 720, 60}, {0, 640, 480, 60}};
} // namespace

namespace Wfd
{
QHash<QString, QString> parameters(const QByteArray &body)
{
    QHash<QString, QString> result;
    for (const QByteArray &line : body.split('\n')) {
        const int colon = line.indexOf(':');
        if (colon > 0)
            result.insert(QString::fromUtf8(line.left(colon).trimmed()), QString::fromUtf8(line.mid(colon + 1).trimmed()));
    }
    return result;
}

quint16 rtpPort(const QString &clientPorts)
{
    const QStringList parts = clientPorts.split(u' ', Qt::SkipEmptyParts);
    const uint port = parts.value(1).toUInt();
    return port > 0 && port < 65536 ? quint16(port) : 1028;
}

// The fields of the first H.264 codec in wfd_video_formats: profile, level, CEA, VESA, HH, ...
static QStringList firstCodec(const QString &videoFormats)
{
    const QStringList fields = videoFormats.section(u',', 0, 0).split(u' ', Qt::SkipEmptyParts);
    return fields.mid(2);
}

MiracastFormat pickFormat(const QString &videoFormats, const QString &audioCodecs)
{
    MiracastFormat format;
    const QStringList codec = firstCodec(videoFormats);
    const uint cea = codec.value(2).toUInt(nullptr, 16);
    const CeaMode *mode = &CEA_MODES[std::size(CEA_MODES) - 1];
    for (const CeaMode &m : CEA_MODES) {
        if (cea & (1u << m.bit)) {
            mode = &m;
            break;
        }
    }
    format.width = mode->width;
    format.height = mode->height;
    format.fps = mode->fps;
    format.audio = audioCodecs.contains(u"AAC"_s, Qt::CaseInsensitive);
    return format;
}

QString videoFormatsFor(const MiracastFormat &format, const QString &videoFormats)
{
    const QStringList codec = firstCodec(videoFormats);
    // Constrained High when the TV takes it, else Constrained Baseline.
    const uint profiles = codec.value(0).toUInt(nullptr, 16);
    const uint profile = profiles & 0x02 ? 0x02 : 0x01;
    // The highest level the TV decodes.
    const uint levels = codec.value(1).toUInt(nullptr, 16);
    uint level = 0x01;
    for (uint bit = 0x10; bit; bit >>= 1) {
        if (levels & bit) {
            level = bit;
            break;
        }
    }
    uint cea = 1;
    for (const CeaMode &m : CEA_MODES) {
        if (m.width == format.width && m.height == format.height && m.fps == format.fps)
            cea = 1u << m.bit;
    }
    return u"00 00 %1 %2 %3 00000000 00000000 00 0000 0000 00 none none"_s.arg(profile, 2, 16, QLatin1Char('0'))
        .arg(level, 2, 16, QLatin1Char('0'))
        .arg(cea, 8, 16, QLatin1Char('0'));
}
} // namespace Wfd

MiracastSession::MiracastSession(const QString &p2pDevice, const QString &peerPath, QObject *parent)
    : QObject(parent)
    , m_device(p2pDevice)
    , m_peer(peerPath)
    , m_session(QByteArray::number(QDateTime::currentSecsSinceEpoch() & 0x7fffffff, 16).toUpper())
{
    qDBusRegisterMetaType<NMConnection>();
    connect(&m_server, &QTcpServer::newConnection, this, &MiracastSession::onTvConnected);
    m_keepAlive.setInterval(KEEP_ALIVE_MS);
    connect(&m_keepAlive, &QTimer::timeout, this, [this] {
        request("GET_PARAMETER", Step::Other);
    });
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(JOIN_TIMEOUT_MS);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        finish(i18n("The TV did not answer. Check that it shows no prompt waiting to be allowed."));
    });
}

MiracastSession::~MiracastSession()
{
    stop();
}

void MiracastSession::start()
{
    // Listen first: the TV may connect the moment the group is up.
    if (!m_server.listen(QHostAddress::AnyIPv4, RTSP_PORT)) {
        finish(i18n("Port %1 is in use, so the TV cannot reach Telly: %2", QString::number(RTSP_PORT), m_server.errorString()));
        return;
    }

    const QString hwAddress = QDBusConnection::systemBus()
                                  .call(QDBusMessage::createMethodCall(NM_SERVICE, m_peer, u"org.freedesktop.DBus.Properties"_s, u"Get"_s)
                                        << u"org.freedesktop.NetworkManager.WifiP2PPeer"_s << u"HwAddress"_s)
                                  .arguments()
                                  .value(0)
                                  .value<QDBusVariant>()
                                  .variant()
                                  .toString();

    NMConnection settings;
    settings[u"connection"_s] = QVariantMap{{u"type"_s, u"wifi-p2p"_s}, {u"id"_s, u"Telly Miracast"_s}, {u"autoconnect"_s, false}};
    settings[u"wifi-p2p"_s] = QVariantMap{{u"peer"_s, hwAddress}, {u"wfd-ies"_s, OUR_WFD_IES}};
    settings[u"ipv4"_s] = QVariantMap{{u"method"_s, u"auto"_s}};
    settings[u"ipv6"_s] = QVariantMap{{u"method"_s, u"ignore"_s}};

    QDBusMessage call = QDBusMessage::createMethodCall(NM_SERVICE, NM_PATH, NM_SERVICE, u"AddAndActivateConnection2"_s);
    // Volatile: NetworkManager forgets the connection when it ends, so nothing is saved.
    call << QVariant::fromValue(settings) << QVariant::fromValue(QDBusObjectPath(m_device)) << QVariant::fromValue(QDBusObjectPath(m_peer))
         << QVariantMap{{u"persist"_s, u"volatile"_s}};
    const QDBusMessage reply = QDBusConnection::systemBus().call(call, QDBus::Block, 10000);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        finish(i18n("Could not connect to the TV over Wi-Fi Direct: %1", reply.errorMessage()));
        return;
    }
    m_active = reply.arguments().value(1).value<QDBusObjectPath>().path();
    qCInfo(TELLY_MIRACAST) << "joining" << hwAddress << "over Wi-Fi Direct, active connection" << m_active;
    QDBusConnection::systemBus().connect(NM_SERVICE, m_active, NM_ACTIVE, u"StateChanged"_s, this, SLOT(onConnectionState(uint, uint)));
    m_timeout.start();
    Q_EMIT status(i18n("Allow Telly on the TV if it asks"));
}

void MiracastSession::onConnectionState(uint state, uint reason)
{
    qCDebug(TELLY_MIRACAST) << "Wi-Fi Direct connection state" << state << "reason" << reason;
    if (state == Activated) {
        Q_EMIT status(i18n("Connected, waiting for the TV"));
    } else if (state == Deactivated) {
        m_active.clear();
        if (m_playing)
            finish({});
        else
            finish(i18n("The TV did not finish connecting over Wi-Fi Direct. Try again, and allow Telly on the TV if it asks."));
    }
}

void MiracastSession::onTvConnected()
{
    QTcpSocket *socket = m_server.nextPendingConnection();
    if (!socket)
        return;
    if (m_tv) {
        socket->deleteLater(); // one TV per session
        return;
    }
    m_tv = socket;
    m_tv->setParent(this);
    m_tv->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    qCInfo(TELLY_MIRACAST) << "TV connected from" << m_tv->peerAddress().toString();
    connect(m_tv, &QTcpSocket::readyRead, this, &MiracastSession::onReadyRead);
    connect(m_tv, &QTcpSocket::disconnected, this, [this] {
        qCInfo(TELLY_MIRACAST) << "TV closed the connection";
        if (m_playing)
            finish({});
        else
            finish(i18n("The TV closed the connection before it started playing"));
    });
    Q_EMIT status(i18n("Starting the picture"));
    // M1: what the TV can do.
    request("OPTIONS", Step::Options);
}

void MiracastSession::onReadyRead()
{
    m_buffer += m_tv->readAll();
    while (true) {
        const int end = m_buffer.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        const QList<QByteArray> lines = m_buffer.left(end).split('\n');
        QHash<QByteArray, QByteArray> headers;
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const int colon = lines[i].indexOf(':');
            if (colon > 0)
                headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
        }
        const int length = headers.value("content-length").toInt();
        if (m_buffer.size() < end + 4 + length)
            return;
        const QByteArray body = m_buffer.mid(end + 4, length);
        m_buffer.remove(0, end + 4 + length);
        const QByteArray first = lines.value(0).trimmed();
        qCDebug(TELLY_MIRACAST).noquote() << "<<" << first << body.trimmed();
        handle(first, headers, body);
        if (m_done)
            return;
    }
}

void MiracastSession::handle(const QByteArray &firstLine, const QHash<QByteArray, QByteArray> &headers, const QByteArray &body)
{
    const QByteArray cseq = headers.value("cseq");
    if (firstLine.startsWith("RTSP/")) {
        // A reply we did not wait for, like one to a keep alive, needs nothing.
        const Step step = m_pending.value(cseq.toInt(), Step::Other);
        m_pending.remove(cseq.toInt());
        onReply(step, firstLine.split(' ').value(1), body);
        return;
    }
    const QByteArray method = firstLine.split(' ').value(0);
    if (method == "OPTIONS") {
        // M2
        reply(cseq, "Public: org.wfa.wfd1.0, SETUP, TEARDOWN, PLAY, PAUSE, GET_PARAMETER, SET_PARAMETER\r\n");
    } else if (method == "SETUP") {
        // M6: the TV may name its RTP port here as well.
        const QByteArray transport = headers.value("transport");
        const QRegularExpression clientPort(u"client_port=(\\d+)"_s);
        const auto match = clientPort.match(QString::fromLatin1(transport));
        if (match.hasMatch())
            m_clientPorts = u"RTP/AVP/UDP;unicast %1 0 mode=play"_s.arg(match.captured(1));
        reply(cseq,
              "Session: " + m_session + ";timeout=60\r\nTransport: RTP/AVP/UDP;unicast;client_port=" + QByteArray::number(Wfd::rtpPort(m_clientPorts))
                  + ";server_port=19000\r\n");
    } else if (method == "PLAY") {
        // M7
        reply(cseq, "Session: " + m_session + "\r\nRange: npt=now-\r\n");
        if (!m_playing) {
            m_playing = true;
            m_timeout.stop();
            m_keepAlive.start();
            const quint16 port = Wfd::rtpPort(m_clientPorts);
            qCInfo(TELLY_MIRACAST) << "TV plays, sending" << m_format.width << "x" << m_format.height << "at" << m_format.fps << "fps to"
                                   << m_tv->peerAddress().toString() << "port" << port << (m_format.audio ? "with sound" : "without sound");
            Q_EMIT play(m_tv->peerAddress().toString(), port, m_format);
        }
    } else if (method == "TEARDOWN") {
        reply(cseq, "Session: " + m_session + "\r\n");
        finish({});
    } else {
        // GET_PARAMETER keep alives, PAUSE, and SET_PARAMETER like wfd_idr_request.
        reply(cseq);
    }
}

void MiracastSession::onReply(Step step, const QByteArray &status, const QByteArray &body)
{
    if (status != "200" && step != Step::Other) {
        finish(i18n("The TV refused the picture (RTSP %1)", QString::fromLatin1(status)));
        return;
    }
    switch (step) {
    case Step::Options:
        // M3: ask for its formats and RTP port.
        request("GET_PARAMETER", Step::Parameters, "wfd_video_formats\r\nwfd_audio_codecs\r\nwfd_client_rtp_ports\r\n");
        break;
    case Step::Parameters: {
        const QHash<QString, QString> params = Wfd::parameters(body);
        m_videoFormats = params.value(u"wfd_video_formats"_s);
        m_clientPorts = params.value(u"wfd_client_rtp_ports"_s, u"RTP/AVP/UDP;unicast 1028 0 mode=play"_s);
        m_format = Wfd::pickFormat(m_videoFormats, params.value(u"wfd_audio_codecs"_s));
        // M4: what we will send.
        QByteArray set = "wfd_video_formats: " + Wfd::videoFormatsFor(m_format, m_videoFormats).toLatin1() + "\r\n";
        if (m_format.audio)
            set += "wfd_audio_codecs: AAC 00000001 00\r\n";
        set += "wfd_presentation_URL: rtsp://" + m_tv->localAddress().toString().toLatin1() + "/wfd1.0/streamid=0 none\r\n";
        set += "wfd_client_rtp_ports: " + m_clientPorts.toLatin1() + "\r\n";
        request("SET_PARAMETER", Step::Format, set);
        break;
    }
    case Step::Format:
        // M5: ask the TV to set up the stream.
        request("SET_PARAMETER", Step::Trigger, "wfd_trigger_method: SETUP\r\n");
        break;
    case Step::Trigger:
    case Step::Other:
        break;
    }
}

void MiracastSession::request(const QByteArray &method, Step step, const QByteArray &body)
{
    if (!m_tv)
        return;
    ++m_cseq;
    m_pending.insert(m_cseq, step);
    QByteArray msg = method + (method == "OPTIONS" ? " * " : " rtsp://localhost/wfd1.0 ") + "RTSP/1.0\r\nCSeq: " + QByteArray::number(m_cseq) + "\r\n";
    if (method == "OPTIONS")
        msg += "Require: org.wfa.wfd1.0\r\n";
    if (m_playing)
        msg += "Session: " + m_session + "\r\n";
    if (!body.isEmpty())
        msg += "Content-Type: text/parameters\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n";
    msg += "\r\n" + body;
    qCDebug(TELLY_MIRACAST).noquote() << ">>" << method << body.trimmed();
    m_tv->write(msg);
}

void MiracastSession::reply(const QByteArray &cseq, const QByteArray &extraHeaders)
{
    if (!m_tv)
        return;
    const QByteArray date = QDateTime::currentDateTimeUtc().toString(u"ddd, dd MMM yyyy hh:mm:ss 'GMT'"_s).toLatin1();
    m_tv->write("RTSP/1.0 200 OK\r\nCSeq: " + cseq + "\r\nDate: " + date + "\r\n" + extraHeaders + "\r\n");
}

void MiracastSession::stop()
{
    if (m_done)
        return;
    m_done = true;
    m_keepAlive.stop();
    m_timeout.stop();
    if (m_tv && m_tv->state() == QAbstractSocket::ConnectedState) {
        request("SET_PARAMETER", Step::Other, "wfd_trigger_method: TEARDOWN\r\n");
        m_tv->flush();
        m_tv->disconnect(this);
        m_tv->disconnectFromHost();
    }
    m_server.close();
    leaveGroup();
}

void MiracastSession::leaveGroup()
{
    if (m_active.isEmpty())
        return;
    QDBusConnection::systemBus().disconnect(NM_SERVICE, m_active, NM_ACTIVE, u"StateChanged"_s, this, SLOT(onConnectionState(uint, uint)));
    QDBusMessage call = QDBusMessage::createMethodCall(NM_SERVICE, NM_PATH, NM_SERVICE, u"DeactivateConnection"_s);
    call << QVariant::fromValue(QDBusObjectPath(m_active));
    // Wait for the answer, so the link is gone even when Telly is quitting.
    const QDBusMessage reply = QDBusConnection::systemBus().call(call, QDBus::Block, 3000);
    if (reply.type() == QDBusMessage::ErrorMessage)
        qCDebug(TELLY_MIRACAST) << "leaving the Wi-Fi Direct group:" << reply.errorMessage();
    else
        qCInfo(TELLY_MIRACAST) << "left the Wi-Fi Direct group";
    m_active.clear();
}

void MiracastSession::finish(const QString &error)
{
    if (m_done)
        return;
    stop();
    if (error.isEmpty())
        Q_EMIT ended();
    else
        Q_EMIT failed(error);
}
