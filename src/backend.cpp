// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend.h"
#include "portal.h"
#include "renderer.h"
#include "stream.h"

#include <QSettings>
#include <QStandardPaths>
#include <QUrl>

#include <KLocalizedString>

namespace
{

constexpr int SEARCH_SECONDS = 20;
// The screen may close and reopen the stream while it starts, so wait before calling it gone.
constexpr int GONE_AFTER_MS = 8000;

// ~/.config/ktellyrc, a plain text file like other KDE apps use.
std::unique_ptr<QSettings> settings()
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/ktellyrc");
    return std::make_unique<QSettings>(path, QSettings::IniFormat);
}

const QStringList DEVICE_KEYS =
    {QStringLiteral("name"), QStringLiteral("address"), QStringLiteral("location"), QStringLiteral("control"), QStringLiteral("model"), QStringLiteral("icon")};

QString hostOf(const QString &text)
{
    const QString t = text.trimmed();
    const QUrl url = QUrl::fromUserInput(t.contains(QLatin1String("://")) ? t : QStringLiteral("http://") + t);
    return url.host().isEmpty() ? t : url.host();
}

} // namespace

Backend::Backend(bool keepDevices, QObject *parent)
    : QObject(parent)
    , m_keepDevices(keepDevices)
{
    connect(&m_discovery, &Discovery::found, this, &Backend::addDevice);
    connect(&m_discovery, &Discovery::searchingChanged, this, &Backend::searchingChanged);
    connect(&m_discovery, &Discovery::lookupDone, this, [this](bool ok, const Device &dev, const QString &ip) {
        if (ok) {
            addDevice(dev);
            setState(m_state);
        } else {
            setState(m_state, i18n("Nothing answered at %1. Check the address and that the device is on.", ip), true);
        }
    });

    m_gone.setSingleShot(true);
    m_gone.setInterval(GONE_AFTER_MS);
    connect(&m_gone, &QTimer::timeout, this, [this] {
        if (m_state == QLatin1String("casting"))
            fail(i18n("%1 stopped playing", m_current.name));
    });

    // Devices from earlier sessions show up at once, so the tray works before a search ends.
    if (!m_keepDevices)
        return;
    auto config = settings();
    const int count = config->beginReadArray(QStringLiteral("Devices"));
    for (int i = 0; i < count; ++i) {
        config->setArrayIndex(i);
        QVariantMap m;
        for (const QString &key : DEVICE_KEYS)
            m.insert(key, config->value(key));
        const Device d = Device::fromMap(m);
        if (!d.location.isEmpty() && !d.control.isEmpty())
            m_devices.append(d);
    }
    config->endArray();
}

Backend::~Backend()
{
    cleanup();
}

QVariantList Backend::devices() const
{
    QVariantList list;
    for (const Device &d : m_devices) {
        QVariantMap m = d.toMap();
        m.insert(QStringLiteral("online"), m_online.contains(d.location));
        list.append(m);
    }
    return list;
}

bool Backend::isOnline(int index) const
{
    return index >= 0 && index < m_devices.size() && m_online.contains(m_devices[index].location);
}

bool Backend::rememberChoice() const
{
    return settings()->value(QStringLiteral("Sharing/RememberChoice"), false).toBool();
}

void Backend::setRememberChoice(bool on)
{
    auto config = settings();
    config->setValue(QStringLiteral("Sharing/RememberChoice"), on);
    if (!on)
        config->remove(QStringLiteral("Sharing/RestoreToken"));
    Q_EMIT rememberChoiceChanged();
}

void Backend::save() const
{
    if (!m_keepDevices)
        return;
    auto config = settings();
    config->remove(QStringLiteral("Devices"));
    config->beginWriteArray(QStringLiteral("Devices"), int(m_devices.size()));
    for (int i = 0; i < m_devices.size(); ++i) {
        config->setArrayIndex(i);
        const QVariantMap m = m_devices[i].toMap();
        for (const QString &key : DEVICE_KEYS)
            config->setValue(key, m.value(key));
    }
    config->endArray();
}

void Backend::setState(const QString &state, const QString &message, bool warning)
{
    m_state = state;
    m_message = message;
    m_warning = warning;
    Q_EMIT stateChanged();
}

void Backend::search()
{
    if (m_discovery.searching())
        return;
    m_online.clear();
    Q_EMIT devicesChanged();
    m_discovery.search(SEARCH_SECONDS);
}

void Backend::addDevice(const Device &dev)
{
    m_online.insert(dev.location);
    for (Device &d : m_devices) {
        // The same device may come back with a new address or port, so match on name and model too.
        if (d.location == dev.location || (d.name == dev.name && d.model == dev.model)) {
            m_online.remove(d.location);
            d = dev;
            m_online.insert(dev.location);
            save();
            Q_EMIT devicesChanged();
            return;
        }
    }
    m_devices.append(dev);
    save();
    Q_EMIT devicesChanged();
}

void Backend::addAddress(const QString &text)
{
    const QString host = hostOf(text);
    if (host.isEmpty())
        return;
    setState(m_state, i18n("Checking %1...", host));
    m_discovery.lookup(host);
}

void Backend::forget(int index)
{
    if (index < 0 || index >= m_devices.size())
        return;
    m_online.remove(m_devices.takeAt(index).location);
    save();
    Q_EMIT devicesChanged();
}

void Backend::cast(int index)
{
    if (m_state != QLatin1String("idle") || index < 0 || index >= m_devices.size())
        return;
    m_current = m_devices[index];

    if (m_testPattern) {
        startStream(-1, 0);
        return;
    }
    setState(QStringLiteral("picking"), i18n("Choose what to show on %1", m_current.name));
    m_portal = new Portal(this);
    connect(m_portal, &Portal::ready, this, [this](int fd, uint node, const QString &token) {
        if (rememberChoice() && !token.isEmpty())
            settings()->setValue(QStringLiteral("Sharing/RestoreToken"), token);
        startStream(fd, node);
    });
    connect(m_portal, &Portal::failed, this, [this](bool cancelled, const QString &error) {
        if (cancelled) {
            cleanup();
            setState(QStringLiteral("idle"));
        } else {
            fail(i18n("Screen sharing failed: %1", error));
        }
    });
    const bool remember = rememberChoice();
    m_portal->start(remember ? settings()->value(QStringLiteral("Sharing/RestoreToken")).toString() : QString(), remember);
}

void Backend::startStream(int fd, uint node)
{
    setState(QStringLiteral("connecting"), i18n("Connecting to %1...", m_current.name));

    StreamOptions options;
    options.pipewireFd = fd;
    options.pipewireNode = node;
    options.audio = true;
    m_stream = new Stream(options, this);
    connect(m_stream, &Stream::failed, this, [this](const QString &error) {
        fail(error);
    });
    connect(m_stream, &Stream::viewerOpened, &m_gone, qOverload<>(&QTimer::stop));
    connect(m_stream, &Stream::viewerClosed, this, [this] {
        if (m_stream && m_stream->viewerCount() == 0)
            m_gone.start();
    });

    QString error;
    if (!m_stream->start(&error)) {
        fail(i18n("Could not start the video: %1", error));
        return;
    }
    const QString local = Stream::localAddressFor(m_current.address);
    if (local.isEmpty()) {
        fail(i18n("%1 is not reachable from this computer", m_current.name));
        return;
    }
    const QString url = QStringLiteral("http://%1:%2/screen.ts").arg(local).arg(m_stream->port());
    qInfo("streaming at %s", qPrintable(url));

    m_renderer = new Renderer(m_current.control, this);
    connect(m_renderer, &Renderer::done, this, [this](bool ok, const QString &error) {
        if (!ok) {
            fail(i18n("%1 did not start playing: %2", m_current.name, error));
            return;
        }
        setState(QStringLiteral("casting"), i18n("Showing on %1", m_current.name));
        // If the screen never opens the stream, treat it like it stopped.
        if (m_stream && m_stream->viewerCount() == 0)
            m_gone.start();
    });
    m_renderer->play(url, QStringLiteral("Ktelly"));
}

void Backend::fail(const QString &message)
{
    qWarning("%s", qPrintable(message));
    if (m_renderer)
        m_renderer->stop();
    cleanup();
    setState(QStringLiteral("idle"), message, true);
    Q_EMIT notify(i18n("Ktelly"), message);
}

void Backend::stop()
{
    if (m_state == QLatin1String("idle"))
        return;
    if (m_renderer)
        m_renderer->stop();
    cleanup();
    setState(QStringLiteral("idle"));
}

void Backend::cleanup()
{
    m_gone.stop();
    if (m_stream) {
        m_stream->stop();
        m_stream->deleteLater();
    }
    if (m_portal) {
        m_portal->close();
        m_portal->deleteLater();
    }
    // The renderer lives a moment longer so its Stop call can finish.
    if (m_renderer) {
        Renderer *r = m_renderer;
        QTimer::singleShot(10000, r, &QObject::deleteLater);
        m_renderer = nullptr;
    }
}
