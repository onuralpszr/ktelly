// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend.h"
#include "castplayer.h"
#include "logging.h"
#include "portal.h"
#include "renderer.h"
#include "stream.h"

#include <QUrl>

#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>

#include <algorithm>

namespace
{

constexpr int SEARCH_SECONDS = 20;
// The screen may close and reopen the stream while it starts, so wait before calling it gone.
constexpr int GONE_AFTER_MS = 8000;

// ~/.config/ktellyrc
KConfigGroup group(const QString &name)
{
    return KSharedConfig::openConfig(QStringLiteral("ktellyrc"))->group(name);
}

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
        if (m_state == State::Sharing)
            fail(i18n("%1 stopped playing", m_current.name));
    });

    // Devices from earlier sessions show up at once, so the tray works before a search ends.
    if (!m_keepDevices)
        return;
    const KConfigGroup devices = group(QStringLiteral("Devices"));
    QStringList ids = devices.groupList();
    std::sort(ids.begin(), ids.end(), [](const QString &a, const QString &b) {
        return a.toInt() < b.toInt();
    });
    for (const QString &id : std::as_const(ids)) {
        const KConfigGroup g = devices.group(id);
        Device d;
        d.name = g.readEntry("Name");
        d.address = g.readEntry("Address");
        d.location = g.readEntry("Location");
        d.control = g.readEntry("Control");
        d.model = g.readEntry("Model");
        d.icon = g.readEntry("Icon", QStringLiteral("video-display"));
        if (!d.location.isEmpty() && !d.control.isEmpty())
            m_devices.append(d);
    }
}

Backend::~Backend()
{
    cleanup();
}

QString Backend::stateName() const
{
    switch (m_state) {
    case State::Idle:
        return QStringLiteral("idle");
    case State::Picking:
        return QStringLiteral("picking");
    case State::Connecting:
        return QStringLiteral("connecting");
    case State::Sharing:
        return QStringLiteral("casting");
    }
    return {};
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
    return group(QStringLiteral("Sharing")).readEntry("RememberChoice", false);
}

void Backend::setRememberChoice(bool on)
{
    KConfigGroup sharing = group(QStringLiteral("Sharing"));
    sharing.writeEntry("RememberChoice", on);
    if (!on)
        sharing.deleteEntry("RestoreToken");
    sharing.sync();
    Q_EMIT rememberChoiceChanged();
}

QVariantList Backend::encoders() const
{
    QVariantList list = Stream::encoders();
    for (QVariant &v : list) {
        QVariantMap e = v.toMap();
        const QString id = e.value(QStringLiteral("id")).toString();
        if (id == QLatin1String("vah264lpenc"))
            e[QStringLiteral("name")] = i18n("Intel graphics, low power");
        else if (id == QLatin1String("vah264enc"))
            e[QStringLiteral("name")] = i18n("Graphics card (VA-API)");
        else if (id == QLatin1String("nvh264enc"))
            e[QStringLiteral("name")] = i18n("NVIDIA graphics card");
        else if (id == QLatin1String("x264enc"))
            e[QStringLiteral("name")] = i18n("x264, on the processor");
        else if (id == QLatin1String("openh264enc"))
            e[QStringLiteral("name")] = i18n("OpenH264, on the processor");
        v = e;
    }
    return list;
}

QString Backend::encoder() const
{
    return group(QStringLiteral("Video")).readEntry("Encoder", QString());
}

void Backend::setEncoder(const QString &id)
{
    KConfigGroup video = group(QStringLiteral("Video"));
    video.writeEntry("Encoder", id);
    video.sync();
    Q_EMIT videoSettingsChanged();
}

int Backend::frameRate() const
{
    return group(QStringLiteral("Video")).readEntry("FrameRate", 30) > 30 ? 60 : 30;
}

void Backend::setFrameRate(int fps)
{
    KConfigGroup video = group(QStringLiteral("Video"));
    video.writeEntry("FrameRate", fps > 30 ? 60 : 30);
    video.sync();
    Q_EMIT videoSettingsChanged();
}

int Backend::quality() const
{
    return std::clamp(group(QStringLiteral("Video")).readEntry("Quality", int(Balanced)), int(Low), int(High));
}

void Backend::setQuality(int quality)
{
    KConfigGroup video = group(QStringLiteral("Video"));
    video.writeEntry("Quality", std::clamp(quality, int(Low), int(High)));
    video.sync();
    Q_EMIT videoSettingsChanged();
}

bool Backend::debugLog() const
{
    return DebugLog::isOn();
}

void Backend::setDebugLog(bool on)
{
    KConfigGroup debug = group(QStringLiteral("Debug"));
    debug.writeEntry("SaveLog", on);
    debug.sync();
    if (on == DebugLog::isOn())
        return;
    if (on) {
        const QString path = DebugLog::start();
        DebugLog::forwardGStreamer();
        Q_EMIT debugLogStarted(path);
    } else {
        qCInfo(KTELLY_APP) << "debug log turned off";
        DebugLog::stop();
    }
    Q_EMIT debugLogChanged();
}

QString Backend::logPath() const
{
    return DebugLog::path();
}

bool Backend::debugLogWanted()
{
    return group(QStringLiteral("Debug")).readEntry("SaveLog", false);
}

void Backend::openLogFolder()
{
    DebugLog::showInFileManager();
}

void Backend::save() const
{
    if (!m_keepDevices)
        return;
    KConfigGroup devices = group(QStringLiteral("Devices"));
    devices.deleteGroup();
    for (int i = 0; i < m_devices.size(); ++i) {
        const Device &d = m_devices[i];
        KConfigGroup g = devices.group(QString::number(i));
        g.writeEntry("Name", d.name);
        g.writeEntry("Address", d.address);
        g.writeEntry("Location", d.location);
        g.writeEntry("Control", d.control);
        g.writeEntry("Model", d.model);
        g.writeEntry("Icon", d.icon);
    }
    devices.sync();
}

void Backend::setState(State state, const QString &message, bool warning)
{
    if (state != m_state)
        qCDebug(KTELLY_APP) << "state" << state << message;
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
    // cast://address[:port] adds a Google Cast device straight away, for networks where
    // the search cannot find it.
    const QUrl url(text.trimmed());
    if (url.scheme() == QLatin1String("cast") && !url.host().isEmpty()) {
        Device dev;
        dev.address = url.host();
        dev.location = QStringLiteral("cast://%1:%2").arg(url.host()).arg(url.port(Cast::DefaultPort));
        dev.control = dev.location;
        dev.name = url.host();
        dev.model = QStringLiteral("Google Cast");
        dev.icon = QStringLiteral("video-display");
        addDevice(dev);
        setState(m_state);
        return;
    }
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
    if (m_state != State::Idle || index < 0 || index >= m_devices.size())
        return;
    m_current = m_devices[index];
    DebugLog::setDevice(m_current.name + QLatin1Char(' ') + m_current.address);
    qCInfo(KTELLY_APP).noquote() << "sharing to" << m_current.name << m_current.model << m_current.location;

    if (m_testPattern) {
        startStream(-1, 0);
        return;
    }
    setState(State::Picking, i18n("Choose what to show on %1", m_current.name));
    m_portal = new Portal(this);
    connect(m_portal, &Portal::ready, this, [this](int fd, uint node, const QString &token) {
        if (rememberChoice() && !token.isEmpty()) {
            KConfigGroup sharing = group(QStringLiteral("Sharing"));
            sharing.writeEntry("RestoreToken", token);
            sharing.sync();
        }
        startStream(fd, node);
    });
    connect(m_portal, &Portal::failed, this, [this](bool cancelled, const QString &error) {
        if (cancelled) {
            cleanup();
            setState(State::Idle);
        } else {
            fail(i18n("Screen sharing failed: %1", error));
        }
    });
    const bool remember = rememberChoice();
    m_portal->start(remember ? group(QStringLiteral("Sharing")).readEntry("RestoreToken") : QString(), remember);
}

void Backend::startStream(int fd, uint node)
{
    setState(State::Connecting, i18n("Connecting to %1...", m_current.name));

    StreamOptions options;
    options.pipewireFd = fd;
    options.pipewireNode = node;
    options.audio = true;
    options.hls = m_current.isCast();
    options.encoder = encoder();
    options.fps = frameRate();
    // kbit/s at 30 frames a second; 60 needs about half as much again for the same picture.
    const int kbps[] = {4000, 8000, 14000};
    options.bitrate = kbps[quality()] * (options.fps > 30 ? 3 : 2) / 2;
    m_stream = new Stream(options, this);
    connect(m_stream, &Stream::failed, this, [this](const QString &error) {
        fail(error);
    });
    connect(m_stream, &Stream::viewerOpened, this, [this] {
        m_gone.stop();
        // Some screens open the stream before they answer Play, or never answer it at all.
        if (m_state == State::Connecting)
            setState(State::Sharing, i18n("Showing on %1", m_current.name));
    });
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
    const QString url = QStringLiteral("http://%1:%2%3").arg(local).arg(m_stream->port()).arg(m_stream->path());
    qCInfo(KTELLY_APP) << "streaming at" << url;

    if (m_current.isCast()) {
        const QUrl cast(m_current.location);
        auto *player = new CastPlayer(cast.host(), quint16(cast.port(Cast::DefaultPort)), this);
        // The Cast player opens while the first segments are made, and gets the video once they are.
        connect(m_stream, &Stream::mediaReady, player, &CastPlayer::setMediaReady);
        m_player = player;
    } else {
        m_player = new Renderer(m_current.control, this);
    }
    connect(m_player, &Player::ended, this, [this] {
        fail(i18n("%1 stopped playing", m_current.name));
    });
    connect(m_player, &Player::done, this, [this](bool ok, const QString &error) {
        if (!ok && m_stream && m_stream->viewerCount() > 0) {
            qCWarning(KTELLY_RENDERER) << "the screen is playing even though Play failed:" << error;
            return;
        }
        if (!ok) {
            fail(i18n("%1 did not start playing: %2", m_current.name, error));
            return;
        }
        if (m_state != State::Sharing)
            setState(State::Sharing, i18n("Showing on %1", m_current.name));
        // If the screen never opens the stream, treat it like it stopped.
        if (m_stream && m_stream->viewerCount() == 0)
            m_gone.start();
    });
    m_player->play(url, QStringLiteral("Ktelly"));
}

void Backend::fail(const QString &message)
{
    qCWarning(KTELLY_APP).noquote() << message;
    if (m_player)
        m_player->stop();
    cleanup();
    setState(State::Idle, message, true);
    Q_EMIT notify(i18n("Ktelly"), message);
}

void Backend::stop()
{
    if (m_state == State::Idle)
        return;
    if (m_player)
        m_player->stop();
    cleanup();
    setState(State::Idle);
}

void Backend::cleanup()
{
    m_gone.stop();
    DebugLog::setDevice({});
    if (m_stream) {
        m_stream->stop();
        m_stream->deleteLater();
    }
    if (m_portal) {
        m_portal->close();
        m_portal->deleteLater();
    }
    // The player lives a moment longer so its stop request can go out.
    if (m_player) {
        Player *p = m_player;
        p->disconnect(this);
        QTimer::singleShot(10000, p, &QObject::deleteLater);
        m_player = nullptr;
    }
}
