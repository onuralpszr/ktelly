// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "logging.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QStandardPaths>

#include <gst/gst.h>

Q_LOGGING_CATEGORY(KTELLY_APP, "io.github.ktelly.app", QtInfoMsg)
Q_LOGGING_CATEGORY(KTELLY_DISCOVERY, "io.github.ktelly.discovery", QtInfoMsg)
Q_LOGGING_CATEGORY(KTELLY_RENDERER, "io.github.ktelly.renderer", QtInfoMsg)
Q_LOGGING_CATEGORY(KTELLY_STREAM, "io.github.ktelly.stream", QtInfoMsg)
Q_LOGGING_CATEGORY(KTELLY_PORTAL, "io.github.ktelly.portal", QtInfoMsg)

namespace
{

QFile *logFile = nullptr;
QMutex logMutex;
QtMessageHandler previousHandler = nullptr;
QString currentDevice; // guarded by logMutex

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
        }
    }
    if (previousHandler)
        previousHandler(type, context, message);
}

} // namespace

void DebugLog::setDevice(const QString &device)
{
    QMutexLocker lock(&logMutex);
    currentDevice = device;
}

QString DebugLog::path()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    const auto location = QStandardPaths::GenericStateLocation;
#else
    const auto location = QStandardPaths::GenericCacheLocation;
#endif
    return QStandardPaths::writableLocation(location) + QStringLiteral("/ktelly/ktelly.log");
}

QString DebugLog::start()
{
    QLoggingCategory::setFilterRules(QStringLiteral("io.github.ktelly.*.debug=true"));

    const QString file = path();
    QDir().mkpath(QFileInfo(file).absolutePath());
    auto *f = new QFile(file);
    if (!f->open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        delete f;
        return {};
    }
    logFile = f;
    previousHandler = qInstallMessageHandler(writeToLog);
    return file;
}

namespace
{

void gstreamerToLog(GstDebugCategory *category, GstDebugLevel level, const gchar *, const gchar *function, gint, GObject *, GstDebugMessage *message, gpointer)
{
    if (level > gst_debug_category_get_threshold(category))
        return;
    qCDebug(KTELLY_STREAM).noquote() << "GStreamer" << gst_debug_level_get_name(level) << gst_debug_category_get_name(category) << function
                                     << gst_debug_message_get(message);
}

} // namespace

void DebugLog::forwardGStreamer()
{
    gst_debug_remove_log_function(gst_debug_log_default);
    gst_debug_add_log_function(gstreamerToLog, nullptr, nullptr);
    gst_debug_set_active(TRUE);
    gst_debug_set_default_threshold(GST_LEVEL_WARNING);
    gst_debug_set_threshold_for_name("pipewiresrc", GST_LEVEL_INFO);
}
