// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QVariantMap>

// A screen we can play to over the home network: a DLNA media renderer or a Google Cast device.
struct Device {
    QString name;
    QString address;
    QString location; // UPnP description URL
    QString control; // AVTransport control URL
    QString model;
    QString icon;

    // Google Cast devices have a cast://address:port location; the rest are DLNA renderers.
    bool isCast() const
    {
        return location.startsWith(QLatin1String("cast://"));
    }

    QVariantMap toMap() const;
    static Device fromMap(const QVariantMap &m);
};

// Reads the name, model and AVTransport control URL out of a UPnP device description.
// Returns false when the device cannot play video we send it.
bool parseDeviceDescription(const QByteArray &xml, const QUrl &base, Device &dev);

// Finds DLNA media renderers with SSDP and Google Cast devices with mDNS.
class Discovery : public QObject
{
    Q_OBJECT
public:
    explicit Discovery(QObject *parent = nullptr);

    // Search the whole network for a while. found() fires for each device that answers.
    void search(int seconds);
    bool searching() const
    {
        return m_timer.isActive();
    }

    // Look up one device typed in by IP. Ends with lookupDone().
    void lookup(const QString &ip);

    // Fetch and read a description URL. Ends with described().
    void describe(const QString &location, const QString &address);

Q_SIGNALS:
    void found(const Device &device);
    void searchingChanged();
    void lookupDone(bool ok, const Device &device, const QString &ip);

private:
    void sendQuery(const QHostAddress &to);
    void sendQuery(const QHostAddress &to, const QByteArray &target);
    void readReplies();
    void readCastAnswer(const QByteArray &data, const QString &ip);
    void probePorts(const QString &ip, int index);

    QUdpSocket m_socket;
    QTimer m_timer;
    QTimer m_resend;
    QNetworkAccessManager m_net;
    QSet<QString> m_seen;
    QSet<QString> m_seenOther; // debug output only
    QString m_lookupIp;
    QTimer m_lookupTimer;
};
