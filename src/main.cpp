// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend.h"
#include "ktelly-version.h"
#include "portal.h"
#include "tray.h"

#include <KAboutData>
#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QApplication>
#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QSet>
#include <QTextStream>
#include <QTimer>

#include <gst/gst.h>

using namespace Qt::Literals::StringLiterals;

namespace
{

const QString APP_ID = u"io.github.ktelly"_s;

// Lets a second launch bring up the window of the one already running.
class Activator : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.ktelly")
public:
    explicit Activator(Tray *tray)
        : m_tray(tray)
    {
    }

public Q_SLOTS:
    Q_SCRIPTABLE void Show()
    {
        m_tray->showWindow();
    }

private:
    Tray *m_tray;
};

// ktelly --list: search for a few seconds and print what answers.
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
    QTimer::singleShot(seconds * 1000, &app, &QCoreApplication::quit);
    return app.exec();
}

// ktelly --cast IP: share without the window, until Ctrl+C or the screen stops.
int castTo(QApplication &app, Backend &backend, const QString &ip)
{
    QTextStream out(stdout);
    QObject::connect(&backend, &Backend::stateChanged, &backend, [&] {
        if (!backend.message().isEmpty()) {
            out << backend.message() << Qt::endl;
        }
        if (backend.state() == u"idle"_s && !backend.message().startsWith(i18n("Checking %1...", ip))) {
            app.exit(backend.messageIsWarning() ? 1 : 0);
        }
    });
    QObject::connect(&backend, &Backend::devicesChanged, &backend, [&] {
        if (backend.state() != u"idle"_s) {
            return;
        }
        for (int i = 0; i < backend.deviceCount(); ++i) {
            if (backend.device(i).address == ip && backend.isOnline(i)) {
                backend.cast(i);
                return;
            }
        }
    });
    backend.addAddress(ip);
    return app.exec();
}

} // namespace

int main(int argc, char *argv[])
{
    gst_init(&argc, &argv);
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        qputenv("QT_QUICK_CONTROLS_STYLE", "org.kde.desktop");
    }

    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    KLocalizedString::setApplicationDomain("ktelly");

    KAboutData about(u"ktelly"_s,
                     i18n("Ktelly"),
                     QStringLiteral(KTELLY_VERSION_STRING),
                     i18n("Share your screen to a TV or another display on your network"),
                     KAboutLicense::GPL_V3,
                     i18n("© 2026 Ktelly contributors"));
    about.setHomepage(u"https://github.com/onuralpszr/ktelly"_s);
    about.setBugAddress("https://github.com/onuralpszr/ktelly/issues");
    about.setDesktopFileName(APP_ID);
    about.setOrganizationDomain("github.io");
    KAboutData::setApplicationData(about);
    QApplication::setWindowIcon(QIcon::fromTheme(u"io.github.ktelly"_s, QIcon(u":/qt/qml/io/github/ktelly/icons/io.github.ktelly.svg"_s)));

    QCommandLineParser parser;
    about.setupCommandLine(&parser);
    const QCommandLineOption hidden(u"hidden"_s, i18n("Start in the tray without opening the window."));
    const QCommandLineOption list(u"list"_s, i18n("Print the devices found on the network and exit."));
    const QCommandLineOption cast(u"cast"_s, i18n("Share to the device at this address without the window."), u"ip"_s);
    const QCommandLineOption test(u"test"_s, i18n("Send a test picture with a clock instead of the screen."));
    parser.addOptions({hidden, list, cast, test});
    parser.process(app);
    about.processCommandLine(&parser);

    // Tell the portal who we are, so the share dialog says Ktelly.
    Portal::registerApp(APP_ID);

    if (parser.isSet(list)) {
        return listDevices(app, 8);
    }

    Backend backend(!parser.isSet(cast));
    backend.setTestPattern(parser.isSet(test));
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &backend, &Backend::stop);

    if (parser.isSet(cast)) {
        return castTo(app, backend, parser.value(cast));
    }

    // Only one Ktelly at a time: a second launch shows the window of the first.
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.registerService(APP_ID)) {
        auto msg = QDBusMessage::createMethodCall(APP_ID, u"/"_s, APP_ID, u"Show"_s);
        bus.call(msg, QDBus::Block, 3000);
        return 0;
    }

    Tray tray(&backend);
    Activator activator(&tray);
    bus.registerObject(u"/"_s, &activator, QDBusConnection::ExportScriptableSlots);

    QQmlApplicationEngine engine;
    KLocalization::setupLocalizedContext(&engine);
    engine.rootContext()->setContextProperty(u"ktelly"_s, &backend);
    engine.loadFromModule("io.github.ktelly", "Main");
    if (engine.rootObjects().isEmpty()) {
        return 1;
    }
    tray.setWindow(qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()));
    if (!parser.isSet(hidden)) {
        tray.showWindow();
    }

    backend.search();
    return app.exec();
}

#include "main.moc"
