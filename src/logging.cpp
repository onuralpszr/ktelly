// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "logging.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

#include <gst/gst.h>

Q_LOGGING_CATEGORY(TELLY_APP, "io.github.onuralpszr.telly.app", QtInfoMsg)
Q_LOGGING_CATEGORY(TELLY_DISCOVERY, "io.github.onuralpszr.telly.discovery", QtInfoMsg)
Q_LOGGING_CATEGORY(TELLY_RENDERER, "io.github.onuralpszr.telly.renderer", QtInfoMsg)
Q_LOGGING_CATEGORY(TELLY_STREAM, "io.github.onuralpszr.telly.stream", QtInfoMsg)
Q_LOGGING_CATEGORY(TELLY_PORTAL, "io.github.onuralpszr.telly.portal", QtInfoMsg)
Q_LOGGING_CATEGORY(TELLY_MIRACAST, "io.github.onuralpszr.telly.miracast", QtInfoMsg)

namespace
{

QFile *logFile = nullptr;
QMutex logMutex;
QtMessageHandler previousHandler = nullptr;
QString currentDevice; // guarded by logMutex
QFile *deviceFile = nullptr; // the log of the device being shared to, guarded by logMutex

// Every run of Telly writes logs of its own, named after the time it started, so a new run
// never writes over the log of an earlier one.
QString runStamp()
{
    static const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss"));
    return stamp;
}

// Logs older than this are deleted when a new log starts.
constexpr int KEEP_LOGS_DAYS = 14;

void removeOldLogs(const QString &folder)
{
    const QDateTime oldest = QDateTime::currentDateTime().addDays(-KEEP_LOGS_DAYS);
    const QFileInfoList logs = QDir(folder).entryInfoList({QStringLiteral("telly*.log")}, QDir::Files);
    for (const QFileInfo &log : logs) {
        if (log.lastModified() < oldest)
            QFile::remove(log.absoluteFilePath());
    }
}

void writeToLog(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    {
        QMutexLocker lock(&logMutex);
        if (logFile) {
            static const char *const levels[] = {"debug", "warning", "critical", "fatal", "info"};
            const QString device = currentDevice.isEmpty() ? QString() : QStringLiteral("[%1] ").arg(currentDevice);
            const QString line = QStringLiteral("%1 %2 %3: %4%5\n")
                                     .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz")),
                                          QLatin1String(levels[type]),
                                          QLatin1String(context.category ? context.category : "default"),
                                          device,
                                          message);
            logFile->write(line.toUtf8());
            logFile->flush();
            if (deviceFile) {
                deviceFile->write(line.toUtf8());
                deviceFile->flush();
            }
        }
    }
    if (previousHandler)
        previousHandler(type, context, message);
}

} // namespace

void DebugLog::setDevice(const QString &name, const QString &address)
{
    QMutexLocker lock(&logMutex);
    currentDevice = name.isEmpty() ? QString() : name + QLatin1Char(' ') + address;
    delete deviceFile;
    deviceFile = nullptr;
    if (!logFile || name.isEmpty())
        return;
    // Each device also gets a file of its own, next to the main log, so logs of different TVs
    // can be sent separately.
    QString safe = name;
    safe.replace(QRegularExpression(QStringLiteral("[^\\w .-]+")), QStringLiteral(" "));
    safe = safe.simplified();
    if (safe.isEmpty())
        safe = address;
    const QString file = QFileInfo(path()).absolutePath() + QStringLiteral("/telly-%1-%2.log").arg(runStamp(), safe);
    auto *f = new QFile(file);
    if (!f->open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append)) {
        delete f;
        return;
    }
    deviceFile = f;
}

QString DebugLog::path()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    const auto location = QStandardPaths::GenericStateLocation;
#else
    const auto location = QStandardPaths::GenericCacheLocation;
#endif
    return QStandardPaths::writableLocation(location) + QStringLiteral("/telly/telly-%1.log").arg(runStamp());
}

QString DebugLog::start()
{
    if (isOn())
        return path();
    QLoggingCategory::setFilterRules(QStringLiteral("io.github.onuralpszr.telly.*.debug=true"));

    const QString file = path();
    QDir().mkpath(QFileInfo(file).absolutePath());
    removeOldLogs(QFileInfo(file).absolutePath());
    auto *f = new QFile(file);
    if (!f->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        delete f;
        return {};
    }
    {
        QMutexLocker lock(&logMutex);
        logFile = f;
    }
    previousHandler = qInstallMessageHandler(writeToLog);
    return file;
}

void DebugLog::stop()
{
    if (!isOn())
        return;
    qInstallMessageHandler(previousHandler);
    previousHandler = nullptr;
    QLoggingCategory::setFilterRules(QString());
    QMutexLocker lock(&logMutex);
    delete logFile;
    logFile = nullptr;
    delete deviceFile;
    deviceFile = nullptr;
}

bool DebugLog::isOn()
{
    QMutexLocker lock(&logMutex);
    return logFile != nullptr;
}

void DebugLog::showInFileManager()
{
    const QString file = path();
    if (QFileInfo::exists(file)) {
        // Dolphin and most other file managers open the folder and select the file.
        auto msg = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.FileManager1"),
                                                  QStringLiteral("/org/freedesktop/FileManager1"),
                                                  QStringLiteral("org.freedesktop.FileManager1"),
                                                  QStringLiteral("ShowItems"));
        msg.setArguments({QStringList{QUrl::fromLocalFile(file).toString()}, QString()});
        if (QDBusConnection::sessionBus().call(msg, QDBus::Block, 3000).type() != QDBusMessage::ErrorMessage)
            return;
    }
    QProcess::startDetached(QStringLiteral("xdg-open"), {QFileInfo(file).absolutePath()});
}

namespace
{

void gstreamerToLog(GstDebugCategory *category, GstDebugLevel level, const gchar *, const gchar *function, gint, GObject *, GstDebugMessage *message, gpointer)
{
    if (level > gst_debug_category_get_threshold(category))
        return;
    qCDebug(TELLY_STREAM).noquote() << "GStreamer" << gst_debug_level_get_name(level) << gst_debug_category_get_name(category) << function
                                    << gst_debug_message_get(message);
}

} // namespace

void DebugLog::forwardGStreamer()
{
    static bool forwarding = false;
    if (forwarding)
        return;
    forwarding = true;
    gst_debug_remove_log_function(gst_debug_log_default);
    gst_debug_add_log_function(gstreamerToLog, nullptr, nullptr);
    gst_debug_set_active(TRUE);
    gst_debug_set_default_threshold(GST_LEVEL_WARNING);
    gst_debug_set_threshold_for_name("pipewiresrc", GST_LEVEL_INFO);
}
