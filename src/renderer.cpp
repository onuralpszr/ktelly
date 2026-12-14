// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "renderer.h"

#include <QNetworkReply>
#include <QUrl>
#include <QXmlStreamReader>

namespace
{

const QString AVT = QStringLiteral("urn:schemas-upnp-org:service:AVTransport:1");

QString escaped(const QString &s)
{
    return s.toHtmlEscaped();
}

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
    : QObject(parent)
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
    req.setTransferTimeout(8000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("text/xml; charset=\"utf-8\""));
    req.setRawHeader("SOAPACTION", QStringLiteral("\"%1#%2\"").arg(AVT, action).toUtf8());
    QNetworkReply *reply = m_net.post(req, body.toUtf8());
    connect(reply, &QNetworkReply::finished, this, [reply, action, next] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            next(true, {});
            return;
        }
        QString why = faultText(reply->readAll());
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
                             .arg(escaped(title), QLatin1String(mime()), QLatin1String(features()), escaped(url));
    const QString setArgs = QStringLiteral("<CurrentURI>%1</CurrentURI><CurrentURIMetaData>%2</CurrentURIMetaData>").arg(escaped(url), escaped(meta));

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
