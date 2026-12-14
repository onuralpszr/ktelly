// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QTcpServer>

#include <gst/app/gstappsink.h>
#include <gst/gst.h>

class QTcpSocket;

struct StreamOptions {
    int pipewireFd = -1; // -1 means a test pattern with a clock
    uint pipewireNode = 0;
    int width = 1920;
    int height = 1080;
    int fps = 30;
    int bitrate = 6000; // kbit/s
    bool audio = true;
};

// Encodes the screen to MPEG-TS and serves it over HTTP for the screen to play.
// Each viewer starts on a fresh keyframe so it can show a picture right away.
class Stream : public QObject
{
    Q_OBJECT
public:
    explicit Stream(const StreamOptions &options, QObject *parent = nullptr);
    ~Stream() override;

    bool start(QString *error);
    void stop();
    quint16 port() const
    {
        return m_server.serverPort();
    }
    int viewerCount() const
    {
        return int(m_viewers.size());
    }

    static QString pipewireSerial(int fd, uint node);
    static QString localAddressFor(const QString &remote);

Q_SIGNALS:
    void viewerOpened(const QString &address);
    void viewerClosed();
    void failed(const QString &error);

private:
    struct Viewer {
        QTcpSocket *socket = nullptr;
        bool ready = false; // false while it waits for a keyframe
    };

    static GstFlowReturn onSample(GstAppSink *sink, gpointer self);
    static gboolean onBus(GstBus *bus, GstMessage *msg, gpointer self);
    void onData(const QByteArray &data);
    int scan(const QByteArray &data);
    void onConnection();
    void onRequest(QTcpSocket *socket);
    void dropViewer(QTcpSocket *socket);

    StreamOptions m_options;
    GstElement *m_pipeline = nullptr;
    guint m_busWatch = 0;
    QTcpServer m_server;
    QList<Viewer> m_viewers;
    QByteArray m_pat, m_pmt;
    int m_pmtPid = -1;
};
