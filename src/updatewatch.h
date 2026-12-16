// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <sys/stat.h>

#include <utility>

// Tells when a newer Telly was installed while this one runs, and starts it.
// A package update writes a new program file in place of the old one. A Flatpak keeps
// the old files in its sandbox, so there the Flatpak portal says when an update is ready.
class UpdateWatch : public QObject
{
    Q_OBJECT
public:
    explicit UpdateWatch(QObject *parent = nullptr);

    bool updated() const;
    // Starts the new version with these arguments. False when it could not be started.
    bool startNewVersion(const QStringList &args) const;

private Q_SLOTS:
    void onUpdateAvailable(const QVariantMap &info);

private:
    std::pair<ino_t, time_t> stamp() const;

    QString m_path;
    std::pair<ino_t, time_t> m_started;
    bool m_flatpak = false;
    bool m_flatpakUpdated = false;
};
