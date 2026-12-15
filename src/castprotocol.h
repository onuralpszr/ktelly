// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

// The small pieces of the Google Cast protocol that Ktelly needs, kept free of networking
// so they can be tested on their own.
namespace Cast
{

constexpr quint16 DefaultPort = 8009;

// The built-in media player app that every Cast device has.
inline const QString MediaReceiverApp = QStringLiteral("CC1AD845");

inline const QString ConnectionNamespace = QStringLiteral("urn:x-cast:com.google.cast.tp.connection");
inline const QString HeartbeatNamespace = QStringLiteral("urn:x-cast:com.google.cast.tp.heartbeat");
inline const QString ReceiverNamespace = QStringLiteral("urn:x-cast:com.google.cast.receiver");
inline const QString MediaNamespace = QStringLiteral("urn:x-cast:com.google.cast.media");

// One message on the Cast connection. On the wire it is a small protobuf
// (CastMessage from cast_channel.proto) with a text payload, sent after its length.
struct Message {
    QString source;
    QString destination;
    QString nameSpace;
    QString payload; // JSON

    bool operator==(const Message &other) const
    {
        return source == other.source && destination == other.destination && nameSpace == other.nameSpace && payload == other.payload;
    }
};

// The message with its 4 byte length in front, ready to send.
QByteArray encode(const Message &message);

// Takes complete messages off the front of buffer. Returns nothing while a message is
// still incomplete; sets error when the data makes no sense.
std::optional<Message> takeMessage(QByteArray &buffer, bool *error = nullptr);

// A Cast device as it describes itself over mDNS.
struct DeviceInfo {
    QString name; // the name the owner gave it, like Living Room TV
    QString model; // like Chromecast or Google TV Streamer
    QString id;
    QString address;
    quint16 port = DefaultPort;
};

// The mDNS question that asks every Cast device on the network to answer.
QByteArray mdnsQuery();

// Reads a Cast device out of an mDNS answer. sender is where it came from, used when the
// answer does not carry an address.
std::optional<DeviceInfo> parseMdnsAnswer(const QByteArray &packet, const QString &sender);

} // namespace Cast
