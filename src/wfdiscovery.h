// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QDBusContext>
#include <QDBusObjectPath>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QVariantMap>

#include <optional>

// What a Miracast (Wi-Fi Display) device says about itself in the WFD Device Information
// subelement of its Wi-Fi Direct probe and beacon frames.
struct WfdDeviceInfo {
    enum Type {
        Source = 0,
        PrimarySink = 1,
        SecondarySink = 2,
        DualRole = 3, // can be a source or a primary sink
    };

    Type type = Source;
    bool available = false; // ready to start a session right now
    bool hdcp = false; // supports HDCP 2.x content protection
    bool prefersTdls = false; // wants TDLS instead of a Wi-Fi Direct group
    bool noAudio = false; // a primary sink that cannot play audio
    quint16 rtspPort = 7236;
    quint16 maxThroughput = 0; // Mbit/s

    // Whether we could show our screen on it.
    bool isSink() const
    {
        return type == PrimarySink || type == DualRole;
    }

    QString typeName() const;
};

// Reads the WFD subelements NetworkManager hands out for a peer (WfdIEs), or a whole
// vendor specific WFD information element. Returns nothing when there is no valid
// Device Information subelement.
std::optional<WfdDeviceInfo> parseWfdIes(const QByteArray &ies);

// A Wi-Fi Direct peer that speaks Miracast.
struct MiracastPeer {
    QString path; // NetworkManager D-Bus object
    QString name;
    QString hwAddress;
    QString model;
    int strength = 0; // percent
    WfdDeviceInfo info;
};

// Finds Miracast TVs over Wi-Fi Direct through NetworkManager. The home Wi-Fi connection
// stays up, as long as the card can run a P2P device next to it.
class WifiDirectDiscovery : public QObject, protected QDBusContext
{
    Q_OBJECT
public:
    explicit WifiDirectDiscovery(QObject *parent = nullptr);
    ~WifiDirectDiscovery() override;

    // The NetworkManager object path of the first Wi-Fi Direct device, or empty when there is none.
    static QString findP2pDevice();

    // Whether a Wi-Fi Direct device was found.
    bool isAvailable() const
    {
        return !m_device.isEmpty();
    }

    // The Wi-Fi Direct device in use.
    QString device() const
    {
        return m_device;
    }

    // Look for peers for a while. found() fires for each Miracast sink, and again when it changes.
    void search(int seconds);
    void stop();

Q_SIGNALS:
    void found(const MiracastPeer &peer);
    void lost(const QString &path);

private Q_SLOTS:
    void onPeerAdded(const QDBusObjectPath &path);
    void onPeerRemoved(const QDBusObjectPath &path);
    void onPeerChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);

private:
    void startFind();
    // Listens to the peers of m_device coming and going, or stops listening.
    void watchDevice(bool on);
    void readPeer(const QString &path);

    QString m_device;
    QTimer m_timer;
    QTimer m_restart;
    QSet<QString> m_watched;
    QHash<QString, QByteArray> m_lastIes;
};
