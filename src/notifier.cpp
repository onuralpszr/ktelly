// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "notifier.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

namespace
{
const QString SERVICE = QStringLiteral("org.freedesktop.Notifications");
const QString PATH = QStringLiteral("/org/freedesktop/Notifications");
}

Notifier::Notifier(QObject *parent)
    : QObject(parent)
{
    QDBusConnection::sessionBus().connect(SERVICE, PATH, SERVICE, QStringLiteral("ActionInvoked"), this, SLOT(actionInvoked(uint, QString)));
}

void Notifier::show(const QString &title, const QString &text, const QString &button, std::function<void()> onClick)
{
    auto msg = QDBusMessage::createMethodCall(SERVICE, PATH, SERVICE, QStringLiteral("Notify"));
    // The button, and the same for clicking the notification itself.
    const QStringList actions = button.isEmpty() ? QStringList() : QStringList{QStringLiteral("button"), button, QStringLiteral("default"), button};
    msg.setArguments({QStringLiteral("Telly"),
                      0u,
                      QStringLiteral("io.github.onuralpszr.telly"),
                      title,
                      text,
                      actions,
                      QVariantMap{{QStringLiteral("desktop-entry"), QStringLiteral("io.github.onuralpszr.telly")}},
                      -1});
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, onClick = std::move(onClick)] {
        QDBusPendingReply<uint> reply = *watcher;
        if (onClick && reply.isValid()) {
            m_buttonId = reply.value();
            m_onClick = onClick;
        }
        watcher->deleteLater();
    });
}

void Notifier::actionInvoked(uint id, const QString &action)
{
    if (id != m_buttonId || !m_onClick || (action != QLatin1String("button") && action != QLatin1String("default")))
        return;
    m_onClick();
}
