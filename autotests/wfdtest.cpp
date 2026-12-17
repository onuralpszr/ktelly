// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracast.h"
#include "wfdiscovery.h"

#include <QTest>

namespace
{

// A WFD Device Information subelement: ID 0, length 6, then the info bits, RTSP port and throughput.
QByteArray deviceInfo(quint16 bits, quint16 port = 7236, quint16 throughput = 50)
{
    QByteArray b("\x00\x00\x06", 3);
    for (quint16 v : {bits, port, throughput}) {
        b.append(char(v >> 8));
        b.append(char(v & 0xFF));
    }
    return b;
}

// Wraps subelements in a vendor specific element with the Wi-Fi Alliance WFD OUI.
QByteArray vendorElement(const QByteArray &subelements)
{
    return QByteArray("\xDD", 1) + char(subelements.size() + 4) + QByteArray("\x50\x6F\x9A\x0A", 4) + subelements;
}

} // namespace

class WfdTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void picks1080pWhenTheTvTakesIt()
    {
        const QString video = QStringLiteral("00 00 02 10 0001FFFF 3FFFFFFF 00000FFF 00 0000 0000 11 none none");
        const MiracastFormat f = Wfd::pickFormat(video, QStringLiteral("LPCM 00000003 00, AAC 00000007 00"));
        QCOMPARE(f.width, 1920);
        QCOMPARE(f.height, 1080);
        QCOMPARE(f.fps, 30);
        QVERIFY(f.audio);
        QCOMPARE(Wfd::videoFormatsFor(f, video), QStringLiteral("00 00 02 10 00000080 00000000 00000000 00 0000 0000 00 none none"));
    }

    void fallsBackTo480pWithoutAac()
    {
        const QString video = QStringLiteral("00 00 01 01 00000001 00000000 00000000 00 0000 0000 00 none none");
        const MiracastFormat f = Wfd::pickFormat(video, QStringLiteral("LPCM 00000002 00"));
        QCOMPARE(f.width, 640);
        QCOMPARE(f.height, 480);
        QVERIFY(!f.audio);
        QCOMPARE(Wfd::videoFormatsFor(f, video), QStringLiteral("00 00 01 01 00000001 00000000 00000000 00 0000 0000 00 none none"));
    }

    void readsTheRtpPortAndParameters()
    {
        QCOMPARE(Wfd::rtpPort(QStringLiteral("RTP/AVP/UDP;unicast 1028 0 mode=play")), quint16(1028));
        QCOMPARE(Wfd::rtpPort(QStringLiteral("RTP/AVP/UDP;unicast 19000 0 mode=play")), quint16(19000));
        QCOMPARE(Wfd::rtpPort(QStringLiteral("nonsense")), quint16(1028));
        const auto params = Wfd::parameters("wfd_audio_codecs: AAC 00000001 00\r\nwfd_client_rtp_ports: RTP/AVP/UDP;unicast 1028 0 mode=play\r\n");
        QCOMPARE(params.value(QStringLiteral("wfd_audio_codecs")), QStringLiteral("AAC 00000001 00"));
        QCOMPARE(Wfd::rtpPort(params.value(QStringLiteral("wfd_client_rtp_ports"))), quint16(1028));
    }

    void readsAnAvailableSink()
    {
        // Primary sink, session available, HDCP 2, like a Samsung TV in screen mirroring mode.
        const auto info = parseWfdIes(deviceInfo(0x0111, 7236, 50));
        QVERIFY(info);
        QCOMPARE(info->type, WfdDeviceInfo::PrimarySink);
        QVERIFY(info->isSink());
        QVERIFY(info->available);
        QVERIFY(info->hdcp);
        QVERIFY(!info->noAudio);
        QCOMPARE(info->rtspPort, quint16(7236));
        QCOMPARE(info->maxThroughput, quint16(50));
    }

    void readsTheSourceGnomeNetworkDisplaysSends()
    {
        const auto info = parseWfdIes(QByteArray("\x00\x00\x06\x00\x90\x1c\x44\x00\xc8", 9));
        QVERIFY(info);
        QCOMPARE(info->type, WfdDeviceInfo::Source);
        QVERIFY(!info->isSink());
        QVERIFY(info->available);
        QVERIFY(info->prefersTdls);
        QCOMPARE(info->maxThroughput, quint16(200));
    }

    void readsASamsungTv()
    {
        // What a 2018 Samsung UE55NU7300 sends while its Screen Mirroring is waiting.
        const auto info = parseWfdIes(QByteArray("\x00\x00\x06\x01\x11\x1c\x44\x00\x36", 9));
        QVERIFY(info);
        QCOMPARE(info->type, WfdDeviceInfo::PrimarySink);
        QVERIFY(info->isSink());
        QVERIFY(info->available);
        QVERIFY(info->hdcp);
        QCOMPARE(info->rtspPort, quint16(7236));
        QCOMPARE(info->maxThroughput, quint16(54));
    }

    void readsABusyDualRoleDevice()
    {
        const auto info = parseWfdIes(deviceInfo(0x0403, 554));
        QVERIFY(info);
        QCOMPARE(info->type, WfdDeviceInfo::DualRole);
        QVERIFY(info->isSink());
        QVERIFY(!info->available);
        QVERIFY(info->noAudio);
        QCOMPARE(info->rtspPort, quint16(554));
    }

    void skipsOtherSubelements()
    {
        // Associated BSSID (ID 1) and extended capability (ID 7) before the device info.
        const QByteArray bssid("\x01\x00\x06\x11\x22\x33\x44\x55\x66", 9);
        const QByteArray extended("\x07\x00\x02\x00\x01", 5);
        const auto info = parseWfdIes(bssid + extended + deviceInfo(0x0011));
        QVERIFY(info);
        QCOMPARE(info->type, WfdDeviceInfo::PrimarySink);
    }

    void readsWholeVendorElements()
    {
        const auto info = parseWfdIes(vendorElement(deviceInfo(0x0011, 7250)));
        QVERIFY(info);
        QCOMPARE(info->rtspPort, quint16(7250));

        // A WFD element split in two, with an unrelated vendor element in front.
        const QByteArray other = QByteArray("\xDD\x05\x00\x50\xF2\x04\x10", 7);
        const QByteArray whole = deviceInfo(0x0011, 7236, 300);
        const auto split = parseWfdIes(other + vendorElement(whole.left(4)) + vendorElement(whole.mid(4)));
        QVERIFY(split);
        QCOMPARE(split->maxThroughput, quint16(300));
    }

    void rejectsBrokenData()
    {
        QVERIFY(!parseWfdIes(QByteArray()));
        QVERIFY(!parseWfdIes(deviceInfo(0x0011).left(7)));
        QVERIFY(!parseWfdIes(QByteArray("\x00\x00\x02\x00\x11", 5)));
        QVERIFY(!parseWfdIes(QByteArray("\x01\x00\x06\x11\x22\x33\x44\x55\x66", 9)));
    }
};

QTEST_GUILESS_MAIN(WfdTest)

#include "wfdtest.moc"
