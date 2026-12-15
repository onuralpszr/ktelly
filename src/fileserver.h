// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTcpServer>

#include <optional>

class QFile;
class QTcpSocket;

// Serves one video or music file over HTTP for a screen to play, with byte ranges so the
// screen can skip around, and its subtitles next to it.
class FileServer : public QObject
{
    Q_OBJECT
public:
    explicit FileServer(QObject *parent = nullptr);
    ~FileServer() override;

    // Serve path as mime type. features is the DLNA contentFeatures header value.
    bool start(const QString &path, const QString &mime, const QByteArray &features, QString *error);
    void stop();
    // The MIME type to send, when the screen knows the file by another name.
    void setMime(const QString &mime)
    {
        m_mime = mime;
    }

    // Subtitles served as /subtitles.srt and /subtitles.vtt. Set before the screen asks.
    void setSubtitles(const QString &srt, const QString &vtt);
    bool hasSubtitles() const
    {
        return !m_srt.isEmpty();
    }
    // Where screens reach this server, like http://192.168.1.27:47800. Needed for the header
    // that points Samsung TVs to the subtitles.
    void setBase(const QString &base)
    {
        m_base = base;
    }

    quint16 port() const
    {
        return m_server.serverPort();
    }
    // The path of the file, like /media.mkv.
    QString path() const
    {
        return m_path;
    }
    QString subtitlePath(bool vtt) const
    {
        return vtt ? QStringLiteral("/subtitles.vtt") : QStringLiteral("/subtitles.srt");
    }

    struct Range {
        qint64 first;
        qint64 last;
    };
    // The byte range a Range header asks for in a file of size bytes. Nothing when the header
    // is empty; first > last when it asks for something that is not in the file.
    static std::optional<Range> parseRange(const QByteArray &header, qint64 size);

Q_SIGNALS:
    // A screen started reading the file. Screens open many connections while they skip around.
    void viewerOpened(const QString &address);

private:
    struct Transfer {
        QFile *file = nullptr;
        qint64 left = 0;
    };

    void onConnection();
    void onRequest(QTcpSocket *socket);
    void refill(QTcpSocket *socket);
    void drop(QTcpSocket *socket);

    QTcpServer m_server;
    QString m_file;
    QString m_path;
    QString m_mime;
    QByteArray m_features;
    QByteArray m_srt;
    QByteArray m_vtt;
    QString m_base;
    qint64 m_size = 0;
    QHash<QTcpSocket *, Transfer> m_transfers;
    bool m_seen = false;
};
