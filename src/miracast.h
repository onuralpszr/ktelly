// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTcpServer>
#include <QTimer>

class QTcpSocket;

// What the TV and we agreed on in the RTSP exchange.
struct MiracastFormat {
    int width = 1920;
    int height = 1080;
    int fps = 30;
    bool audio = false; // AAC 48 kHz stereo
};

// The parts of an RTSP exchange with a Miracast TV that can be tested without one.
namespace Wfd
{
// Picks the picture size and sound from the TV's wfd_video_formats and wfd_audio_codecs.
MiracastFormat pickFormat(const QString &videoFormats, const QString &audioCodecs);
// The wfd_video_formats line we send back for a chosen format.
QString videoFormatsFor(const MiracastFormat &format, const QString &videoFormats);
// Reads "name: value" lines of a text/parameters body.
QHash<QString, QString> parameters(const QByteArray &body);
// The RTP port from a wfd_client_rtp_ports value like "RTP/AVP/UDP;unicast 1028 0 mode=play".
quint16 rtpPort(const QString &clientPorts);
}

// Shares the screen to one Miracast TV. Joins it over Wi-Fi Direct through NetworkManager
// with a connection that is not saved, waits for the TV on the RTSP port, agrees on a format
// and then asks for the video with play().
class MiracastSession : public QObject
{
    Q_OBJECT
public:
    MiracastSession(const QString &p2pDevice, const QString &peerPath, QObject *parent = nullptr);
    ~MiracastSession() override;

    void start();
    // Asks the TV to stop and leaves the Wi-Fi Direct group.
    void stop();

Q_SIGNALS:
    // Waiting for the TV, for example for someone to allow it there.
    void status(const QString &text);
    // Send the video as MPEG-TS over RTP to host:port.
    void play(const QString &host, quint16 port, const MiracastFormat &format);
    void failed(const QString &error);
    void ended();

private Q_SLOTS:
    void onConnectionState(uint state, uint reason);
    void onDeviceState(uint state, uint oldState, uint reason);

private:
    enum class Step {
        Options, // M1
        Parameters, // M3
        Format, // M4
        Trigger, // M5
        Other,
    };
    void onTvConnected();
    void onReadyRead();
    void handle(const QByteArray &firstLine, const QHash<QByteArray, QByteArray> &headers, const QByteArray &body);
    void onReply(Step step, const QByteArray &status, const QByteArray &body);
    void request(const QByteArray &method, Step step, const QByteArray &body = {});
    void reply(const QByteArray &cseq, const QByteArray &extraHeaders = {});
    void leaveGroup();
    void finish(const QString &error);
    // Writes a step of the session to the log, with the time since it started.
    void reached(const QString &stage);
    void logSetup();
    void logGroup();

    QString m_device;
    QString m_peer;
    QString m_active; // NetworkManager active connection
    QTcpServer m_server;
    QPointer<QTcpSocket> m_tv;
    QByteArray m_buffer;
    int m_cseq = 0;
    QHash<int, Step> m_pending;
    QString m_clientPorts;
    QString m_videoFormats;
    MiracastFormat m_format;
    QByteArray m_session;
    QTimer m_keepAlive;
    QTimer m_timeout;
    bool m_playing = false;
    bool m_done = false;
    QElapsedTimer m_clock;
    QString m_stage;
};
