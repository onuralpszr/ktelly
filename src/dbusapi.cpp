// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dbusapi.h"

#include "backend.h"
#include <QCoreApplication>
#include <QTimer>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

DBusApi::DBusApi(Backend *backend, std::function<void()> showWindow, QObject *parent)
    : QObject(parent)
    , m_backend(backend)
    , m_showWindow(std::move(showWindow))
{
    connect(m_backend, &Backend::devicesChanged, this, &DBusApi::Changed);
    connect(m_backend, &Backend::searchingChanged, this, &DBusApi::Changed);
    connect(m_backend, &Backend::stateChanged, this, &DBusApi::Changed);
    connect(m_backend, &Backend::rememberChoiceChanged, this, &DBusApi::Changed);
}

QString DBusApi::State()
{
    Q_EMIT widgetSeen();
    QJsonArray devices;
    for (const QVariant &v : m_backend->devices())
        devices.append(QJsonObject::fromVariantMap(v.toMap()));
    const QJsonObject state{
        {QStringLiteral("state"), m_backend->stateName()},
        {QStringLiteral("message"), m_backend->message()},
        {QStringLiteral("warning"), m_backend->messageIsWarning()},
        {QStringLiteral("searching"), m_backend->searching()},
        {QStringLiteral("rememberChoice"), m_backend->rememberChoice()},
        {QStringLiteral("deviceName"), m_backend->deviceName()},
        {QStringLiteral("devices"), devices},
    };
    return QString::fromUtf8(QJsonDocument(state).toJson(QJsonDocument::Compact));
}

int DBusApi::indexOf(const QString &location) const
{
    for (int i = 0; i < m_backend->deviceCount(); ++i) {
        if (m_backend->device(i).location == location)
            return i;
    }
    return -1;
}

void DBusApi::Search()
{
    m_backend->search();
}

void DBusApi::Share(const QString &location)
{
    m_backend->cast(indexOf(location));
}

void DBusApi::Stop()
{
    m_backend->stop();
}

void DBusApi::Show()
{
    m_showWindow();
}

void DBusApi::AddAddress(const QString &address)
{
    m_backend->addAddress(address);
}

void DBusApi::Forget(const QString &location)
{
    m_backend->forget(indexOf(location));
}

void DBusApi::SetRememberChoice(bool on)
{
    m_backend->setRememberChoice(on);
}

void DBusApi::Quit()
{
    m_backend->stop();
    // Leave a moment for the screen to get the stop request.
    QTimer::singleShot(500, qApp, &QCoreApplication::quit);
}
