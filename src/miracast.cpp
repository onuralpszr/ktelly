// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracast.h"

#include "logging.h"

#include <KLocalizedString>

#include <QDBusArgument>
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
const QString NM_DEVICE = u"org.freedesktop.NetworkManager.Device"_s;
const QString DBUS_PROPERTIES = u"org.freedesktop.DBus.Properties"_s;

QVariant nmProperty(const QString &path, const QString &interface, const QString &name)
{
    const QDBusMessage reply = QDBusConnection::systemBus().call(
        QDBusMessage::createMethodCall(u"org.freedesktop.NetworkManager"_s, path, DBUS_PROPERTIES, u"Get"_s) << interface << name,
        QDBus::Block,
        2000);
    return reply.arguments().value(0).value<QDBusVariant>().variant();
}

QString objectPath(const QVariant &value)
{
    return value.value<QDBusObjectPath>().path();
}

// NetworkManager's device states, for the log.
QString deviceStateName(uint state)
{
    switch (state) {
    case 10:
        return u"unmanaged"_s;
    case 20:
        return u"unavailable"_s;
    case 30:
        return u"disconnected"_s;
    case 40:
        return u"prepare"_s;
    case 50:
        return u"config"_s;
    case 60:
        return u"need-auth"_s;
    case 70:
        return u"ip-config"_s;
    case 80:
        return u"ip-check"_s;
    case 90:
        return u"secondaries"_s;
    case 100:
        return u"activated"_s;
    case 110:
        return u"deactivating"_s;
    case 120:
        return u"failed"_s;
    default:
        return QString::number(state);
    }
}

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
    m_clock.start();
    reached(u"start"_s);
    // Listen first: the TV may connect the moment the group is up.
    if (!m_server.listen(QHostAddress::AnyIPv4, RTSP_PORT)) {
        finish(i18n("Port %1 is in use, so the TV cannot reach Telly: %2", QString::number(RTSP_PORT), m_server.errorString()));
        return;
    }
    // For tests: a pretend TV on this computer connects by itself, so there is no Wi-Fi Direct link to make.
    if (qEnvironmentVariableIntValue("TELLY_MIRACAST_LOCAL") == 1) {
        qCInfo(TELLY_MIRACAST) << "TELLY_MIRACAST_LOCAL is set, waiting for a TV on this computer";
        m_timeout.start();
        Q_EMIT status(i18n("Waiting for the TV"));
        return;
    }

    logSetup();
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
    QDBusConnection::systemBus().connect(NM_SERVICE, m_device, NM_DEVICE, u"StateChanged"_s, this, SLOT(onDeviceState(uint, uint, uint)));
    reached(u"joining"_s);
    m_timeout.start();
    Q_EMIT status(i18n("Allow Telly on the TV if it asks"));
}

void MiracastSession::onConnectionState(uint state, uint reason)
{
    qCInfo(TELLY_MIRACAST) << "Wi-Fi Direct connection state" << state << "reason" << reason;
    if (state == Activated) {
        reached(u"link up"_s);
        logGroup();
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
    qCInfo(TELLY_MIRACAST) << "TV connected from" << m_tv->peerAddress().toString() << "to" << m_tv->localAddress().toString();
    reached(u"TV connected"_s);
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
        qCInfo(TELLY_MIRACAST).noquote() << "<<" << first << body.trimmed();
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
        reached(u"setup"_s);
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
            reached(u"playing"_s);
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
        reached(u"formats read"_s);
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
    qCInfo(TELLY_MIRACAST).noquote() << ">>" << method << body.trimmed();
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
    QDBusConnection::systemBus().disconnect(NM_SERVICE, m_device, NM_DEVICE, u"StateChanged"_s, this, SLOT(onDeviceState(uint, uint, uint)));
    QDBusMessage call = QDBusMessage::createMethodCall(NM_SERVICE, NM_PATH, NM_SERVICE, u"DeactivateConnection"_s);
    call << QVariant::fromValue(QDBusObjectPath(m_active));
    // Wait for the answer, so the link is gone even when Telly is quitting.
    const QDBusMessage reply = QDBusConnection::systemBus().call(call, QDBus::Block, 3000);
    if (reply.type() == QDBusMessage::ErrorMessage)
        qCInfo(TELLY_MIRACAST) << "leaving the Wi-Fi Direct group:" << reply.errorMessage();
    else
        qCInfo(TELLY_MIRACAST) << "left the Wi-Fi Direct group";
    m_active.clear();
}

void MiracastSession::finish(const QString &error)
{
    if (m_done)
        return;
    qCInfo(TELLY_MIRACAST).noquote() << "session ended after" << m_clock.elapsed() / 1000.0 << "s, last step:" << m_stage
                                     << (error.isEmpty() ? u"(no error)"_s : error);
    stop();
    if (error.isEmpty())
        Q_EMIT ended();
    else
        Q_EMIT failed(error);
}

void MiracastSession::reached(const QString &stage)
{
    m_stage = stage;
    qCInfo(TELLY_MIRACAST).noquote() << "step:" << stage << "at" << m_clock.elapsed() / 1000.0 << "s";
}

void MiracastSession::onDeviceState(uint state, uint oldState, uint reason)
{
    qCInfo(TELLY_MIRACAST).noquote() << "Wi-Fi Direct device" << deviceStateName(oldState) << "to" << deviceStateName(state) << "reason" << reason;
}

// What the logs need to tell a driver problem from a TV problem: the TV as NetworkManager sees it,
// and the home Wi-Fi channel the Wi-Fi card also has to serve.
void MiracastSession::logSetup()
{
    const QString peer = u"org.freedesktop.NetworkManager.WifiP2PPeer"_s;
    qCInfo(TELLY_MIRACAST).noquote() << "TV:" << nmProperty(m_peer, peer, u"Name"_s).toString() << "model" << nmProperty(m_peer, peer, u"Model"_s).toString()
                                     << nmProperty(m_peer, peer, u"ModelNumber"_s).toString() << "address"
                                     << nmProperty(m_peer, peer, u"HwAddress"_s).toString() << "signal" << nmProperty(m_peer, peer, u"Strength"_s).toUInt()
                                     << "WFD" << nmProperty(m_peer, peer, u"WfdIEs"_s).toByteArray().toHex(' ');
    qCInfo(TELLY_MIRACAST).noquote() << "Wi-Fi Direct device" << m_device << nmProperty(m_device, NM_DEVICE, u"Interface"_s).toString() << "driver"
                                     << nmProperty(m_device, NM_DEVICE, u"Driver"_s).toString()
                                     << nmProperty(m_device, NM_DEVICE, u"FirmwareVersion"_s).toString();

    const QDBusMessage devices =
        QDBusConnection::systemBus().call(QDBusMessage::createMethodCall(NM_SERVICE, NM_PATH, NM_SERVICE, u"GetDevices"_s), QDBus::Block, 2000);
    const QDBusArgument list = devices.arguments().value(0).value<QDBusArgument>();
    QList<QDBusObjectPath> paths;
    list >> paths;
    for (const QDBusObjectPath &path : std::as_const(paths)) {
        if (nmProperty(path.path(), NM_DEVICE, u"DeviceType"_s).toUInt() != 2) // Wi-Fi
            continue;
        const QString name = nmProperty(path.path(), NM_DEVICE, u"Interface"_s).toString();
        const QString ap = objectPath(nmProperty(path.path(), u"org.freedesktop.NetworkManager.Device.Wireless"_s, u"ActiveAccessPoint"_s));
        if (ap.isEmpty() || ap == u"/"_s) {
            qCInfo(TELLY_MIRACAST).noquote() << "home Wi-Fi" << name << "is not connected";
            continue;
        }
        const QString apInterface = u"org.freedesktop.NetworkManager.AccessPoint"_s;
        qCInfo(TELLY_MIRACAST).noquote() << "home Wi-Fi" << name << "on" << nmProperty(ap, apInterface, u"Frequency"_s).toUInt() << "MHz, signal"
                                         << nmProperty(ap, apInterface, u"Strength"_s).toUInt() << "max bitrate"
                                         << nmProperty(ap, apInterface, u"MaxBitrate"_s).toUInt() << "kb/s";
    }
}

void MiracastSession::logGroup()
{
    const QVariant devices = nmProperty(m_active, NM_ACTIVE, u"Devices"_s);
    QList<QDBusObjectPath> paths;
    devices.value<QDBusArgument>() >> paths;
    for (const QDBusObjectPath &path : std::as_const(paths))
        qCInfo(TELLY_MIRACAST).noquote() << "group interface" << nmProperty(path.path(), NM_DEVICE, u"IpInterface"_s).toString();
    const QString ip4 = objectPath(nmProperty(m_active, NM_ACTIVE, u"Ip4Config"_s));
    if (ip4.isEmpty() || ip4 == u"/"_s)
        return;
    const QString config = u"org.freedesktop.NetworkManager.IP4Config"_s;
    QList<QVariantMap> addresses;
    nmProperty(ip4, config, u"AddressData"_s).value<QDBusArgument>() >> addresses;
    for (const QVariantMap &address : std::as_const(addresses))
        qCInfo(TELLY_MIRACAST).noquote() << "our address" << address.value(u"address"_s).toString() << "/" << address.value(u"prefix"_s).toUInt();
    qCInfo(TELLY_MIRACAST).noquote() << "gateway (the TV)" << nmProperty(ip4, config, u"Gateway"_s).toString();
}
