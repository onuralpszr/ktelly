// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "portal.h"
#include "logging.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusUnixFileDescriptor>
#include <QDBusVariant>
#include <QRandomGenerator>

#include <KLocalizedString>

#include <unistd.h>

namespace
{

const QString SERVICE = QStringLiteral("org.freedesktop.portal.Desktop");
const QString PATH = QStringLiteral("/org/freedesktop/portal/desktop");
const QString SCREENCAST = QStringLiteral("org.freedesktop.portal.ScreenCast");
const QString REQUEST = QStringLiteral("org.freedesktop.portal.Request");

constexpr uint MONITOR = 1, WINDOW = 2, VIRTUAL = 4;
constexpr uint CURSOR_EMBEDDED = 2, CURSOR_HIDDEN = 1;
constexpr uint PERSIST_UNTIL_REVOKED = 2;

QDBusConnection bus()
{
    return QDBusConnection::sessionBus();
}

// The xdg-desktop-portal backend that shares the screen on the desktop we run on, empty when unknown.
QString portalBackend()
{
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();
    struct Backend {
        const char *desktop;
        const char *package;
    };
    static const Backend backends[] = {
        {"kde", "xdg-desktop-portal-kde"},
        {"gnome", "xdg-desktop-portal-gnome"},
        {"hyprland", "xdg-desktop-portal-hyprland"},
        {"cosmic", "xdg-desktop-portal-cosmic"},
        {"niri", "xdg-desktop-portal-gnome"},
        {"sway", "xdg-desktop-portal-wlr"},
        {"river", "xdg-desktop-portal-wlr"},
        {"wayfire", "xdg-desktop-portal-wlr"},
        {"labwc", "xdg-desktop-portal-wlr"},
    };
    for (const Backend &b : backends) {
        if (desktop.contains(QLatin1String(b.desktop)))
            return QLatin1String(b.package);
    }
    return {};
}

} // namespace

Portal::Portal(QObject *parent)
    : QObject(parent)
{
}

Portal::~Portal()
{
    close();
}

QVariant Portal::property(const QString &name) const
{
    auto msg = QDBusMessage::createMethodCall(SERVICE, PATH, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    msg << SCREENCAST << name;
    const QDBusMessage reply = bus().call(msg, QDBus::Block, 5000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return {};
    return reply.arguments().first().value<QDBusVariant>().variant();
}

// Portal calls answer later with a Response signal on a request object whose path we can predict.
bool Portal::request(const QString &method, const QVariantList &args, QVariantMap options, std::function<void(const QVariantMap &)> next)
{
    const QString token = QStringLiteral("telly%1").arg(QRandomGenerator::global()->bounded(1 << 30));
    QString sender = bus().baseService().mid(1);
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    m_requestPath = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    m_next = std::move(next);
    bus().connect(SERVICE, m_requestPath, REQUEST, QStringLiteral("Response"), this, SLOT(onResponse(uint, QVariantMap)));

    options.insert(QStringLiteral("handle_token"), token);
    auto msg = QDBusMessage::createMethodCall(SERVICE, PATH, SCREENCAST, method);
    msg.setArguments(args + QVariantList{options});
    const QDBusMessage reply = bus().call(msg, QDBus::Block, 10000);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        bus().disconnect(SERVICE, m_requestPath, REQUEST, QStringLiteral("Response"), this, SLOT(onResponse(uint, QVariantMap)));
        Q_EMIT failed(false, reply.errorMessage());
        return false;
    }
    return true;
}

void Portal::onResponse(uint code, const QVariantMap &results)
{
    qCDebug(TELLY_PORTAL) << "answer" << code << results;
    bus().disconnect(SERVICE, m_requestPath, REQUEST, QStringLiteral("Response"), this, SLOT(onResponse(uint, QVariantMap)));
    auto next = std::move(m_next);
    m_next = nullptr;
    if (code == 1) {
        Q_EMIT failed(true, i18n("Sharing was cancelled"));
        return;
    }
    if (code != 0) {
        Q_EMIT failed(false, i18n("The screen sharing service refused"));
        return;
    }
    if (next)
        next(results);
}

void Portal::start(const QString &restoreToken, bool remember)
{
    const uint types = property(QStringLiteral("AvailableSourceTypes")).toUInt();
    const uint cursors = property(QStringLiteral("AvailableCursorModes")).toUInt();
    if (types == 0) {
        const QString backend = portalBackend();
        Q_EMIT failed(false,
                      backend.isEmpty() ? i18n("Screen sharing is not available. Install the xdg-desktop-portal package for your desktop and log in again.")
                                        : i18n("Screen sharing is not available. Install %1 and log in again.", backend));
        return;
    }
    const uint wanted = (MONITOR | WINDOW | VIRTUAL) & types;
    const uint cursor = (cursors & CURSOR_EMBEDDED) ? CURSOR_EMBEDDED : CURSOR_HIDDEN;

    request(QStringLiteral("CreateSession"),
            {},
            {{QStringLiteral("session_handle_token"), QStringLiteral("tellysession")}},
            [this, wanted, cursor, restoreToken, remember](const QVariantMap &results) {
                m_session = results.value(QStringLiteral("session_handle")).toString();
                QVariantMap opts{{QStringLiteral("types"), QVariant::fromValue(wanted)},
                                 {QStringLiteral("multiple"), false},
                                 {QStringLiteral("cursor_mode"), QVariant::fromValue(cursor)}};
                if (remember) {
                    opts.insert(QStringLiteral("persist_mode"), QVariant::fromValue(PERSIST_UNTIL_REVOKED));
                    if (!restoreToken.isEmpty())
                        opts.insert(QStringLiteral("restore_token"), restoreToken);
                }
                const QVariantList args{QVariant::fromValue(QDBusObjectPath(m_session))};
                request(QStringLiteral("SelectSources"), args, opts, [this, args](const QVariantMap &) {
                    request(QStringLiteral("Start"), args + QVariantList{QString()}, {}, [this](const QVariantMap &results) {
                        uint node = 0;
                        bool any = false;
                        const QDBusArgument streams = results.value(QStringLiteral("streams")).value<QDBusArgument>();
                        streams.beginArray();
                        while (!streams.atEnd()) {
                            QVariantMap props;
                            streams.beginStructure();
                            streams >> node >> props;
                            streams.endStructure();
                            any = true;
                            break;
                        }
                        if (!any) {
                            Q_EMIT failed(false, i18n("Nothing was shared"));
                            return;
                        }
                        openRemote(node, results.value(QStringLiteral("restore_token")).toString());
                    });
                });
            });
}

void Portal::openRemote(uint node, const QString &token)
{
    auto msg = QDBusMessage::createMethodCall(SERVICE, PATH, SCREENCAST, QStringLiteral("OpenPipeWireRemote"));
    msg.setArguments({QVariant::fromValue(QDBusObjectPath(m_session)), QVariantMap{}});
    const QDBusMessage reply = bus().call(msg, QDBus::Block, 10000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        Q_EMIT failed(false, reply.errorMessage());
        return;
    }
    const auto fd = reply.arguments().first().value<QDBusUnixFileDescriptor>();
    qCDebug(TELLY_PORTAL) << "sharing PipeWire node" << node << (token.isEmpty() ? "without" : "with") << "a restore token";
    Q_EMIT ready(::dup(fd.fileDescriptor()), node, token);
}

void Portal::registerApp(const QString &appId)
{
    auto msg = QDBusMessage::createMethodCall(SERVICE, PATH, QStringLiteral("org.freedesktop.host.portal.Registry"), QStringLiteral("Register"));
    msg.setArguments({appId, QVariantMap{}});
    bus().call(msg, QDBus::Block, 3000); // older portals lack this; they find the name another way
}

void Portal::close()
{
    if (m_session.isEmpty())
        return;
    auto msg = QDBusMessage::createMethodCall(SERVICE, m_session, QStringLiteral("org.freedesktop.portal.Session"), QStringLiteral("Close"));
    bus().call(msg, QDBus::NoBlock);
    m_session.clear();
}
