// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "renderer.h"
#include "ktelly-version.h"
#include "logging.h"

#include <QElapsedTimer>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSet>
#include <QSysInfo>
#include <QUrl>
#include <QXmlStreamReader>

namespace
{

// Samsung TVs show the name after SEC_HHP_ when they ask whether to allow a device, and
// "Device 1" without it. Other TVs ignore it. The computer's hostname tells people which one it is.
QByteArray userAgent()
{
    static const QByteArray agent = [] {
        QString host = QSysInfo::machineHostName().section(QLatin1Char('.'), 0, 0);
        host.remove(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")));
        if (host.isEmpty() || host == QLatin1String("localhost"))
            host = QStringLiteral("Ktelly");
        return QStringLiteral("Linux/%1 UPnP/1.0 DLNADOC/1.50 SEC_HHP_%2/1.0 Ktelly/%3")
            .arg(QSysInfo::kernelVersion().section(QLatin1Char('-'), 0, 0), host, QStringLiteral(KTELLY_VERSION_STRING))
            .toUtf8();
    }();
    return agent;
}

const QString AVT = QStringLiteral("urn:schemas-upnp-org:service:AVTransport:1");

// Most screens answer within a second. Some, like LG TVs, hold back the answer to Play
// until they have buffered some video, which can take many seconds.
constexpr int COMMAND_TIMEOUT_MS = 8000;
constexpr int PLAY_TIMEOUT_MS = 30000;

// Pull a readable reason out of a SOAP fault, if there is one.
QString faultText(const QByteArray &body)
{
    QXmlStreamReader r(body);
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement() && r.name() == QLatin1String("errorDescription"))
            return r.readElementText();
    }
    return {};
}

} // namespace

namespace
{

const QString CM = QStringLiteral("urn:schemas-upnp-org:service:ConnectionManager:1");

// How often to ask a TV where it is in a file.
constexpr int POLL_MS = 2000;
// This many unanswered questions in a row means the TV went away.
constexpr int POLL_FAILURES = 4;
// A TV that says it is stopped this many times in a row without ever playing gave up.
constexpr int STOPPED_POLLS = 15;

QString xmlValue(const QByteArray &body, const QString &name)
{
    QXmlStreamReader r(body);
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement() && r.name() == name)
            return r.readElementText();
    }
    return {};
}

} // namespace

// A live stream: no seeking, no known length, streaming transfer mode.
const char *Renderer::features()
{
    return "DLNA.ORG_OP=00;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000";
}

// A file: the screen may ask for any byte range, to skip around.
const char *Renderer::fileFeatures()
{
    return "DLNA.ORG_OP=01;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000";
}

Renderer::Renderer(const QString &controlUrl, QObject *parent)
    : Player(parent)
    , m_control(controlUrl)
{
    m_poll.setInterval(POLL_MS);
    connect(&m_poll, &QTimer::timeout, this, &Renderer::poll);
}

QString Renderer::clock(qint64 ms)
{
    const qint64 s = std::max<qint64>(0, ms) / 1000;
    return QStringLiteral("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
}

qint64 Renderer::parseClock(const QString &text)
{
    // H+:MM:SS[.F+], where TVs that do not know say NOT_IMPLEMENTED.
    static const QRegularExpression re(QStringLiteral(R"(^\s*(\d+):(\d{1,2}):(\d{1,2})(?:\.(\d+))?)"));
    const auto m = re.match(text);
    if (!m.hasMatch())
        return 0;
    const qint64 ms = m.captured(4).isEmpty() ? 0 : m.captured(4).left(3).leftJustified(3, QLatin1Char('0')).toLongLong();
    return ((m.captured(1).toLongLong() * 60 + m.captured(2).toLongLong()) * 60 + m.captured(3).toLongLong()) * 1000 + ms;
}

QString Renderer::pickMime(const QStringList &candidates, const QString &sinkProtocols)
{
    QSet<QString> known;
    for (const QString &protocol : sinkProtocols.split(QLatin1Char(','), Qt::SkipEmptyParts))
        known.insert(protocol.section(QLatin1Char(':'), 2, 2).trimmed().toLower());
    for (const QString &mime : candidates) {
        if (known.contains(mime.toLower()))
            return mime;
    }
    return candidates.value(0, QStringLiteral("video/mpeg"));
}

QString Renderer::metadata(const Media &media, const QString &mime)
{
    const QString cls = media.video ? QStringLiteral("object.item.videoItem") : QStringLiteral("object.item.audioItem.musicTrack");
    QString res;
    QString extra;
    if (media.live) {
        res = QStringLiteral("<res protocolInfo=\"http-get:*:%1:%2\">%3</res>").arg(mime, QLatin1String(features()), media.url.toHtmlEscaped());
    } else {
        QString attrs;
        if (media.size >= 0)
            attrs += QStringLiteral(" size=\"%1\"").arg(media.size);
        if (media.durationMs > 0)
            attrs += QStringLiteral(" duration=\"%1.000\"").arg(clock(media.durationMs));
        const QString srt = media.srtUrl.toHtmlEscaped();
        // TVs look for subtitles in different places; this covers Samsung, LG and most others.
        if (!srt.isEmpty()) {
            attrs += QStringLiteral(" pv:subtitleFileUri=\"%1\" pv:subtitleFileType=\"srt\"").arg(srt);
            extra = QStringLiteral(
                        "<res protocolInfo=\"http-get:*:text/srt:*\">%1</res>"
                        "<sec:CaptionInfoEx sec:type=\"srt\">%1</sec:CaptionInfoEx>"
                        "<sec:CaptionInfo sec:type=\"srt\">%1</sec:CaptionInfo>")
                        .arg(srt);
        }
        res = QStringLiteral("<res protocolInfo=\"http-get:*:%1:%2\"%3>%4</res>").arg(mime, QLatin1String(fileFeatures()), attrs, media.url.toHtmlEscaped());
    }
    return QStringLiteral(
               "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
               "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\"%1>"
               "<item id=\"ktelly\" parentID=\"0\" restricted=\"1\"><dc:title>%2</dc:title>"
               "<upnp:class>%3</upnp:class>%4%5</item></DIDL-Lite>")
        .arg(media.live ? QString() : QStringLiteral(" xmlns:sec=\"http://www.sec.co.kr/\" xmlns:pv=\"http://www.pv.com/pvns/\""),
             media.title.toHtmlEscaped(),
             cls,
             res,
             extra);
}

void Renderer::call(const QString &action, const QString &args, Reply next, bool quiet)
{
    callService(m_control, AVT, action, QStringLiteral("<InstanceID>0</InstanceID>") + args, std::move(next), quiet);
}

void Renderer::callService(const QString &url, const QString &service, const QString &action, const QString &args, Reply next, bool quiet)
{
    const QString body = QStringLiteral(
                             "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
                             "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
                             "<s:Body><u:%1 xmlns:u=\"%2\">%3</u:%1></s:Body></s:Envelope>")
                             .arg(action, service, args);

    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(action == QLatin1String("Play") ? PLAY_TIMEOUT_MS : COMMAND_TIMEOUT_MS);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("text/xml; charset=\"utf-8\""));
    req.setRawHeader("SOAPACTION", QStringLiteral("\"%1#%2\"").arg(service, action).toUtf8());
    req.setRawHeader("User-Agent", userAgent());
    if (!quiet)
        qCDebug(KTELLY_RENDERER).noquote() << "sending" << action << "to" << url << "\n" << body;
    QElapsedTimer clock;
    clock.start();
    QNetworkReply *reply = m_net.post(req, body.toUtf8());
    connect(reply, &QNetworkReply::finished, this, [reply, action, next, clock, quiet] {
        reply->deleteLater();
        // A reply that timed out is already closed and has nothing to read.
        const QByteArray answer = reply->isOpen() ? reply->readAll() : QByteArray();
        if (!quiet || reply->error() != QNetworkReply::NoError)
            qCDebug(KTELLY_RENDERER).noquote() << action << "answered after" << clock.elapsed() << "ms with HTTP"
                                               << reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
                                               << (reply->error() == QNetworkReply::NoError ? QString() : reply->errorString()) << "\n"
                                               << answer;
        if (reply->error() == QNetworkReply::NoError) {
            next(true, {}, answer);
            return;
        }
        QString why = faultText(answer);
        if (why.isEmpty())
            why = reply->errorString();
        next(false, QStringLiteral("%1 failed: %2").arg(action, why), answer);
    });
}

void Renderer::play(const Media &media)
{
    m_media = media;
    m_duration = media.durationMs;
    if (media.live || media.mimeTypes.size() < 2 || !m_control.contains(QLatin1String("AVTransport"))) {
        start(media.mimeTypes.value(0, QStringLiteral("video/mpeg")));
        return;
    }
    // Some formats go by more than one name. Ask the TV which one it knows.
    QString cm = m_control;
    cm.replace(QLatin1String("AVTransport"), QLatin1String("ConnectionManager"));
    callService(
        cm,
        CM,
        QStringLiteral("GetProtocolInfo"),
        {},
        [this](bool ok, const QString &, const QByteArray &answer) {
            const QString mime = pickMime(m_media.mimeTypes, ok ? xmlValue(answer, QStringLiteral("Sink")) : QString());
            qCDebug(KTELLY_RENDERER) << "telling the TV the file is" << mime;
            start(mime);
        },
        true);
}

void Renderer::start(const QString &mime)
{
    Q_EMIT mimeChosen(mime);
    const QString meta = metadata(m_media, mime);
    const QString setArgs =
        QStringLiteral("<CurrentURI>%1</CurrentURI><CurrentURIMetaData>%2</CurrentURIMetaData>").arg(m_media.url.toHtmlEscaped(), meta.toHtmlEscaped());

    // Stop first and ignore its answer: a screen that plays nothing may refuse it.
    call(QStringLiteral("Stop"), {}, [this, setArgs](bool, const QString &, const QByteArray &) {
        call(QStringLiteral("SetAVTransportURI"), setArgs, [this](bool ok, const QString &err, const QByteArray &) {
            if (!ok) {
                Q_EMIT done(false, err);
                return;
            }
            call(QStringLiteral("Play"), QStringLiteral("<Speed>1</Speed>"), [this](bool ok, const QString &err, const QByteArray &) {
                if (ok && !m_media.live && !m_stopped)
                    m_poll.start();
                Q_EMIT done(ok, err);
            });
        });
    });
}

void Renderer::stop()
{
    m_stopped = true;
    m_poll.stop();
    call(QStringLiteral("Stop"), {}, [](bool, const QString &, const QByteArray &) { });
}

void Renderer::setPaused(bool paused)
{
    if (m_media.live)
        return;
    call(paused ? QStringLiteral("Pause") : QStringLiteral("Play"),
         paused ? QString() : QStringLiteral("<Speed>1</Speed>"),
         [this](bool, const QString &, const QByteArray &) {
             poll();
         });
}

void Renderer::seek(qint64 positionMs)
{
    if (m_media.live)
        return;
    call(QStringLiteral("Seek"),
         QStringLiteral("<Unit>REL_TIME</Unit><Target>%1</Target>").arg(clock(positionMs)),
         [this](bool, const QString &, const QByteArray &) {
             poll();
         });
}

void Renderer::poll()
{
    if (m_stopped)
        return;
    call(
        QStringLiteral("GetTransportInfo"),
        {},
        [this](bool ok, const QString &, const QByteArray &answer) {
            if (m_stopped)
                return;
            if (!ok) {
                if (++m_pollFailures >= POLL_FAILURES) {
                    qCWarning(KTELLY_RENDERER) << "the TV stopped answering";
                    m_stopped = true;
                    m_poll.stop();
                    Q_EMIT ended();
                }
                return;
            }
            m_pollFailures = 0;
            const QString state = xmlValue(answer, QStringLiteral("CurrentTransportState"));
            const bool stopped = state == QLatin1String("STOPPED") || state == QLatin1String("NO_MEDIA_PRESENT");
            if (state == QLatin1String("PLAYING") || state == QLatin1String("PAUSED_PLAYBACK")) {
                m_seenPlaying = true;
            } else if (stopped && (m_seenPlaying || ++m_stoppedPolls >= STOPPED_POLLS)) {
                // Stopped after playing, or it never started at all.
                qCInfo(KTELLY_RENDERER) << "the TV stopped playing the file:" << state;
                m_stopped = true;
                m_poll.stop();
                Q_EMIT ended();
                return;
            }
            const bool paused = state == QLatin1String("PAUSED_PLAYBACK");
            call(
                QStringLiteral("GetPositionInfo"),
                {},
                [this, paused](bool ok, const QString &, const QByteArray &answer) {
                    if (!ok || m_stopped)
                        return;
                    const qint64 duration = parseClock(xmlValue(answer, QStringLiteral("TrackDuration")));
                    if (duration > 0)
                        m_duration = duration;
                    Q_EMIT progress(parseClock(xmlValue(answer, QStringLiteral("RelTime"))), m_duration, paused);
                },
                true);
        },
        true);
}
