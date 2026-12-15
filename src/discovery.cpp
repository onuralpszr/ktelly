// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "discovery.h"
#include "logging.h"
#include "ports.h"

#include <QNetworkReply>
#include <QUrl>
#include <QXmlStreamReader>

#include <functional>

namespace
{

const QHostAddress SSDP_GROUP(QStringLiteral("239.255.255.250"));
constexpr quint16 SSDP_PORT = 1900;
const QByteArray AVTRANSPORT = "urn:schemas-upnp-org:service:AVTransport:1";
const QByteArray MEDIA_RENDERER = "urn:schemas-upnp-org:device:MediaRenderer:1";

const QHostAddress MDNS_GROUP(QStringLiteral("224.0.0.251"));
constexpr quint16 MDNS_PORT = 5353;

// An mDNS question for Google Cast devices (_googlecast._tcp.local, PTR). Sent from a
// normal port, devices answer straight to us.
QByteArray castQuery()
{
    QByteArray q("\x00\x00\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00", 12);
    for (const char *label : {"_googlecast", "_tcp", "local"}) {
        q.append(char(qstrlen(label)));
        q.append(label);
    }
    q.append("\x00\x00\x0c\x00\x01", 5);
    return q;
}

// Reads a key=value entry, like fn=Living Room, out of the TXT records of an mDNS answer.
QString txtValue(const QByteArray &packet, const QByteArray &key)
{
    const int at = packet.indexOf(QByteArray(key + '='));
    if (at < 1)
        return {};
    const int length = uchar(packet.at(at - 1));
    return QString::fromUtf8(packet.mid(at + key.size() + 1, length - key.size() - 1));
}

QByteArray header(const QByteArray &data, const QByteArray &name)
{
    for (const QByteArray &line : data.split('\n')) {
        const int colon = line.indexOf(':');
        if (colon > 0 && line.left(colon).trimmed().toLower() == name)
            return line.mid(colon + 1).trimmed();
    }
    return {};
}

// Common description URLs for TVs that do not answer SSDP sent straight to them.
const QList<QPair<int, QString>> KNOWN_PORTS = {
    {9197, QStringLiteral("/dmr")}, // Samsung
    {7676, QStringLiteral("/smp_4_")}, // older Samsung
    {1157, QStringLiteral("/")}, // LG
    {49152, QStringLiteral("/description.xml")},
    {52235, QStringLiteral("/dmr/SamsungMRDesc.xml")},
    {1400, QStringLiteral("/xml/device_description.xml")}, // Sonos
};

using DescribeDone = std::function<void(bool, const Device &)>;

QString pickIcon(const QString &text)
{
    const QString t = text.toLower();
    for (const char *word : {"tv", "samsung", "lg", "sony", "philips", "panasonic", "hisense", "tcl", "bravia", "vestel"}) {
        if (t.contains(QLatin1String(word)))
            return QStringLiteral("video-television");
    }
    if (t.contains(QLatin1String("projector")))
        return QStringLiteral("video-projector");
    return QStringLiteral("video-display");
}

void fetchDescription(QNetworkAccessManager &net, const QString &location, const QString &address, DescribeDone done)
{
    QNetworkRequest req{QUrl(location)};
    req.setTransferTimeout(4000);
    QNetworkReply *reply = net.get(req);
    QObject::connect(reply, &QNetworkReply::finished, reply, [reply, location, address, done] {
        reply->deleteLater();
        Device dev;
        dev.location = location;
        dev.address = address.isEmpty() ? QUrl(location).host() : address;
        if (reply->error() != QNetworkReply::NoError) {
            qCDebug(KTELLY_DISCOVERY).noquote() << "could not read" << location << reply->errorString();
            done(false, dev);
            return;
        }
        const QByteArray xml = reply->readAll();
        const bool ok = parseDeviceDescription(xml, QUrl(location), dev);
        if (ok)
            qCDebug(KTELLY_DISCOVERY).noquote() << "can play video:" << dev.name << dev.model << "control" << dev.control;
        else
            qCDebug(KTELLY_DISCOVERY).noquote() << "skipped" << location << "because it cannot play video sent to it (no AVTransport service)\n" << xml;
        done(ok, dev);
    });
}

} // namespace

// Read friendlyName, model and the AVTransport control URL out of a UPnP description.
bool parseDeviceDescription(const QByteArray &xml, const QUrl &base, Device &dev)
{
    QXmlStreamReader r(xml);
    QString serviceType, controlUrl, manufacturer;
    bool inService = false;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            const auto name = r.name();
            if (name == QLatin1String("service")) {
                inService = true;
                serviceType.clear();
                controlUrl.clear();
            } else if (inService && name == QLatin1String("serviceType")) {
                serviceType = r.readElementText();
            } else if (inService && name == QLatin1String("controlURL")) {
                controlUrl = r.readElementText();
            } else if (name == QLatin1String("friendlyName") && dev.name.isEmpty()) {
                dev.name = r.readElementText().trimmed();
            } else if (name == QLatin1String("manufacturer") && manufacturer.isEmpty()) {
                manufacturer = r.readElementText().trimmed();
            } else if (name == QLatin1String("modelName") && dev.model.isEmpty()) {
                dev.model = r.readElementText().trimmed();
            }
        } else if (r.isEndElement() && r.name() == QLatin1String("service")) {
            inService = false;
            if (serviceType.toUtf8() == AVTRANSPORT && dev.control.isEmpty())
                dev.control = base.resolved(QUrl(controlUrl.trimmed())).toString();
        }
    }
    if (!manufacturer.isEmpty() && !dev.model.startsWith(manufacturer))
        dev.model = QString(manufacturer + QLatin1Char(' ') + dev.model).trimmed();
    dev.icon = pickIcon(dev.name + QLatin1Char(' ') + dev.model);
    if (dev.name.isEmpty())
        dev.name = base.host();
    return !dev.control.isEmpty();
}

QVariantMap Device::toMap() const
{
    return {{QStringLiteral("name"), name},
            {QStringLiteral("address"), address},
            {QStringLiteral("location"), location},
            {QStringLiteral("control"), control},
            {QStringLiteral("model"), model},
            {QStringLiteral("icon"), icon}};
}

Device Device::fromMap(const QVariantMap &m)
{
    Device d;
    d.name = m.value(QStringLiteral("name")).toString();
    d.address = m.value(QStringLiteral("address")).toString();
    d.location = m.value(QStringLiteral("location")).toString();
    d.control = m.value(QStringLiteral("control")).toString();
    d.model = m.value(QStringLiteral("model")).toString();
    d.icon = m.value(QStringLiteral("icon"), QStringLiteral("video-display")).toString();
    return d;
}

Discovery::Discovery(QObject *parent)
    : QObject(parent)
{
    // Devices answer the search on this port, so a firewall rule for it lets the answers in.
    // A second Ktelly, like ktelly --list next to the app, falls back to a random port.
    if (!m_socket.bind(QHostAddress::AnyIPv4, Ports::Search))
        m_socket.bind(QHostAddress::AnyIPv4, 0);
    connect(&m_socket, &QUdpSocket::readyRead, this, &Discovery::readReplies);
    connect(&m_mdns, &QUdpSocket::readyRead, this, &Discovery::readCastReplies);

    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &Discovery::searchingChanged);

    // Some devices miss the first query, so ask again every few seconds while searching.
    m_resend.setInterval(4000);
    connect(&m_resend, &QTimer::timeout, this, [this] {
        if (m_timer.isActive())
            sendQuery(SSDP_GROUP);
        else
            m_resend.stop();
    });

    m_lookupTimer.setSingleShot(true);
    connect(&m_lookupTimer, &QTimer::timeout, this, [this] {
        const QString ip = m_lookupIp;
        if (!ip.isEmpty())
            probePorts(ip, 0);
    });
}

void Discovery::sendQuery(const QHostAddress &to, const QByteArray &target)
{
    const QString host = to == SSDP_GROUP ? QStringLiteral("239.255.255.250") : to.toString();
    const QByteArray query = "M-SEARCH * HTTP/1.1\r\nHOST: " + host.toUtf8() + ":1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: " + target + "\r\n\r\n";
    m_socket.writeDatagram(query, to, SSDP_PORT);
}

void Discovery::sendQuery(const QHostAddress &to)
{
    sendQuery(to, MEDIA_RENDERER);
    // With debug output on, also ask every device on the network, to show what else is
    // there and why it is not listed.
    if (KTELLY_DISCOVERY().isDebugEnabled()) {
        sendQuery(to, "ssdp:all");
        if (m_mdns.state() != QAbstractSocket::BoundState)
            m_mdns.bind(QHostAddress::AnyIPv4, 0);
        m_mdns.writeDatagram(castQuery(), MDNS_GROUP, MDNS_PORT);
    }
}

void Discovery::readCastReplies()
{
    while (m_mdns.hasPendingDatagrams()) {
        QHostAddress from;
        QByteArray data(int(m_mdns.pendingDatagramSize()), Qt::Uninitialized);
        m_mdns.readDatagram(data.data(), data.size(), &from);
        const QString ip = QHostAddress(from.toIPv4Address()).toString();
        if (!data.contains("_googlecast") || m_seenCast.contains(ip))
            continue;
        m_seenCast.insert(ip);
        qCDebug(KTELLY_DISCOVERY).noquote() << "found a Google Cast device at" << ip << "name" << txtValue(data, "fn") << "model" << txtValue(data, "md")
                                            << "- Ktelly cannot share to Google Cast devices yet";
    }
}

void Discovery::search(int seconds)
{
    qCDebug(KTELLY_DISCOVERY).noquote() << "searching for" << seconds << "seconds";
    m_seen.clear();
    m_seenOther.clear();
    m_seenCast.clear();
    m_timer.start(seconds * 1000);
    Q_EMIT searchingChanged();
    sendQuery(SSDP_GROUP);
    sendQuery(SSDP_GROUP);
    m_resend.start();
}

void Discovery::lookup(const QString &ip)
{
    qCDebug(KTELLY_DISCOVERY).noquote() << "looking up" << ip;
    m_lookupIp = ip;
    // Ask the device directly and on the multicast group, since some TVs only answer the latter.
    sendQuery(QHostAddress(ip));
    sendQuery(SSDP_GROUP);
    m_lookupTimer.start(2500);
}

void Discovery::readReplies()
{
    while (m_socket.hasPendingDatagrams()) {
        QHostAddress from;
        QByteArray data(int(m_socket.pendingDatagramSize()), Qt::Uninitialized);
        m_socket.readDatagram(data.data(), data.size(), &from);
        const QString location = QString::fromUtf8(header(data, "location"));
        const QString ip = QHostAddress(from.toIPv4Address()).toString();
        const QByteArray type = header(data, "st");

        // With debug output on, the answers to ssdp:all list everything on the network. Log each
        // once; they are then handled like any other answer, by reading the description.
        const QString key = ip + QLatin1Char(' ') + QString::fromUtf8(type);
        if (type != MEDIA_RENDERER && !m_seenOther.contains(key)) {
            m_seenOther.insert(key);
            qCDebug(KTELLY_DISCOVERY).noquote() << "device" << ip << "type" << type << "server" << header(data, "server") << "location" << location;
        }
        if (location.isEmpty())
            continue;
        if (!m_seen.contains(location))
            qCDebug(KTELLY_DISCOVERY).noquote() << "media renderer answered:" << ip << "server" << header(data, "server") << "location" << location;

        if (!m_lookupIp.isEmpty() && ip == m_lookupIp) {
            m_lookupTimer.stop();
            m_lookupIp.clear();
            fetchDescription(m_net, location, ip, [this, ip](bool ok, const Device &dev) {
                if (ok)
                    Q_EMIT lookupDone(true, dev, ip);
                else
                    probePorts(ip, 0);
            });
            continue;
        }
        if (!m_timer.isActive() || m_seen.contains(location))
            continue;
        m_seen.insert(location);
        fetchDescription(m_net, location, ip, [this](bool ok, const Device &dev) {
            if (ok)
                Q_EMIT found(dev);
        });
    }
}

void Discovery::probePorts(const QString &ip, int index)
{
    m_lookupIp.clear();
    if (index >= KNOWN_PORTS.size()) {
        Q_EMIT lookupDone(false, Device{}, ip);
        return;
    }
    const auto &[port, path] = KNOWN_PORTS.at(index);
    const QString url = QStringLiteral("http://%1:%2%3").arg(ip).arg(port).arg(path);
    qCDebug(KTELLY_DISCOVERY).noquote() << "trying" << url;
    fetchDescription(m_net, url, ip, [this, ip, index](bool ok, const Device &dev) {
        if (ok)
            Q_EMIT lookupDone(true, dev, ip);
        else
            probePorts(ip, index + 1);
    });
}

void Discovery::describe(const QString &location, const QString &address)
{
    fetchDescription(m_net, location, address, [this](bool ok, const Device &dev) {
        if (ok)
            Q_EMIT found(dev);
    });
}
