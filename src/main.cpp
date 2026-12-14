#include "backend.h"
#include "tray.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTextStream>
#include <QTimer>

#include <gst/gst.h>

namespace {

const QString DBUS_NAME = QStringLiteral("io.github.ktelly");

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
    Q_SCRIPTABLE void Show() { m_tray->showWindow(); }

private:
    Tray *m_tray;
};

// ktelly --list: search for a few seconds and print what answers.
int listDevices(QApplication &app, int seconds)
{
    Backend backend;
    QTextStream out(stdout);
    out << "Looking for devices...\n";
    out.flush();
    QObject::connect(&backend, &Backend::devicesChanged, &backend, [&] {
        for (const QVariant &v : backend.devices()) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("online")).toBool()) {
                static QSet<QString> printed;
                const QString key = m.value(QStringLiteral("location")).toString();
                if (printed.contains(key))
                    continue;
                printed.insert(key);
                out << m.value(QStringLiteral("name")).toString() << "  " << m.value(QStringLiteral("address")).toString()
                    << "  " << m.value(QStringLiteral("model")).toString() << "\n";
                out.flush();
            }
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
            out << backend.message() << "\n";
            out.flush();
        }
        if (backend.state() == QLatin1String("idle"))
            app.exit(backend.message().isEmpty() ? 0 : 1);
    });
    QObject::connect(&backend, &Backend::devicesChanged, &backend, [&] {
        if (backend.state() != QLatin1String("idle"))
            return;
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
    qputenv("QT_QUICK_CONTROLS_STYLE", qgetenv("QT_QUICK_CONTROLS_STYLE").isEmpty() ? "org.kde.desktop" : qgetenv("QT_QUICK_CONTROLS_STYLE"));

    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("ktelly"));
    app.setApplicationName(QStringLiteral("ktelly"));
    app.setApplicationDisplayName(QStringLiteral("Ktelly"));
    app.setApplicationVersion(QStringLiteral(KTELLY_VERSION));
    app.setDesktopFileName(QStringLiteral("io.github.ktelly"));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("video-display")));
    app.setQuitOnLastWindowClosed(false);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Share your screen to a TV or another display on your network."));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption hidden(QStringLiteral("hidden"), QStringLiteral("Start in the tray without opening the window."));
    QCommandLineOption list(QStringLiteral("list"), QStringLiteral("Print the devices found on the network and exit."));
    QCommandLineOption cast(QStringLiteral("cast"), QStringLiteral("Share to the device at this address without the window."), QStringLiteral("ip"));
    QCommandLineOption test(QStringLiteral("test"), QStringLiteral("Send a test picture with a clock instead of the screen."));
    parser.addOptions({hidden, list, cast, test});
    parser.process(app);

    if (parser.isSet(list))
        return listDevices(app, 8);

    Backend backend;
    backend.setTestPattern(parser.isSet(test));

    if (parser.isSet(cast)) {
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &backend, &Backend::stop);
        return castTo(app, backend, parser.value(cast));
    }

    // Only one Ktelly at a time: a second launch shows the window of the first.
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.registerService(DBUS_NAME)) {
        auto msg = QDBusMessage::createMethodCall(DBUS_NAME, QStringLiteral("/"), DBUS_NAME, QStringLiteral("Show"));
        bus.call(msg, QDBus::Block, 3000);
        return 0;
    }

    Tray tray(&backend);
    Activator activator(&tray);
    bus.registerObject(QStringLiteral("/"), &activator, QDBusConnection::ExportScriptableSlots);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("ktelly"), &backend);
    engine.loadFromModule("io.github.ktelly", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    tray.setWindow(window);
    if (!parser.isSet(hidden))
        tray.showWindow();

    QObject::connect(&app, &QCoreApplication::aboutToQuit, &backend, &Backend::stop);
    backend.search();
    return app.exec();
}

#include "main.moc"
