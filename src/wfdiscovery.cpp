// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "wfdiscovery.h"
#include "logging.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusVariant>

#include <QtEndian>

using namespace Qt::Literals::StringLiterals;

namespace
{

const QString NM_SERVICE = u"org.freedesktop.NetworkManager"_s;
const QString NM_PATH = u"/org/freedesktop/NetworkManager"_s;
const QString NM_DEVICE = u"org.freedesktop.NetworkManager.Device"_s;
const QString NM_P2P_DEVICE = u"org.freedesktop.NetworkManager.Device.WifiP2P"_s;
const QString NM_P2P_PEER = u"org.freedesktop.NetworkManager.WifiP2PPeer"_s;
const QString DBUS_PROPERTIES = u"org.freedesktop.DBus.Properties"_s;

constexpr uint NM_DEVICE_TYPE_WIFI_P2P = 30;

// NetworkManager ends a find after 30 seconds. Starting the next one while it still runs makes
// wpa_supplicant reject it ("a scan is already pending"), so wait until it is over.
constexpr int FIND_SECONDS = 30;
constexpr int RESTART_FIND_MS = (FIND_SECONDS + 2) * 1000;

// WFD subelement IDs, from the Wi-Fi Display specification.
constexpr uchar SUBELEMENT_DEVICE_INFO = 0;

// The vendor specific element that carries them: OUI 50:6F:9A (Wi-Fi Alliance), type 0x0A.
constexpr uchar VENDOR_ELEMENT = 0xDD;
const QByteArray WFD_OUI_TYPE = QByteArrayLiteral("\x50\x6F\x9A\x0A");

// A peer property, or an invalid QVariant.
QVariant nmProperty(const QString &path, const QString &interface, const QString &name)
{
    QDBusMessage call = QDBusMessage::createMethodCall(NM_SERVICE, path, DBUS_PROPERTIES, u"Get"_s);
    call << interface << name;
    const QDBusReply<QDBusVariant> reply = QDBusConnection::systemBus().call(call, QDBus::Block, 3000);
    return reply.isValid() ? reply.value().variant() : QVariant();
}

// NetworkManager sends "ay" properties as a QDBusArgument when read through Get.
QByteArray toBytes(const QVariant &value)
{
    if (value.canConvert<QDBusArgument>()) {
        QByteArray bytes;
        value.value<QDBusArgument>() >> bytes;
        return bytes;
    }
    return value.toByteArray();
}

QList<QDBusObjectPath> toPaths(const QVariant &value)
{
    if (value.canConvert<QDBusArgument>()) {
        QList<QDBusObjectPath> paths;
        value.value<QDBusArgument>() >> paths;
        return paths;
    }
    return value.value<QList<QDBusObjectPath>>();
}

// Strips the vendor element headers when we were given whole elements, and joins
// the bodies, because a long WFD element can be split over several.
QByteArray subelements(const QByteArray &ies)
{
    if (ies.isEmpty() || uchar(ies.at(0)) != VENDOR_ELEMENT) {
        return ies;
    }
    QByteArray joined;
    qsizetype pos = 0;
    while (pos + 2 <= ies.size()) {
        const int length = uchar(ies.at(pos + 1));
        if (pos + 2 + length > ies.size()) {
            break;
        }
        const QByteArray body = ies.mid(pos + 2, length);
        if (uchar(ies.at(pos)) == VENDOR_ELEMENT && body.startsWith(WFD_OUI_TYPE)) {
            joined += body.mid(WFD_OUI_TYPE.size());
        }
        pos += 2 + length;
    }
    return joined;
}

} // namespace

QString WfdDeviceInfo::typeName() const
{
    switch (type) {
    case Source:
        return u"source"_s;
    case PrimarySink:
        return u"sink"_s;
    case SecondarySink:
        return u"secondary sink"_s;
    case DualRole:
        return u"source or sink"_s;
    }
    return {};
}

std::optional<WfdDeviceInfo> parseWfdIes(const QByteArray &ies)
{
    const QByteArray data = subelements(ies);
    const auto *bytes = reinterpret_cast<const uchar *>(data.constData());
    qsizetype pos = 0;
    // Each subelement is an ID byte, a big endian 16 bit length and the body.
    while (pos + 3 <= data.size()) {
        const uchar id = bytes[pos];
        const quint16 length = qFromBigEndian<quint16>(bytes + pos + 1);
        const qsizetype body = pos + 3;
        if (body + length > data.size()) {
            break;
        }
        if (id == SUBELEMENT_DEVICE_INFO && length >= 6) {
            const quint16 bits = qFromBigEndian<quint16>(bytes + body);
            WfdDeviceInfo info;
            info.type = WfdDeviceInfo::Type(bits & 0x3);
            info.available = ((bits >> 4) & 0x3) == 0x1;
            info.prefersTdls = bits & (1 << 7);
            info.hdcp = bits & (1 << 8);
            info.noAudio = bits & (1 << 10);
            info.rtspPort = qFromBigEndian<quint16>(bytes + body + 2);
            info.maxThroughput = qFromBigEndian<quint16>(bytes + body + 4);
            return info;
        }
        pos = body + length;
    }
    return std::nullopt;
}

WifiDirectDiscovery::WifiDirectDiscovery(QObject *parent)
    : QObject(parent)
    , m_device(findP2pDevice())
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &WifiDirectDiscovery::stop);
    m_restart.setInterval(RESTART_FIND_MS);
    connect(&m_restart, &QTimer::timeout, this, &WifiDirectDiscovery::startFind);

    if (m_device.isEmpty()) {
        qCDebug(TELLY_DISCOVERY) << "No Wi-Fi Direct device, Miracast search is off";
        return;
    }
    watchDevice(true);
}

void WifiDirectDiscovery::watchDevice(bool on)
{
    QDBusConnection bus = QDBusConnection::systemBus();
    if (on) {
        bus.connect(NM_SERVICE, m_device, NM_P2P_DEVICE, u"PeerAdded"_s, this, SLOT(onPeerAdded(QDBusObjectPath)));
        bus.connect(NM_SERVICE, m_device, NM_P2P_DEVICE, u"PeerRemoved"_s, this, SLOT(onPeerRemoved(QDBusObjectPath)));
    } else {
        bus.disconnect(NM_SERVICE, m_device, NM_P2P_DEVICE, u"PeerAdded"_s, this, SLOT(onPeerAdded(QDBusObjectPath)));
        bus.disconnect(NM_SERVICE, m_device, NM_P2P_DEVICE, u"PeerRemoved"_s, this, SLOT(onPeerRemoved(QDBusObjectPath)));
    }
}

WifiDirectDiscovery::~WifiDirectDiscovery()
{
    stop();
}

QString WifiDirectDiscovery::findP2pDevice()
{
    QDBusMessage call = QDBusMessage::createMethodCall(NM_SERVICE, NM_PATH, u"org.freedesktop.NetworkManager"_s, u"GetDevices"_s);
    const QDBusReply<QList<QDBusObjectPath>> reply = QDBusConnection::systemBus().call(call, QDBus::Block, 3000);
    if (!reply.isValid()) {
        return {};
    }
    for (const QDBusObjectPath &device : reply.value()) {
        if (nmProperty(device.path(), NM_DEVICE, u"DeviceType"_s).toUInt() == NM_DEVICE_TYPE_WIFI_P2P) {
            return device.path();
        }
    }
    return {};
}

void WifiDirectDiscovery::search(int seconds)
{
    // NetworkManager makes a new Wi-Fi Direct device when wpa_supplicant restarts or after
    // sleep, so look it up again before each search.
    const QString device = findP2pDevice();
    if (device != m_device) {
        qCDebug(TELLY_DISCOVERY) << "Wi-Fi Direct device is now" << device;
        if (!m_device.isEmpty())
            watchDevice(false);
        m_device = device;
        if (!m_device.isEmpty())
            watchDevice(true);
    }
    if (m_device.isEmpty()) {
        return;
    }
    // A find that is still running only gets more time, a second one would be rejected.
    if (!m_restart.isActive()) {
        startFind();
        m_restart.start();
    }
    m_timer.start(seconds * 1000);

    // Peers NetworkManager already knows from an earlier search.
    for (const QDBusObjectPath &peer : toPaths(nmProperty(m_device, NM_P2P_DEVICE, u"Peers"_s))) {
        onPeerAdded(peer);
    }
}

void WifiDirectDiscovery::stop()
{
    const bool searching = m_restart.isActive();
    m_restart.stop();
    m_timer.stop();
    if (!searching) {
        return;
    }
    const QDBusMessage call = QDBusMessage::createMethodCall(NM_SERVICE, m_device, NM_P2P_DEVICE, u"StopFind"_s);
    QDBusConnection::systemBus().call(call, QDBus::NoBlock);
}

void WifiDirectDiscovery::startFind()
{
    QDBusMessage call = QDBusMessage::createMethodCall(NM_SERVICE, m_device, NM_P2P_DEVICE, u"StartFind"_s);
    call << QVariantMap{{u"timeout"_s, FIND_SECONDS}};
    const QDBusMessage reply = QDBusConnection::systemBus().call(call, QDBus::Block, 5000);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        qCWarning(TELLY_DISCOVERY) << "Wi-Fi Direct search did not start:" << reply.errorMessage();
    } else {
        qCDebug(TELLY_DISCOVERY) << "Wi-Fi Direct search started on" << m_device;
    }
}

void WifiDirectDiscovery::onPeerAdded(const QDBusObjectPath &path)
{
    const QString p = path.path();
    if (!m_watched.contains(p)) {
        m_watched.insert(p);
        // A TV often shows up before its WFD elements arrive, so keep listening.
        QDBusConnection::systemBus()
            .connect(NM_SERVICE, p, DBUS_PROPERTIES, u"PropertiesChanged"_s, this, SLOT(onPeerChanged(QString, QVariantMap, QStringList)));
    }
    readPeer(p);
}

void WifiDirectDiscovery::onPeerRemoved(const QDBusObjectPath &path)
{
    const QString p = path.path();
    QDBusConnection::systemBus()
        .disconnect(NM_SERVICE, p, DBUS_PROPERTIES, u"PropertiesChanged"_s, this, SLOT(onPeerChanged(QString, QVariantMap, QStringList)));
    m_watched.remove(p);
    if (m_lastIes.remove(p)) {
        Q_EMIT lost(p);
    }
}

void WifiDirectDiscovery::onPeerChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated)
{
    Q_UNUSED(invalidated)
    if (interface != NM_P2P_PEER || !changed.contains(u"WfdIEs"_s)) {
        return;
    }
    if (calledFromDBus()) {
        readPeer(message().path());
    } else {
        for (const QString &p : std::as_const(m_watched)) {
            readPeer(p);
        }
    }
}

void WifiDirectDiscovery::readPeer(const QString &path)
{
    const QByteArray ies = toBytes(nmProperty(path, NM_P2P_PEER, u"WfdIEs"_s));
    const QString name = nmProperty(path, NM_P2P_PEER, u"Name"_s).toString();
    if (ies.isEmpty()) {
        qCDebug(TELLY_DISCOVERY) << "Wi-Fi Direct peer without Miracast:" << name << path;
        return;
    }
    if (m_lastIes.value(path) == ies) {
        return;
    }
    const std::optional<WfdDeviceInfo> info = parseWfdIes(ies);
    if (!info) {
        qCDebug(TELLY_DISCOVERY) << "Unreadable WFD elements from" << name << ies.toHex(' ');
        return;
    }
    m_lastIes.insert(path, ies);
    qCDebug(TELLY_DISCOVERY) << "Miracast peer" << name << info->typeName() << "available" << info->available << "port" << info->rtspPort << ies.toHex(' ');
    if (!info->isSink()) {
        return;
    }
    MiracastPeer peer;
    peer.path = path;
    peer.name = name;
    peer.hwAddress = nmProperty(path, NM_P2P_PEER, u"HwAddress"_s).toString();
    const QString manufacturer = nmProperty(path, NM_P2P_PEER, u"Manufacturer"_s).toString();
    QString model = nmProperty(path, NM_P2P_PEER, u"Model"_s).toString();
    // Samsung TVs leave the model name empty and only fill in the model number.
    if (model.isEmpty()) {
        model = nmProperty(path, NM_P2P_PEER, u"ModelNumber"_s).toString();
    }
    peer.model = QStringList{manufacturer, model}.join(u' ').trimmed();
    peer.strength = nmProperty(path, NM_P2P_PEER, u"Strength"_s).toInt();
    peer.info = *info;
    Q_EMIT found(peer);
}
