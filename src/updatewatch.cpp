// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "updatewatch.h"
#include "logging.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QFile>
#include <QProcess>

using namespace Qt::StringLiterals;

namespace
{
const auto PORTAL = u"org.freedesktop.portal.Flatpak"_s;
const auto PORTAL_PATH = u"/org/freedesktop/portal/Flatpak"_s;
}

UpdateWatch::UpdateWatch(QObject *parent)
    : QObject(parent)
    , m_path(QCoreApplication::applicationFilePath())
    , m_started(stamp())
    , m_flatpak(qEnvironmentVariableIsSet("FLATPAK_ID"))
{
    if (!m_flatpak)
        return;
    QDBusConnection bus = QDBusConnection::sessionBus();
    QDBusMessage call = QDBusMessage::createMethodCall(PORTAL, PORTAL_PATH, PORTAL, u"CreateUpdateMonitor"_s);
    call << QVariantMap();
    const QDBusReply<QDBusObjectPath> monitor = bus.call(call, QDBus::Block, 3000);
    if (!monitor.isValid()) {
        qCInfo(TELLY_APP) << "no Flatpak update monitor:" << monitor.error().message();
        return;
    }
    bus.connect(PORTAL,
                monitor.value().path(),
                u"org.freedesktop.portal.Flatpak.UpdateMonitor"_s,
                u"UpdateAvailable"_s,
                this,
                SLOT(onUpdateAvailable(QVariantMap)));
}

bool UpdateWatch::updated() const
{
    if (m_flatpak)
        return m_flatpakUpdated;
    const auto now = stamp();
    return now.first != 0 && now != m_started;
}

bool UpdateWatch::startNewVersion(const QStringList &args) const
{
    if (m_flatpak)
        return QProcess::startDetached(u"flatpak-spawn"_s, QStringList{u"--latest-version"_s, u"telly"_s} + args);
    return QProcess::startDetached(m_path, args);
}

void UpdateWatch::onUpdateAvailable(const QVariantMap &info)
{
    qCInfo(TELLY_APP) << "a Flatpak update is installed:" << info.value(u"remote-commit"_s).toString();
    m_flatpakUpdated = true;
}

// The file's inode and change time.
std::pair<ino_t, time_t> UpdateWatch::stamp() const
{
    struct stat st{};
    if (::stat(QFile::encodeName(m_path).constData(), &st) != 0)
        return {0, 0};
    return {st.st_ino, st.st_mtime};
}
