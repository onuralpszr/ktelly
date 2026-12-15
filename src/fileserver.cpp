// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fileserver.h"
#include "logging.h"
#include "ports.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTcpSocket>

#include <KLocalizedString>

namespace
{

// Read the file in pieces this big, and keep about this much waiting on each connection.
constexpr qint64 CHUNK = 256 * 1024;
constexpr qint64 AHEAD = 1024 * 1024;

QByteArray header(const QByteArray &head, const QByteArray &name)
{
    for (const QByteArray &line : head.split('\n')) {
        const int colon = line.indexOf(':');
        if (colon > 0 && line.left(colon).trimmed().compare(name, Qt::CaseInsensitive) == 0)
            return line.mid(colon + 1).trimmed();
    }
    return {};
}

} // namespace

FileServer::FileServer(QObject *parent)
    : QObject(parent)
{
    connect(&m_server, &QTcpServer::newConnection, this, &FileServer::onConnection);
}

FileServer::~FileServer()
{
    stop();
}

bool FileServer::start(const QString &path, const QString &mime, const QByteArray &features, QString *error)
{
    QFile probe(path);
    if (!probe.open(QIODevice::ReadOnly)) {
        if (error)
            *error = probe.errorString();
        return false;
    }
    m_file = path;
    m_size = probe.size();
    m_mime = mime;
    m_features = features;
    // TVs guess from the end of the address too, so keep the extension.
    const QString ext = QFileInfo(path).suffix().toLower().remove(QRegularExpression(QStringLiteral("[^a-z0-9]")));
    m_path = QStringLiteral("/media") + (ext.isEmpty() ? QString() : QLatin1Char('.') + ext);

    if (!m_server.listen(QHostAddress::AnyIPv4, Ports::Stream)) {
        qCWarning(KTELLY_STREAM) << "port" << Ports::Stream << "is busy, using a random port that a firewall may block";
        if (!m_server.listen(QHostAddress::AnyIPv4, 0)) {
            if (error)
                *error = m_server.errorString();
            return false;
        }
    }
    return true;
}

void FileServer::stop()
{
    m_server.close();
    const auto sockets = m_transfers.keys();
    for (QTcpSocket *s : sockets)
        drop(s);
}

void FileServer::setSubtitles(const QString &srt, const QString &vtt)
{
    // Samsung TVs read SRT without a byte order mark in the wrong code page.
    m_srt = srt.isEmpty() ? QByteArray() : QByteArray("\xef\xbb\xbf") + srt.toUtf8();
    m_vtt = vtt.toUtf8();
}

std::optional<FileServer::Range> FileServer::parseRange(const QByteArray &value, qint64 size)
{
    if (value.isEmpty())
        return std::nullopt;
    static const QRegularExpression re(QStringLiteral(R"(^bytes\s*=\s*(\d*)\s*-\s*(\d*)\s*(?:,.*)?$)"));
    const auto m = re.match(QString::fromLatin1(value));
    if (!m.hasMatch() || (m.captured(1).isEmpty() && m.captured(2).isEmpty()))
        return std::nullopt; // not something we understand: send the whole file
    Range r{};
    if (m.captured(1).isEmpty()) {
        // bytes=-500: the last 500 bytes
        r.first = std::max<qint64>(0, size - m.captured(2).toLongLong());
        r.last = size - 1;
    } else {
        r.first = m.captured(1).toLongLong();
        r.last = m.captured(2).isEmpty() ? size - 1 : std::min(m.captured(2).toLongLong(), size - 1);
    }
    return r;
}

void FileServer::onConnection()
{
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        socket->setParent(this);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
            onRequest(socket);
        });
        connect(socket, &QTcpSocket::bytesWritten, this, [this, socket] {
            refill(socket);
        });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            drop(socket);
        });
    }
}

void FileServer::onRequest(QTcpSocket *socket)
{
    if (m_transfers.contains(socket)) {
        socket->readAll(); // one request per connection
        return;
    }
    QByteArray head = socket->property("head").toByteArray() + socket->readAll();
    if (!head.contains("\r\n\r\n")) {
        if (head.size() > 16384)
            socket->abort();
        else
            socket->setProperty("head", head);
        return;
    }
    socket->setProperty("head", QByteArray());
    qCDebug(KTELLY_STREAM).noquote() << "request from" << socket->peerAddress().toString() << "\n" << head.trimmed();

    const QList<QByteArray> requestLine = head.left(head.indexOf('\r')).split(' ');
    const QByteArray method = requestLine.value(0);
    const QByteArray target = requestLine.value(1).split('?').first();
    // Cast devices fetch the subtitles from a web page, which needs these.
    const QByteArray cors = "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Headers: *\r\n";

    auto finish = [socket](const QByteArray &reply) {
        socket->write(reply);
        socket->disconnectFromHost();
    };

    if (method == "OPTIONS") {
        finish("HTTP/1.1 204 No Content\r\n" + cors + "Access-Control-Allow-Methods: GET, HEAD, OPTIONS\r\nConnection: close\r\n\r\n");
        return;
    }
    if (method != "GET" && method != "HEAD") {
        finish("HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        return;
    }

    if (target == subtitlePath(false).toLatin1() || target == subtitlePath(true).toLatin1()) {
        const bool vtt = target.endsWith(".vtt");
        const QByteArray body = vtt ? m_vtt : m_srt;
        if (body.isEmpty()) {
            finish("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n" + cors + "Connection: close\r\n\r\n");
            return;
        }
        QByteArray reply = "HTTP/1.1 200 OK\r\nContent-Type: " + QByteArray(vtt ? "text/vtt" : "text/srt")
            + "; charset=utf-8\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n" + cors + "Connection: close\r\n\r\n";
        if (method == "GET")
            reply += body;
        finish(reply);
        return;
    }

    if (target != m_path.toLatin1()) {
        finish("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n" + cors + "Connection: close\r\n\r\n");
        return;
    }

    const auto range = parseRange(header(head, "Range"), m_size);
    if (range && (range->first > range->last || range->first >= m_size)) {
        finish("HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */" + QByteArray::number(m_size) + "\r\nContent-Length: 0\r\n" + cors
               + "Connection: close\r\n\r\n");
        return;
    }
    const qint64 first = range ? range->first : 0;
    const qint64 last = range ? range->last : m_size - 1;

    QByteArray reply = range ? QByteArray("HTTP/1.1 206 Partial Content\r\n") : QByteArray("HTTP/1.1 200 OK\r\n");
    reply += "Content-Type: " + m_mime.toLatin1() + "\r\nContent-Length: " + QByteArray::number(last - first + 1) + "\r\nAccept-Ranges: bytes\r\n";
    if (range)
        reply += "Content-Range: bytes " + QByteArray::number(first) + '-' + QByteArray::number(last) + '/' + QByteArray::number(m_size) + "\r\n";
    reply += "transferMode.dlna.org: Streaming\r\ncontentFeatures.dlna.org: " + m_features + "\r\n";
    // Samsung TVs ask for their subtitles with this header and load the address they get back.
    if (!m_srt.isEmpty() && !m_base.isEmpty())
        reply += "CaptionInfo.sec: " + (m_base + subtitlePath(false)).toLatin1() + "\r\n";
    reply += cors + "Connection: close\r\n\r\n";
    socket->write(reply);
    if (method == "HEAD" || last < first) {
        socket->disconnectFromHost();
        return;
    }

    auto *file = new QFile(m_file, socket);
    if (!file->open(QIODevice::ReadOnly) || !file->seek(first)) {
        qCWarning(KTELLY_STREAM) << "could not read" << m_file << file->errorString();
        socket->abort();
        return;
    }
    m_transfers.insert(socket, {file, last - first + 1});
    qCDebug(KTELLY_STREAM) << "sending bytes" << first << "to" << last << "of" << m_size << "to" << socket->peerAddress().toString();
    if (!m_seen) {
        m_seen = true;
        qCInfo(KTELLY_STREAM) << "viewer opened the file:" << socket->peerAddress().toString();
    }
    Q_EMIT viewerOpened(socket->peerAddress().toString());
    refill(socket);
}

void FileServer::refill(QTcpSocket *socket)
{
    auto it = m_transfers.find(socket);
    if (it == m_transfers.end())
        return;
    while (it->left > 0 && socket->bytesToWrite() < AHEAD) {
        const QByteArray chunk = it->file->read(std::min(CHUNK, it->left));
        if (chunk.isEmpty()) {
            qCWarning(KTELLY_STREAM) << "the file ended early or could not be read:" << it->file->errorString();
            socket->abort();
            return;
        }
        it->left -= chunk.size();
        socket->write(chunk);
    }
    if (it->left == 0) {
        m_transfers.erase(it);
        socket->disconnectFromHost();
    }
}

void FileServer::drop(QTcpSocket *socket)
{
    m_transfers.remove(socket);
    socket->disconnect(this);
    socket->abort();
    socket->deleteLater();
}
