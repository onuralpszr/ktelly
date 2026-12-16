// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "castprotocol.h"

#include <QHostAddress>
#include <QtEndian>

namespace
{

// Protobuf wire types
constexpr int Varint = 0;
constexpr int LengthDelimited = 2;

// CastMessage fields
constexpr int ProtocolVersion = 1;
constexpr int SourceId = 2;
constexpr int DestinationId = 3;
constexpr int Namespace = 4;
constexpr int PayloadType = 5;
constexpr int PayloadUtf8 = 6;

// No real message comes close to this; anything bigger means we lost track of the stream.
constexpr quint32 MaxMessage = 1024 * 1024;

void putVarint(QByteArray &out, quint64 value)
{
    while (value >= 0x80) {
        out.append(char((value & 0x7F) | 0x80));
        value >>= 7;
    }
    out.append(char(value));
}

void putString(QByteArray &out, int field, const QString &text)
{
    const QByteArray bytes = text.toUtf8();
    putVarint(out, (field << 3) | LengthDelimited);
    putVarint(out, bytes.size());
    out.append(bytes);
}

bool readVarint(const QByteArray &in, qsizetype &pos, quint64 &value)
{
    value = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (pos >= in.size())
            return false;
        const uchar byte = in.at(pos++);
        value |= quint64(byte & 0x7F) << shift;
        if (!(byte & 0x80))
            return true;
    }
    return false;
}

std::optional<Cast::Message> decodeBody(const QByteArray &body)
{
    Cast::Message message;
    qsizetype pos = 0;
    while (pos < body.size()) {
        quint64 key = 0;
        if (!readVarint(body, pos, key))
            return std::nullopt;
        const int field = int(key >> 3);
        const int type = int(key & 7);
        if (type == Varint) {
            quint64 ignored = 0;
            if (!readVarint(body, pos, ignored))
                return std::nullopt;
        } else if (type == LengthDelimited) {
            quint64 length = 0;
            if (!readVarint(body, pos, length) || length > quint64(body.size() - pos))
                return std::nullopt;
            const QString text = QString::fromUtf8(body.mid(pos, qsizetype(length)));
            pos += qsizetype(length);
            switch (field) {
            case SourceId:
                message.source = text;
                break;
            case DestinationId:
                message.destination = text;
                break;
            case Namespace:
                message.nameSpace = text;
                break;
            case PayloadUtf8:
                message.payload = text;
                break;
            default:
                break; // binary payloads and anything newer
            }
        } else {
            return std::nullopt;
        }
    }
    return message;
}

// mDNS record types
constexpr quint16 TypeA = 1;
constexpr quint16 TypePtr = 12;
constexpr quint16 TypeTxt = 16;
constexpr quint16 TypeSrv = 33;

// Reads a DNS name at pos, following compression pointers, and moves pos past it.
bool readName(const QByteArray &packet, qsizetype &pos, QString *name)
{
    QStringList labels;
    qsizetype at = pos;
    bool jumped = false;
    for (int hops = 0; hops < 32; ++hops) {
        if (at >= packet.size())
            return false;
        const uchar length = packet.at(at);
        if (length == 0) {
            if (!jumped)
                pos = at + 1;
            if (name)
                *name = labels.join(QLatin1Char('.'));
            return true;
        }
        if ((length & 0xC0) == 0xC0) {
            if (at + 1 >= packet.size())
                return false;
            if (!jumped)
                pos = at + 2;
            jumped = true;
            at = ((length & 0x3F) << 8) | uchar(packet.at(at + 1));
            continue;
        }
        if (at + 1 + length > packet.size())
            return false;
        labels << QString::fromUtf8(packet.mid(at + 1, length));
        at += 1 + length;
    }
    return false;
}

quint16 read16(const QByteArray &packet, qsizetype pos)
{
    return quint16(uchar(packet.at(pos)) << 8 | uchar(packet.at(pos + 1)));
}

} // namespace

QByteArray Cast::encode(const Message &message)
{
    QByteArray body;
    putVarint(body, (ProtocolVersion << 3) | Varint);
    putVarint(body, 0); // CASTV2_1_0
    putString(body, SourceId, message.source);
    putString(body, DestinationId, message.destination);
    putString(body, Namespace, message.nameSpace);
    putVarint(body, (PayloadType << 3) | Varint);
    putVarint(body, 0); // STRING
    putString(body, PayloadUtf8, message.payload);

    QByteArray out(4, Qt::Uninitialized);
    qToBigEndian<quint32>(quint32(body.size()), out.data());
    return out + body;
}

std::optional<Cast::Message> Cast::takeMessage(QByteArray &buffer, bool *error)
{
    if (error)
        *error = false;
    if (buffer.size() < 4)
        return std::nullopt;
    const quint32 length = qFromBigEndian<quint32>(buffer.constData());
    if (length > MaxMessage) {
        if (error)
            *error = true;
        return std::nullopt;
    }
    if (buffer.size() < 4 + qsizetype(length))
        return std::nullopt;
    const QByteArray body = buffer.mid(4, length);
    buffer.remove(0, 4 + length);
    auto message = decodeBody(body);
    if (!message && error)
        *error = true;
    return message;
}

QByteArray Cast::mdnsQuery()
{
    // One question, PTR _googlecast._tcp.local, asking for a direct (unicast) answer.
    QByteArray q("\x00\x00\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00", 12);
    for (const char *label : {"_googlecast", "_tcp", "local"}) {
        q.append(char(qstrlen(label)));
        q.append(label);
    }
    q.append("\x00\x00\x0c\x80\x01", 5);
    return q;
}

std::optional<Cast::DeviceInfo> Cast::parseMdnsAnswer(const QByteArray &packet, const QString &sender)
{
    if (packet.size() < 12)
        return std::nullopt;
    const int questions = read16(packet, 4);
    const int records = read16(packet, 6) + read16(packet, 8) + read16(packet, 10);

    qsizetype pos = 12;
    for (int i = 0; i < questions; ++i) {
        if (!readName(packet, pos, nullptr) || pos + 4 > packet.size())
            return std::nullopt;
        pos += 4;
    }

    bool isCast = false;
    DeviceInfo info;
    info.address = sender;
    for (int i = 0; i < records; ++i) {
        QString owner;
        if (!readName(packet, pos, &owner) || pos + 10 > packet.size())
            return std::nullopt;
        const quint16 type = read16(packet, pos);
        const quint16 length = read16(packet, pos + 8);
        pos += 10;
        if (pos + length > packet.size())
            return std::nullopt;
        const qsizetype end = pos + length;

        if (owner.contains(QLatin1String("_googlecast._tcp")))
            isCast = true;
        if (type == TypeSrv && length > 6) {
            info.port = read16(packet, pos + 4);
        } else if (type == TypeA && length == 4) {
            info.address = QHostAddress(qFromBigEndian<quint32>(packet.constData() + pos)).toString();
        } else if (type == TypeTxt) {
            for (qsizetype at = pos; at < end;) {
                const int size = uchar(packet.at(at));
                const QByteArray entry = packet.mid(at + 1, qMin<qsizetype>(size, end - at - 1));
                at += 1 + size;
                const int equals = entry.indexOf('=');
                if (equals < 0)
                    continue;
                const QByteArray key = entry.left(equals);
                const QString value = QString::fromUtf8(entry.mid(equals + 1));
                if (key == "fn")
                    info.name = value;
                else if (key == "md")
                    info.model = value;
                else if (key == "id")
                    info.id = value;
            }
        } else if (type == TypePtr) {
            // The instance name, used as a fallback when there is no fn entry.
            QString instance;
            qsizetype at = pos;
            if (readName(packet, at, &instance) && info.name.isEmpty() && instance.contains(QLatin1String("_googlecast")))
                info.name = instance.section(QLatin1Char('.'), 0, 0);
        }
        pos = end;
    }
    if (!isCast)
        return std::nullopt;
    if (info.name.isEmpty())
        info.name = info.model.isEmpty() ? info.address : info.model;
    return info;
}
