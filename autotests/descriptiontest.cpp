// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "discovery.h"

#include <QTest>

namespace
{

QByteArray description(const QString &services, const QString &name = QStringLiteral("[TV] Living Room"))
{
    return QStringLiteral(
               "<?xml version=\"1.0\"?>"
               "<root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device>"
               "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
               "<friendlyName>%1</friendlyName>"
               "<manufacturer>Samsung Electronics</manufacturer><modelName>UE55NU7300</modelName>"
               "<serviceList>%2</serviceList></device></root>")
        .arg(name, services)
        .toUtf8();
}

QString service(const QString &type, const QString &control)
{
    return QStringLiteral("<service><serviceType>%1</serviceType><controlURL>%2</controlURL></service>").arg(type, control);
}

const QString AVTransport = QStringLiteral("urn:schemas-upnp-org:service:AVTransport:1");
const QString RenderingControl = QStringLiteral("urn:schemas-upnp-org:service:RenderingControl:1");

} // namespace

class DescriptionTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void readsNameModelAndControl()
    {
        Device dev;
        const QUrl base(QStringLiteral("http://192.168.1.9:9197/dmr"));
        const QByteArray xml = description(service(RenderingControl, QStringLiteral("/upnp/control/RenderingControl1"))
                                           + service(AVTransport, QStringLiteral("/upnp/control/AVTransport1")));
        QVERIFY(parseDeviceDescription(xml, base, dev));
        QCOMPARE(dev.name, QStringLiteral("[TV] Living Room"));
        QCOMPARE(dev.model, QStringLiteral("Samsung Electronics UE55NU7300"));
        QCOMPARE(dev.control, QStringLiteral("http://192.168.1.9:9197/upnp/control/AVTransport1"));
        QCOMPARE(dev.icon, QStringLiteral("video-television"));
    }

    void resolvesRelativeControlUrls()
    {
        Device dev;
        const QUrl base(QStringLiteral("http://10.0.0.5:1400/xml/device_description.xml"));
        QVERIFY(parseDeviceDescription(description(service(AVTransport, QStringLiteral("control/avt"))), base, dev));
        QCOMPARE(dev.control, QStringLiteral("http://10.0.0.5:1400/xml/control/avt"));
    }

    void rejectsDevicesThatCannotPlay()
    {
        Device dev;
        const QUrl base(QStringLiteral("http://192.168.1.2/description.xml"));
        QVERIFY(!parseDeviceDescription(description(service(RenderingControl, QStringLiteral("/rc"))), base, dev));
    }

    void fallsBackToTheHostAsName()
    {
        Device dev;
        const QUrl base(QStringLiteral("http://192.168.1.20:8080/dmr"));
        QVERIFY(parseDeviceDescription(description(service(AVTransport, QStringLiteral("/avt")), QString()), base, dev));
        QCOMPARE(dev.name, QStringLiteral("192.168.1.20"));
    }

    void rejectsBrokenXml()
    {
        Device dev;
        QVERIFY(!parseDeviceDescription(QByteArrayLiteral("<root><device>"), QUrl(QStringLiteral("http://1.2.3.4/")), dev));
    }
};

QTEST_GUILESS_MAIN(DescriptionTest)

#include "descriptiontest.moc"
