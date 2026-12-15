// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDBusObjectPath>
#include <QObject>
#include <QVariantMap>

#include <functional>

// Asks the desktop (through xdg-desktop-portal) which screen or window to share and returns its PipeWire stream.
class Portal : public QObject
{
    Q_OBJECT
public:
    explicit Portal(QObject *parent = nullptr);
    ~Portal() override;

    // restoreToken: a choice remembered from last time; empty means always ask.
    // remember: ask the portal for a token so the next share can skip the dialog.
    void start(const QString &restoreToken, bool remember);
    void close();

    // Tell xdg-desktop-portal our app id, so its dialogs show our name. Call once, before any portal use.
    static void registerApp(const QString &appId);

Q_SIGNALS:
    void ready(int pipewireFd, uint node, const QString &restoreToken);
    void failed(bool cancelled, const QString &error);

private Q_SLOTS:
    void onResponse(uint code, const QVariantMap &results);

private:
    QVariant property(const QString &name) const;
    bool request(const QString &method, const QVariantList &args, QVariantMap options, std::function<void(const QVariantMap &)> next);
    void openRemote(uint node, const QString &token);

    QString m_session;
    QString m_requestPath;
    std::function<void(const QVariantMap &)> m_next;
};
