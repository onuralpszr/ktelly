// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "renderer.h"
#include "ktelly-version.h"
#include "logging.h"

#include <QElapsedTimer>
#include <QNetworkReply>
#include <QRegularExpression>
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

const char *Renderer::mime()
{
    return "video/mpeg";
}

// A live stream: no seeking, no known length, streaming transfer mode.
const char *Renderer::features()
{
    return "DLNA.ORG_OP=00;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000";
}

Renderer::Renderer(const QString &controlUrl, QObject *parent)
    : Player(parent)
    , m_control(controlUrl)
{
}

void Renderer::call(const QString &action, const QString &args, std::function<void(bool, const QString &)> next)
{
    const QString body = QStringLiteral(
                             "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
                             "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
                             "<s:Body><u:%1 xmlns:u=\"%2\"><InstanceID>0</InstanceID>%3</u:%1></s:Body></s:Envelope>")
                             .arg(action, AVT, args);

    QNetworkRequest req{QUrl(m_control)};
    req.setTransferTimeout(action == QLatin1String("Play") ? PLAY_TIMEOUT_MS : COMMAND_TIMEOUT_MS);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("text/xml; charset=\"utf-8\""));
    req.setRawHeader("SOAPACTION", QStringLiteral("\"%1#%2\"").arg(AVT, action).toUtf8());
    req.setRawHeader("User-Agent", userAgent());
    qCDebug(KTELLY_RENDERER).noquote() << "sending" << action << "to" << m_control << "\n" << body;
    QElapsedTimer clock;
    clock.start();
    QNetworkReply *reply = m_net.post(req, body.toUtf8());
    connect(reply, &QNetworkReply::finished, this, [reply, action, next, clock] {
        reply->deleteLater();
        // A reply that timed out is already closed and has nothing to read.
        const QByteArray answer = reply->isOpen() ? reply->readAll() : QByteArray();
        qCDebug(KTELLY_RENDERER).noquote() << action << "answered after" << clock.elapsed() << "ms with HTTP"
                                           << reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
                                           << (reply->error() == QNetworkReply::NoError ? QString() : reply->errorString()) << "\n"
                                           << answer;
        if (reply->error() == QNetworkReply::NoError) {
            next(true, {});
            return;
        }
        QString why = faultText(answer);
        if (why.isEmpty())
            why = reply->errorString();
        next(false, QStringLiteral("%1 failed: %2").arg(action, why));
    });
}

void Renderer::play(const QString &url, const QString &title)
{
    const QString meta = QStringLiteral(
                             "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
                             "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">"
                             "<item id=\"ktelly\" parentID=\"0\" restricted=\"1\"><dc:title>%1</dc:title>"
                             "<upnp:class>object.item.videoItem</upnp:class>"
                             "<res protocolInfo=\"http-get:*:%2:%3\">%4</res></item></DIDL-Lite>")
                             .arg(title.toHtmlEscaped(), QLatin1String(mime()), QLatin1String(features()), url.toHtmlEscaped());
    const QString setArgs =
        QStringLiteral("<CurrentURI>%1</CurrentURI><CurrentURIMetaData>%2</CurrentURIMetaData>").arg(url.toHtmlEscaped(), meta.toHtmlEscaped());

    // Stop first and ignore its answer: a screen that plays nothing may refuse it.
    call(QStringLiteral("Stop"), {}, [this, setArgs](bool, const QString &) {
        call(QStringLiteral("SetAVTransportURI"), setArgs, [this](bool ok, const QString &err) {
            if (!ok) {
                Q_EMIT done(false, err);
                return;
            }
            call(QStringLiteral("Play"), QStringLiteral("<Speed>1</Speed>"), [this](bool ok, const QString &err) {
                Q_EMIT done(ok, err);
            });
        });
    });
}

void Renderer::stop()
{
    call(QStringLiteral("Stop"), {}, [](bool, const QString &) { });
}
