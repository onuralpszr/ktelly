// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QStringList>

#include <functional>

// Desktop notifications through org.freedesktop.Notifications, with buttons.
class Notifier : public QObject
{
    Q_OBJECT

public:
    explicit Notifier(QObject *parent = nullptr);

    // Shows a notification. When the user clicks the button, onClick runs.
    void show(const QString &title, const QString &text, const QString &button = {}, std::function<void()> onClick = {});

private Q_SLOTS:
    void actionInvoked(uint id, const QString &action);

private:
    uint m_buttonId = 0; // the notification whose button is wanted
    std::function<void()> m_onClick;
};
