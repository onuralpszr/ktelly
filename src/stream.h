// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantList>

#include <atomic>
#include <memory>

#include "tsscanner.h"

#include <gst/app/gstappsink.h>
#include <gst/gst.h>

class QTcpSocket;

struct StreamOptions {
    int pipewireFd = -1; // -1 means a test pattern with a clock
    uint pipewireNode = 0;
    int width = 1920;
    int height = 1080;
    int fps = 30;
    // Many TVs wait for a fixed amount of data before they play, so a higher bitrate also
    // shortens the delay.
    int bitrate = 8000; // kbit/s
    bool audio = true;
    // Serve HLS (a playlist of short segments) instead of one endless MPEG-TS stream.
    // Cast devices need this; it adds a few seconds of delay.
    bool hls = false;
    // The GStreamer element of the H.264 encoder to try first; empty picks the fastest.
    QString encoder;
    // Converts this video or music file instead of the screen, for screens that cannot
    // play it as it is. It plays at normal speed, from the start, without skipping.
    QString file;
    bool fileHasVideo = true;
    qint64 fileDurationMs = 0;
    // Subtitles in UTF-8 SRT to draw into the picture of the file.
    QString subtitleFile;
    // Miracast: send MPEG-TS over RTP to this address and port instead of serving HTTP.
    QString rtpHost;
    quint16 rtpPort = 0;
    // Ask the encoder for H.264 Constrained Baseline, the one profile every Miracast TV decodes.
    bool baseline = false;
};

// Encodes the screen to MPEG-TS and serves it over HTTP for the screen to play.
// Each viewer starts on a fresh keyframe so it can show a picture right away.
// In HLS mode it serves screen.m3u8 and its segments instead.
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
        return m_options.hls ? (m_hlsWatching ? 1 : 0) : int(m_viewers.size());
    }
    // The path a screen should open: /screen.ts, or /screen.m3u8 in HLS mode.
    QString path() const;

    // The H.264 encoders installed, fastest first, each as {id, name, hardware}.
    static QVariantList encoders();
    // The encoder in use, once started.
    QString encoder() const
    {
        return m_candidates.value(m_candidate);
    }

    static QString pipewireSerial(int fd, uint node);
    static QString localAddressFor(const QString &remote);

Q_SIGNALS:
    void viewerOpened(const QString &address);
    void viewerClosed();
    void failed(const QString &error);
    // HLS mode: the playlist has enough video for a player to start.
    void mediaReady();
    // File mode: all of the file was sent.
    void finished();

private:
    struct Viewer {
        QTcpSocket *socket = nullptr;
        bool ready = false; // false while it waits for a keyframe
        QByteArray pending; // video not handed to the socket yet
        QElapsedTimer sinceDrained; // since everything pending was handed over
    };
    void flush(Viewer &v);
    void slowDown();
    void setBitrate(int kbps);

    static GstFlowReturn onSample(GstAppSink *sink, gpointer self);
    static gboolean onBus(GstBus *bus, GstMessage *msg, gpointer self);
    bool launch(QString *error);
    void teardown();
    void onPipelineError(const QString &text, bool fromEncoder);
    void onData(const QByteArray &data);
    void onConnection();
    void onRequest(QTcpSocket *socket);
    void dropViewer(QTcpSocket *socket);
    void serveFile(QTcpSocket *socket, const QByteArray &head);
    void checkPlaylist();
    QByteArray masterPlaylist() const;

    StreamOptions m_options;
    GstElement *m_pipeline = nullptr;
    guint m_busWatch = 0;
    QTcpServer m_server;
    QList<Viewer> m_viewers;
    TsScanner m_scanner;

    // HLS mode
    std::unique_ptr<QTemporaryDir> m_hlsDir;
    QTimer m_playlistCheck;
    QTimer m_hlsIdle;
    bool m_hlsWatching = false;
    QString m_videoCodec;
    QStringList m_candidates; // encoders to try, in order
    int m_candidate = 0;
    std::atomic_bool m_encoderWorks = false;
    bool m_encoderFailed = false; // the last launch failed because of the encoder
    GstPad *m_encoderPad = nullptr; // watched for the first encoded frame
    gulong m_encoderProbe = 0;
    bool m_hasAudio = false;
    int m_bitrate = 0; // what the encoder makes now, lower than asked on a slow network
    QElapsedTimer m_sinceSlowdown;
};
