// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend.h"
#include "dbusapi.h"
#include "logging.h"
#include "notifier.h"
#include "portal.h"
#include "telly-version.h"
#include "tray.h"
#include "updatewatch.h"
#include "wfdiscovery.h"

#include <KAboutData>
#include <KCoreAddons>
#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QApplication>
#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QNetworkInterface>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QSet>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <gst/gst.h>

#include <glib-unix.h>

#include <csignal>

using namespace Qt::Literals::StringLiterals;

namespace
{

const QString APP_ID = u"io.github.onuralpszr.telly"_s;

// True when Plasma runs and the Telly widget is installed for the system tray.
bool hasPlasmaWidget()
{
    const bool plasma = qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains(u"KDE"_s, Qt::CaseInsensitive);
    return plasma
        && !QStandardPaths::locate(QStandardPaths::GenericDataLocation, u"plasma/plasmoids/io.github.onuralpszr.telly.applet/metadata.json"_s).isEmpty();
}

// telly --list: search for a few seconds and print what answers.
int listDevices(QApplication &app, int seconds)
{
    Backend backend(false);
    QTextStream out(stdout);
    QSet<QString> printed;
    out << i18n("Looking for devices...") << Qt::endl;
    QObject::connect(&backend, &Backend::devicesChanged, &backend, [&] {
        for (int i = 0; i < backend.deviceCount(); ++i) {
            const Device d = backend.device(i);
            if (!backend.isOnline(i) || printed.contains(d.location)) {
                continue;
            }
            printed.insert(d.location);
            out << d.name << "  " << d.address << "  " << d.model << Qt::endl;
        }
    });
    backend.search();

    // Miracast TVs over Wi-Fi Direct, when the Wi-Fi card can do it.
    WifiDirectDiscovery miracast;
    if (miracast.isAvailable()) {
        QObject::connect(&miracast, &WifiDirectDiscovery::found, &miracast, [&](const MiracastPeer &peer) {
            if (printed.contains(peer.path)) {
                return;
            }
            printed.insert(peer.path);
            const QString state = peer.info.available ? i18n("ready") : i18n("busy or not in screen mirroring mode");
            out << peer.name << "  " << peer.hwAddress << "  " << i18n("Miracast %1, %2", peer.info.typeName(), state) << Qt::endl;
        });
        miracast.search(seconds);
    }
    QTimer::singleShot(seconds * 1000, &app, &QCoreApplication::quit);
    return app.exec();
}

// telly --miracast NAME: find a Miracast TV over Wi-Fi Direct and share to it without the window,
// until Ctrl+C or the TV stops.
int miracastTo(QApplication &app, Backend &backend, const QString &target)
{
    QTextStream out(stdout);
    bool started = false;
    QObject::connect(&backend, &Backend::stateChanged, &backend, [&] {
        if (!backend.message().isEmpty())
            out << backend.message() << Qt::endl;
        if (!backend.idle())
            started = true;
        else if (started || backend.messageIsWarning())
            app.exit(backend.messageIsWarning() ? 1 : 0);
    });
    QObject::connect(&backend, &Backend::miracastChanged, &backend, [&] {
        if (started || !backend.idle())
            return;
        const int index = backend.miracastIndexOf(target);
        if (index >= 0)
            backend.castMiracast(index);
    });
    for (int signal : {SIGINT, SIGTERM}) {
        g_unix_signal_add(
            signal,
            [](gpointer data) -> gboolean {
                static_cast<Backend *>(data)->stop();
                QTimer::singleShot(500, qApp, &QCoreApplication::quit);
                return G_SOURCE_REMOVE;
            },
            &backend);
    }
    QTimer::singleShot(30000, &app, [&] {
        if (!started) {
            out << i18n("No Miracast TV matching \"%1\" was found.", target) << Qt::endl;
            app.exit(1);
        }
    });
    out << i18n("Looking for %1 over Wi-Fi Direct...", target) << Qt::endl;
    if (qEnvironmentVariableIntValue("TELLY_MIRACAST_LOCAL") == 1)
        backend.addTestMiracastPeer(target);
    else
        backend.searchMiracast();
    return app.exec();
}

// telly --cast IP: share without the window, until Ctrl+C or the screen stops.
// file plays that video or music file instead of sharing the screen.
int castTo(QApplication &app, Backend &backend, const QString &ip, const QList<QUrl> &files, const QUrl &subtitles, bool withSubtitles)
{
    // Either a plain address or cast://address:port for a Google Cast device.
    const QString target = ip.contains(QLatin1String("://")) ? QUrl(ip).host() : ip;
    QTextStream out(stdout);
    bool started = false;
    QObject::connect(&backend, &Backend::stateChanged, &backend, [&] {
        if (!backend.message().isEmpty()) {
            out << backend.message() << Qt::endl;
        }
        if (!backend.idle()) {
            started = true;
        } else if (started || backend.messageIsWarning()) {
            // Sharing ended, or the device never answered.
            app.exit(backend.messageIsWarning() ? 1 : 0);
        }
    });
    QObject::connect(&backend, &Backend::devicesChanged, &backend, [&] {
        if (started || !backend.idle()) {
            return;
        }
        for (int i = 0; i < backend.deviceCount(); ++i) {
            if (backend.device(i).address == target && backend.isOnline(i)) {
                if (files.isEmpty())
                    backend.cast(i);
                else if (files.size() == 1)
                    backend.playFile(i, files.constFirst(), subtitles, withSubtitles);
                else
                    backend.playFiles(i, files, withSubtitles);
                return;
            }
        }
    });

    // Ctrl+C tells the screen to stop and gives that request a moment to go out.
    for (int signal : {SIGINT, SIGTERM}) {
        g_unix_signal_add(
            signal,
            [](gpointer data) -> gboolean {
                auto *b = static_cast<Backend *>(data);
                b->stop();
                QTimer::singleShot(500, qApp, &QCoreApplication::quit);
                return G_SOURCE_REMOVE;
            },
            &backend);
    }

    backend.addAddress(ip);
    return app.exec();
}

} // namespace

// The first lines of a debug log: enough about this computer to make sense of the rest.
void logSystemInfo()
{
    qCInfo(TELLY_APP).noquote() << "Telly" << TELLY_VERSION_STRING << "Qt" << qVersion() << "KDE Frameworks" << KCoreAddons::versionString()
                                << gst_version_string();
    qCInfo(TELLY_APP).noquote() << "system" << QSysInfo::prettyProductName() << QSysInfo::currentCpuArchitecture() << "desktop"
                                << qEnvironmentVariable("XDG_CURRENT_DESKTOP") << qEnvironmentVariable("XDG_SESSION_TYPE")
                                << (qEnvironmentVariableIsSet("FLATPAK_ID") ? "inside Flatpak" : "");
    QStringList found;
    for (const char *name : {"vah264lpenc",
                             "vah264enc",
                             "nvh264enc",
                             "x264enc",
                             "openh264enc",
                             "fdkaacenc",
                             "avenc_aac",
                             "voaacenc",
                             "faac",
                             "pipewiresrc",
                             "pulsesrc",
                             "mpegtsmux"}) {
        if (GstElementFactory *factory = gst_element_factory_find(name)) {
            found << QLatin1String(name);
            gst_object_unref(factory);
        }
    }
    qCInfo(TELLY_APP).noquote() << "GStreamer elements found:" << found.join(QLatin1Char(' '));
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) || (iface.flags() & QNetworkInterface::IsLoopBack))
            continue;
        QStringList addresses;
        for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol)
                addresses << entry.ip().toString() + QLatin1Char('/') + QString::number(entry.prefixLength());
        }
        if (!addresses.isEmpty())
            qCInfo(TELLY_APP).noquote() << "network" << iface.humanReadableName() << addresses.join(QLatin1Char(' '))
                                        << (iface.flags() & QNetworkInterface::CanMulticast ? "multicast" : "no multicast");
    }
}

int main(int argc, char *argv[])
{
    gst_init(&argc, &argv);
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        qputenv("QT_QUICK_CONTROLS_STYLE", "org.kde.desktop");
    }

    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    KLocalizedString::setApplicationDomain("telly");

    KAboutData about(u"telly"_s,
                     i18n("Telly"),
                     QStringLiteral(TELLY_VERSION_STRING),
                     i18n("Share your screen, videos and music to a TV or Chromecast"),
                     KAboutLicense::GPL_V3,
                     i18n("© 2026 Onuralp SEZER and Telly contributors"));
    about.setOtherText(
        i18n("Telly finds TVs, Chromecasts and other screens on your home network and shows your screen, "
             "a single window, or a video or music file on them, over DLNA and Google Cast."));
    about.addAuthor(i18n("Onuralp SEZER"), i18n("Author and maintainer"), QString(), u"https://github.com/onuralpszr"_s);
    about.addAuthor(i18n("Telly contributors"), i18n("Code, testing and ideas"), QString(), u"https://github.com/onuralpszr/telly/graphs/contributors"_s);
    about.setTranslator(i18nc("NAME OF TRANSLATORS", "Your names"), i18nc("EMAIL OF TRANSLATORS", "Your emails"));
    about.setHomepage(u"https://github.com/onuralpszr/telly"_s);
    about.setBugAddress("https://github.com/onuralpszr/telly/issues");
    about.setDesktopFileName(APP_ID);
    about.setOrganizationDomain("github.io");
    QApplication::setWindowIcon(
        QIcon::fromTheme(u"io.github.onuralpszr.telly"_s, QIcon(u":/qt/qml/io/github/onuralpszr/telly/icons/io.github.onuralpszr.telly.svg"_s)));
    // The About page shows the logo too.
    about.setProgramLogo(QApplication::windowIcon());
    KAboutData::setApplicationData(about);

    QCommandLineParser parser;
    about.setupCommandLine(&parser);
    const QCommandLineOption hidden(u"hidden"_s, i18n("Start in the tray without opening the window."));
    const QCommandLineOption list(u"list"_s, i18n("Print the devices found on the network and exit."));
    const QCommandLineOption cast(u"cast"_s,
                                  i18n("Share to the device at this address without the window. Use cast://address for a Google Cast device."),
                                  u"address"_s);
    const QCommandLineOption miracast(u"miracast"_s,
                                      i18n("Share to the Miracast TV with this name or address over Wi-Fi Direct, without the window. Experimental."),
                                      u"name"_s);
    const QCommandLineOption test(u"test"_s, i18n("Send a test picture with a clock instead of the screen."));
    const QCommandLineOption debug(u"debug"_s, i18n("Log everything Telly does and save it to a file, to attach to a bug report."));
    const QCommandLineOption subtitles(u"subtitles"_s, i18n("With --cast and a file: show these subtitles instead of the ones next to the file."), u"file"_s);
    const QCommandLineOption noSubtitles(u"no-subtitles"_s, i18n("With --cast and a file: play without subtitles."));
    parser.addOptions({hidden, list, cast, miracast, test, debug, subtitles, noSubtitles});
    parser.addPositionalArgument(
        u"files"_s,
        i18n("Video or music files to play on a TV, one after another. With --cast they play right away, otherwise the window asks where."),
        u"[files...]"_s);
    parser.process(app);
    about.processCommandLine(&parser);

    const bool debugMode = parser.isSet(debug) || qEnvironmentVariableIntValue("TELLY_DEBUG") == 1;
    if (debugMode) {
        const QString logPath = DebugLog::start();
        DebugLog::forwardGStreamer();
        QTextStream(stdout) << i18n("Saving a debug log to %1", logPath.isEmpty() ? i18n("nowhere, the file could not be opened") : logPath) << Qt::endl;
        logSystemInfo();
    }

#if QT_VERSION < QT_VERSION_CHECK(6, 11, 0)
    // Tell the portal who we are, so the share dialog says Telly. Newer Qt does this itself.
    Portal::registerApp(APP_ID);
#endif

    if (parser.isSet(list)) {
        return listDevices(app, 8);
    }

    Backend backend(!parser.isSet(cast) && !parser.isSet(miracast));
    backend.setTestPattern(parser.isSet(test));
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &backend, &Backend::stop);

    QList<QUrl> files;
    for (const QString &arg : parser.positionalArguments())
        files << QUrl::fromUserInput(arg, QDir::currentPath(), QUrl::AssumeLocalFile);
    if (parser.isSet(miracast))
        return miracastTo(app, backend, parser.value(miracast));
    if (parser.isSet(cast)) {
        const QUrl subtitleFile = parser.isSet(subtitles) ? QUrl::fromUserInput(parser.value(subtitles), QDir::currentPath(), QUrl::AssumeLocalFile) : QUrl();
        return castTo(app, backend, parser.value(cast), files, subtitleFile, !parser.isSet(noSubtitles));
    }

    // Only one Telly at a time: a second launch shows the window of the first.
    QDBusConnection bus = QDBusConnection::sessionBus();
    // A debug run asks the running Telly to quit, so everything goes through this one and its log.
    if (debugMode && bus.interface() && bus.interface()->isServiceRegistered(APP_ID)) {
        QTextStream(stdout) << i18n("Closing the Telly that is already running...") << Qt::endl;
        bus.call(QDBusMessage::createMethodCall(APP_ID, u"/Telly"_s, u"io.github.onuralpszr.telly.Telly"_s, u"Quit"_s), QDBus::Block, 3000);
        for (int i = 0; i < 30 && bus.interface()->isServiceRegistered(APP_ID); ++i) {
            QThread::msleep(100);
        }
    }
    if (bus.interface() && bus.interface()->isServiceRegistered(APP_ID)) {
        if (files.isEmpty())
            bus.call(QDBusMessage::createMethodCall(APP_ID, u"/Telly"_s, u"io.github.onuralpszr.telly.Telly"_s, u"Show"_s), QDBus::Block, 3000);
        for (const QUrl &file : std::as_const(files)) {
            auto msg = QDBusMessage::createMethodCall(APP_ID, u"/Telly"_s, u"io.github.onuralpszr.telly.Telly"_s, u"OpenFile"_s);
            msg << file.toString();
            bus.call(msg, QDBus::Block, 3000);
        }
        return 0;
    }
    backend.offerFiles(files);

    // The debug log switch in the settings stays on until it is turned off.
    if (!debugMode && Backend::debugLogWanted()) {
        DebugLog::start();
        DebugLog::forwardGStreamer();
        logSystemInfo();
    }

    // The window is built the first time it is needed, so starting in the background stays light.
    QQmlApplicationEngine engine;
    QPointer<QQuickWindow> window;
    auto showWindow = [&] {
        if (!window) {
            KLocalization::setupLocalizedContext(&engine);
            engine.rootContext()->setContextProperty(u"telly"_s, &backend);
            engine.loadFromModule("io.github.onuralpszr.telly", "Main");
            if (engine.rootObjects().isEmpty()) {
                return;
            }
            window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        }
        window->show();
        window->raise();
        window->requestActivate();
    };

    // On Plasma the Telly widget lives in the system tray. Elsewhere, or while Plasma has not
    // loaded the widget yet (right after installing, until the next login), a classic tray
    // icon with a menu takes its place.
    std::unique_ptr<Tray> tray;
    auto useTrayIcon = [&] {
        if (!tray)
            tray = std::make_unique<Tray>(&backend, showWindow);
    };
    QTimer widgetWait;
    if (hasPlasmaWidget()) {
        widgetWait.setSingleShot(true);
        widgetWait.setInterval(5000);
        QObject::connect(&widgetWait, &QTimer::timeout, &backend, [&] {
            qCInfo(TELLY_APP) << "the Plasma widget did not check in, showing the classic tray icon";
            useTrayIcon();
        });
        widgetWait.start();
    } else {
        useTrayIcon();
    }

    // Without the tray icon, problems show up as normal desktop notifications.
    Notifier notifier;
    QObject::connect(&backend, &Backend::notify, &backend, [&tray, &notifier](const QString &title, const QString &text) {
        if (tray)
            return; // the tray icon shows its own
        notifier.show(title, text);
    });

    // A debug log turned on in the settings: say where it goes, with a button to the folder.
    QObject::connect(&backend, &Backend::debugLogStarted, &backend, [&notifier, &backend](const QString &path) {
        if (path.isEmpty()) {
            notifier.show(i18n("Could not save a debug log"), i18n("The file %1 could not be opened.", DebugLog::path()));
            return;
        }
        logSystemInfo();
        notifier.show(i18n("Saving a debug log"),
                      i18n("Telly now writes everything it does to %1. Attach this file to your bug report.", path),
                      i18n("Open Folder"),
                      [&backend] {
                          backend.openLogFolder();
                      });
    });

    DBusApi api(&backend, showWindow);
    QObject::connect(&api, &DBusApi::widgetSeen, &backend, [&] {
        widgetWait.stop();
        if (tray) {
            qCInfo(TELLY_APP) << "the Plasma widget is here, removing the classic tray icon";
            tray.reset();
        }
    });
    bus.registerObject(u"/Telly"_s, &api, QDBusConnection::ExportScriptableSlots | QDBusConnection::ExportScriptableSignals);
    if (!bus.registerService(APP_ID)) {
        qWarning("Another Telly started at the same time");
        return 0;
    }

    if (!parser.isSet(hidden) || !files.isEmpty()) {
        showWindow();
    }

    // After an update the running Telly would keep the old version until the next login.
    // Once nothing is shared, it starts the new version and steps aside for it.
    const UpdateWatch update;
    QTimer updateCheck;
    updateCheck.setInterval(30000);
    QObject::connect(&updateCheck, &QTimer::timeout, &backend, [&] {
        if (!backend.idle() || !update.updated())
            return;
        updateCheck.stop();
        qCInfo(TELLY_APP) << "Telly was updated, starting the new version";
        const QStringList args = window && window->isVisible() ? QStringList() : QStringList{u"--hidden"_s};
        bus.unregisterService(APP_ID);
        if (!update.startNewVersion(args)) {
            qCWarning(TELLY_APP) << "could not start the new version, going on with this one";
            bus.registerService(APP_ID);
            return;
        }
        app.quit();
    });
    updateCheck.start();

    backend.search();
    return app.exec();
}
