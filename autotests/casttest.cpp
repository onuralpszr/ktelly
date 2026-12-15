// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "castprotocol.h"

#include <QTest>
#include <QtEndian>

namespace
{

// Builds mDNS answers the way a Chromecast sends them.
class Packet
{
public:
    Packet(int answers, int additional)
    {
        m_data = QByteArray("\x00\x00\x84\x00\x00\x00", 6);
        put16(answers);
        put16(0);
        put16(additional);
    }

    // Writes a name and returns where it starts, for compression pointers.
    int name(const QStringList &labels, int pointer = -1)
    {
        const int at = int(m_data.size());
        for (const QString &label : labels) {
            m_data.append(char(label.size()));
            m_data.append(label.toUtf8());
        }
        if (pointer >= 0) {
            put16(0xC000 | pointer);
        } else {
            m_data.append('\0');
        }
        return at;
    }

    void record(quint16 type, const QByteArray &rdata)
    {
        put16(type);
        put16(1); // class IN
        m_data.append(QByteArray("\x00\x00\x00\x78", 4)); // ttl
        put16(quint16(rdata.size()));
        m_data.append(rdata);
    }

    QByteArray data() const
    {
        return m_data;
    }

private:
    void put16(int value)
    {
        char bytes[2];
        qToBigEndian<quint16>(quint16(value), bytes);
        m_data.append(bytes, 2);
    }

    QByteArray m_data;
};

QByteArray txt(const QList<QByteArray> &entries)
{
    QByteArray out;
    for (const QByteArray &entry : entries) {
        out.append(char(entry.size()));
        out.append(entry);
    }
    return out;
}

} // namespace

class CastTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // The bytes protobuf itself produces for this CastMessage.
    void encodesLikeProtobuf()
    {
        const QByteArray bytes = Cast::encode({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")});
        QCOMPARE(bytes.toHex(),
                 QByteArray("00000010"
                            "0800"
                            "120161"
                            "1a0162"
                            "220163"
                            "2800"
                            "320164"));
    }

    void readsBackWhatItWrites()
    {
        const Cast::Message sent{QStringLiteral("sender-ktelly"),
                                 QStringLiteral("receiver-0"),
                                 Cast::ReceiverNamespace,
                                 QStringLiteral("{\"type\":\"LAUNCH\",\"appId\":\"CC1AD845\",\"requestId\":1}")};
        QByteArray buffer = Cast::encode(sent) + Cast::encode(sent);
        bool error = true;
        QCOMPARE(Cast::takeMessage(buffer, &error), sent);
        QVERIFY(!error);
        QCOMPARE(Cast::takeMessage(buffer), sent);
        QVERIFY(buffer.isEmpty());
        QVERIFY(!Cast::takeMessage(buffer));
    }

    void waitsForTheRestOfAMessage()
    {
        const QByteArray whole = Cast::encode({QStringLiteral("a"), QStringLiteral("b"), Cast::MediaNamespace, QStringLiteral("{}")});
        QByteArray buffer = whole.left(whole.size() - 3);
        bool error = true;
        QVERIFY(!Cast::takeMessage(buffer, &error));
        QVERIFY(!error);
        buffer += whole.right(3);
        QVERIFY(Cast::takeMessage(buffer));
    }

    void rejectsHugeLengths()
    {
        QByteArray buffer("\x7f\xff\xff\xff\x08\x00", 6);
        bool error = false;
        QVERIFY(!Cast::takeMessage(buffer, &error));
        QVERIFY(error);
    }

    void readsAChromecastAnswer()
    {
        Packet p(1, 3);
        const int service = p.name({QStringLiteral("_googlecast"), QStringLiteral("_tcp"), QStringLiteral("local")});
        QByteArray ptr;
        ptr.append(char(26));
        ptr.append("Chromecast-1a2b3c4d5e6f7a8b");
        ptr.append(char(0xC0));
        ptr.append(char(service));
        p.record(12, ptr);

        const int instance = p.name({QStringLiteral("Chromecast-1a2b3c4d5e6f7a8b")}, service);
        p.record(16, txt({"id=1a2b3c4d5e6f7a8b", "md=Chromecast", "fn=Living Room TV", "ve=05"}));
        p.name({}, instance);
        p.record(33, QByteArray("\x00\x00\x00\x00\x1f\x49\x00", 7)); // priority, weight, port 8009, target root
        p.name({QStringLiteral("1a2b"), QStringLiteral("local")});
        p.record(1, QByteArray("\xc0\xa8\x01\x2a", 4)); // 192.168.1.42

        const auto info = Cast::parseMdnsAnswer(p.data(), QStringLiteral("192.168.1.99"));
        QVERIFY(info);
        QCOMPARE(info->name, QStringLiteral("Living Room TV"));
        QCOMPARE(info->model, QStringLiteral("Chromecast"));
        QCOMPARE(info->id, QStringLiteral("1a2b3c4d5e6f7a8b"));
        QCOMPARE(info->address, QStringLiteral("192.168.1.42"));
        QCOMPARE(info->port, quint16(8009));
    }

    void ignoresOtherServices()
    {
        Packet p(1, 0);
        p.name({QStringLiteral("_airplay"), QStringLiteral("_tcp"), QStringLiteral("local")});
        p.record(16, txt({"fn=Not a Chromecast"}));
        QVERIFY(!Cast::parseMdnsAnswer(p.data(), QStringLiteral("192.168.1.5")));
    }

    void survivesBrokenPackets()
    {
        Packet p(1, 0);
        const int at = p.name({QStringLiteral("_googlecast"), QStringLiteral("_tcp"), QStringLiteral("local")});
        QByteArray loop = p.data();
        loop.append(char(0xC0));
        loop.append(char(loop.size() - 1)); // a pointer to itself
        Q_UNUSED(at)
        QVERIFY(!Cast::parseMdnsAnswer(loop, QStringLiteral("1.2.3.4")));
        QVERIFY(!Cast::parseMdnsAnswer(QByteArray("\x00\x01", 2), QStringLiteral("1.2.3.4")));
    }

    void queryAsksForGoogleCast()
    {
        const QByteArray q = Cast::mdnsQuery();
        QVERIFY(q.contains("_googlecast"));
        QCOMPARE(q.size(), 12 + 1 + 11 + 1 + 4 + 1 + 5 + 1 + 4);
    }
};

QTEST_GUILESS_MAIN(CastTest)

#include "casttest.moc"
