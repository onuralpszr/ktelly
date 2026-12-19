// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend.h"
#include "castplayer.h"
#include "fileserver.h"
#include "logging.h"
#include "miracast.h"
#include "portal.h"
#include "renderer.h"
#include "stream.h"
#include "subtitles.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <QUrl>

#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>
#include <kconfig_version.h>

#include <algorithm>
#include <numeric>

namespace
{

constexpr int SEARCH_SECONDS = 20;

// What kind of screen a device is, for its icon and its group in the list, in list order.
enum class Kind {
    Tv,
    Cast,
    Projector,
    Display
};

Kind kindOf(const Device &d)
{
    const QString text = (d.name + QLatin1Char(' ') + d.model).toLower();
    if (d.isCast()) {
        // TVs with Chromecast built in are TVs; the rest are the small boxes behind a TV.
        const bool box = text.contains(QLatin1String("chromecast")) || text.contains(QLatin1String("streamer"));
        return !box && d.icon == QLatin1String("video-television") ? Kind::Tv : Kind::Cast;
    }
    if (d.icon == QLatin1String("video-television"))
        return Kind::Tv;
    if (d.icon == QLatin1String("video-projector"))
        return Kind::Projector;
    return Kind::Display;
}

QString kindName(Kind kind)
{
    switch (kind) {
    case Kind::Tv:
        return QStringLiteral("tv");
    case Kind::Cast:
        return QStringLiteral("cast");
    case Kind::Projector:
        return QStringLiteral("projector");
    case Kind::Display:
        break;
    }
    return QStringLiteral("display");
}
// The screen may close and reopen the stream while it starts, so wait before calling it gone.
constexpr int GONE_AFTER_MS = 8000;

// ~/.config/tellyrc
KConfigGroup group(const QString &name)
{
    return KSharedConfig::openConfig(QStringLiteral("tellyrc"))->group(name);
}

// Writes the settings to disk right away.
void saveNow(KConfigGroup &settings)
{
#if KCONFIG_VERSION >= QT_VERSION_CHECK(6, 33, 0)
    settings.syncNow();
#else
    settings.sync();
#endif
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
    QDBusConnection::systemBus().connect(QStringLiteral("org.freedesktop.login1"),
                                         QStringLiteral("/org/freedesktop/login1"),
                                         QStringLiteral("org.freedesktop.login1.Manager"),
                                         QStringLiteral("PrepareForSleep"),
                                         this,
                                         SLOT(onPrepareForSleep(bool)));
    connect(&m_miracast, &WifiDirectDiscovery::found, this, [this](const MiracastPeer &peer) {
        qCInfo(TELLY_APP) << "Miracast TV found:" << peer.name << peer.model << peer.info.typeName() << "available" << peer.info.available;
        for (MiracastPeer &p : m_miracastPeers) {
            if (p.path == peer.path) {
                p = peer;
                Q_EMIT miracastChanged();
                return;
            }
        }
        m_miracastPeers.append(peer);
        Q_EMIT miracastChanged();
    });
    connect(&m_miracast, &WifiDirectDiscovery::lost, this, [this](const QString &path) {
        m_miracastPeers.removeIf([&path](const MiracastPeer &p) {
            return p.path == path;
        });
        Q_EMIT miracastChanged();
    });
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
        if (m_state == State::Sharing && m_fileMode)
            finishFile(false);
        else if (m_state == State::Sharing)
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
    // TVs first, then Chromecasts and the rest, each group in the order they were found.
    // "index" is the place in m_devices that cast() and the other calls expect.
    QList<int> order(m_devices.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [this](int a, int b) {
        return kindOf(m_devices[a]) < kindOf(m_devices[b]);
    });
    QVariantList list;
    for (int i : std::as_const(order)) {
        const Device &d = m_devices[i];
        QVariantMap m = d.toMap();
        m.insert(QStringLiteral("online"), m_online.contains(d.location));
        m.insert(QStringLiteral("kind"), kindName(kindOf(d)));
        m.insert(QStringLiteral("index"), i);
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
    saveNow(sharing);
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
    saveNow(video);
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
    saveNow(video);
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
    saveNow(video);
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
    saveNow(debug);
    if (on == DebugLog::isOn())
        return;
    if (on) {
        const QString path = DebugLog::start();
        DebugLog::forwardGStreamer();
        Q_EMIT debugLogStarted(path);
    } else {
        qCInfo(TELLY_APP) << "debug log turned off";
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
    saveNow(devices);
}

void Backend::setState(State state, const QString &message, bool warning)
{
    if (state != m_state)
        qCDebug(TELLY_APP) << "state" << state << message;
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
    // Never search over Wi-Fi Direct while a Miracast link is up or being made.
    if (miracast() && !m_wfd)
        m_miracast.search(SEARCH_SECONDS);
}

bool Backend::miracast() const
{
    return m_miracast.isAvailable() && group(QStringLiteral("Experimental")).readEntry("Miracast", false);
}

void Backend::setMiracast(bool on)
{
    KConfigGroup experimental = group(QStringLiteral("Experimental"));
    experimental.writeEntry("Miracast", on);
    saveNow(experimental);
    if (on) {
        if (!m_wfd)
            m_miracast.search(SEARCH_SECONDS);
    } else {
        if (m_wfd)
            stop();
        m_miracast.stop();
        m_miracastPeers.clear();
    }
    Q_EMIT miracastChanged();
}

QVariantList Backend::miracastDevices() const
{
    QVariantList list;
    for (const MiracastPeer &p : m_miracastPeers) {
        list.append(QVariantMap{{QStringLiteral("name"), p.name.isEmpty() ? p.hwAddress : p.name},
                                {QStringLiteral("model"), p.model},
                                {QStringLiteral("address"), p.hwAddress},
                                {QStringLiteral("ready"), p.info.available}});
    }
    return list;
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
    DebugLog::setDevice(m_current.name, m_current.address);
    qCInfo(TELLY_APP).noquote() << "sharing to" << m_current.name << m_current.model << m_current.location;
    pickScreen();
}

void Backend::castMiracast(int index)
{
    if (m_state != State::Idle || index < 0 || index >= m_miracastPeers.size())
        return;
    const MiracastPeer &peer = m_miracastPeers.at(index);
    m_current = Device();
    m_current.name = peer.name.isEmpty() ? peer.hwAddress : peer.name;
    m_current.model = peer.model;
    m_current.address = peer.hwAddress;
    m_current.location = QStringLiteral("miracast:") + peer.hwAddress;
    m_miracastPeer = peer.path;
    // Miracast is experimental: always keep a full log of it, to learn from what each TV does.
    if (!DebugLog::isOn()) {
        const QString path = DebugLog::start();
        DebugLog::forwardGStreamer();
        qCInfo(TELLY_APP).noquote() << "Telly" << QCoreApplication::applicationVersion() << "debug log started for Miracast, saved to" << path;
        Q_EMIT debugLogChanged();
    }
    DebugLog::setDevice(m_current.name, m_current.address);
    qCInfo(TELLY_APP).noquote() << "sharing over Miracast to" << m_current.name << m_current.model << peer.hwAddress;
    pickScreen();
}

void Backend::addTestMiracastPeer(const QString &name)
{
    MiracastPeer peer;
    peer.path = QStringLiteral("/test");
    peer.name = name;
    peer.hwAddress = QStringLiteral("00:00:00:00:00:00");
    peer.model = QStringLiteral("Test TV");
    peer.info.type = WfdDeviceInfo::PrimarySink;
    peer.info.available = true;
    m_miracastPeers.append(peer);
    Q_EMIT miracastChanged();
}

void Backend::searchMiracast()
{
    if (!m_wfd)
        m_miracast.search(SEARCH_SECONDS);
}

void Backend::pickScreen()
{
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
            saveNow(sharing);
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
    if (!m_miracastPeer.isEmpty()) {
        startMiracast(fd, node);
        return;
    }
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
    launchStream(options, QStringLiteral("Telly"));
}

void Backend::startMiracast(int fd, uint node)
{
    setState(State::Connecting, i18n("Connecting to %1 over Wi-Fi Direct...", m_current.name));
    // A search would get in the way of joining the TV.
    m_miracast.stop();
    m_wfd = new MiracastSession(m_miracast.device(), m_miracastPeer, this);
    connect(m_wfd, &MiracastSession::status, this, [this](const QString &text) {
        if (m_state == State::Connecting)
            setState(State::Connecting, i18nc("@info TV name: what happens now", "%1: %2", m_current.name, text));
    });
    connect(m_wfd, &MiracastSession::failed, this, [this](const QString &error) {
        fail(i18n("Could not share to %1: %2", m_current.name, error));
    });
    connect(m_wfd, &MiracastSession::ended, this, [this] {
        fail(i18n("%1 stopped playing", m_current.name));
    });
    connect(m_wfd, &MiracastSession::play, this, [this, fd, node](const QString &host, quint16 port, const MiracastFormat &format) {
        if (m_stream)
            return;
        StreamOptions options;
        options.pipewireFd = fd;
        options.pipewireNode = node;
        options.width = format.width;
        options.height = format.height;
        options.fps = format.fps;
        options.audio = format.audio;
        options.encoder = encoder();
        const int kbps[] = {4000, 8000, 14000};
        options.bitrate = kbps[quality()] * (options.fps > 30 ? 3 : 2) / 2;
        options.rtpHost = host;
        options.rtpPort = port;
        options.baseline = true;
        m_stream = new Stream(options, this);
        connect(m_stream, &Stream::failed, this, [this](const QString &error) {
            fail(error);
        });
        QString error;
        if (!m_stream->start(&error)) {
            fail(i18n("Could not start the video: %1", error));
            return;
        }
        setState(State::Sharing, i18n("Showing on %1", m_current.name));
    });
    m_wfd->start();
}

Player *Backend::makePlayer()
{
    if (m_current.isCast()) {
        const QUrl cast(m_current.location);
        return new CastPlayer(cast.host(), quint16(cast.port(Cast::DefaultPort)), this);
    }
    return new Renderer(m_current.control, this);
}

void Backend::launchStream(const StreamOptions &options, const QString &title)
{
    m_stream = new Stream(options, this);
    connect(m_stream, &Stream::failed, this, [this](const QString &error) {
        fail(error);
    });
    connect(m_stream, &Stream::viewerOpened, this, [this] {
        m_gone.stop();
        // Some screens open the stream before they answer Play, or never answer it at all.
        if (m_state == State::Connecting)
            setState(State::Sharing, m_fileMode ? i18n("Playing %1 on %2", mediaTitle(), m_current.name) : i18n("Showing on %1", m_current.name));
    });
    connect(m_stream, &Stream::viewerClosed, this, [this] {
        if (m_stream && m_stream->viewerCount() == 0)
            m_gone.start();
    });
    // The screen still plays what it has buffered, so give it a moment before saying it ended.
    connect(m_stream, &Stream::finished, this, [this] {
        m_gone.stop();
        m_fileDone = true;
        QTimer::singleShot(5000, this, [this, job = m_job] {
            if (job == m_job && m_fileMode && m_state != State::Idle)
                finishFile(true);
        });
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
    qCInfo(TELLY_APP) << "streaming at" << url;

    m_player = makePlayer();
    if (auto *cast = qobject_cast<CastPlayer *>(m_player.data())) {
        // The Cast player opens while the first segments are made, and gets the video once they are.
        connect(m_stream, &Stream::mediaReady, cast, &CastPlayer::setMediaReady);
    }
    connect(m_player, &Player::ended, this, [this] {
        // A converted file ends on the screen once the last of it was sent.
        if (m_fileMode)
            finishFile(m_fileDone);
        else
            fail(i18n("%1 stopped playing", m_current.name));
    });
    connect(m_player, &Player::done, this, [this](bool ok, const QString &error) {
        if (!ok && m_stream && m_stream->viewerCount() > 0) {
            qCWarning(TELLY_RENDERER) << "the screen is playing even though Play failed:" << error;
            return;
        }
        if (!ok) {
            fail(i18n("%1 did not start playing: %2", m_current.name, error));
            return;
        }
        if (m_state != State::Sharing)
            setState(State::Sharing, m_fileMode ? i18n("Playing %1 on %2", mediaTitle(), m_current.name) : i18n("Showing on %1", m_current.name));
        // If the screen never opens the stream, treat it like it stopped.
        if (m_stream && m_stream->viewerCount() == 0)
            m_gone.start();
    });
    Media media;
    media.url = url;
    media.title = title;
    m_player->play(media);
}

QString Backend::mediaTitle() const
{
    return m_fileMode ? QFileInfo(m_filePath).completeBaseName() : QString();
}

void Backend::offerFiles(const QList<QUrl> &files)
{
    if (files.isEmpty())
        return;
    m_offeredFiles += files;
    Q_EMIT offeredFilesChanged();
}

void Backend::clearOfferedFiles()
{
    if (m_offeredFiles.isEmpty())
        return;
    m_offeredFiles.clear();
    Q_EMIT offeredFilesChanged();
}

QStringList Backend::queue() const
{
    QStringList names;
    for (const QString &path : m_queue)
        names << QFileInfo(path).completeBaseName();
    return names;
}

QUrl Backend::subtitlesFor(const QUrl &file) const
{
    const QString found = file.isLocalFile() ? Subtitles::findFor(file.toLocalFile()) : QString();
    return found.isEmpty() ? QUrl() : QUrl::fromLocalFile(found);
}

void Backend::playFile(int index, const QUrl &file, const QUrl &subtitles, bool withSubtitles)
{
    startQueue(index, {file}, withSubtitles, subtitles.isLocalFile() ? subtitles.toLocalFile() : QString());
}

void Backend::playFiles(int index, const QList<QUrl> &files, bool withSubtitles)
{
    startQueue(index, files, withSubtitles, {});
}

void Backend::startQueue(int index, const QList<QUrl> &files, bool withSubtitles, const QString &subtitles)
{
    if (m_state != State::Idle || index < 0 || index >= m_devices.size())
        return;
    QStringList paths;
    for (const QUrl &file : files) {
        const QString path = file.isLocalFile() ? file.toLocalFile() : file.toString();
        if (QFileInfo(path).isFile())
            paths << path;
        else
            qCWarning(TELLY_APP).noquote() << "leaving out" << path << "as it is not a file";
    }
    if (paths.isEmpty()) {
        setState(State::Idle, i18n("%1 is not a file Telly can open", files.isEmpty() ? QString() : files.constFirst().toString()), true);
        return;
    }
    m_current = m_devices[index];
    DebugLog::setDevice(m_current.name, m_current.address);
    m_queue = paths;
    m_withSubtitles = withSubtitles;
    openQueued(0, subtitles);
}

void Backend::playNext()
{
    if (m_fileMode && m_queueIndex + 1 < m_queue.size())
        playQueued(m_queueIndex + 1);
}

void Backend::playPrevious()
{
    if (m_fileMode && m_queueIndex > 0)
        playQueued(m_queueIndex - 1);
}

void Backend::playQueued(int position)
{
    // The screen stops the file it plays, then gets the next one. Some screens need a moment
    // between the two, or they take the stop for the new file.
    if (m_player)
        m_player->stop();
    const QList<QString> queue = m_queue;
    const Device device = m_current;
    const bool withSubtitles = m_withSubtitles;
    cleanup();
    m_queue = queue;
    m_current = device;
    m_withSubtitles = withSubtitles;
    DebugLog::setDevice(m_current.name, m_current.address);
    m_fileMode = true;
    m_queueIndex = position;
    Q_EMIT queueChanged();
    m_filePath = m_queue.at(position);
    setState(State::Connecting, i18n("Up next: %1", mediaTitle()));
    QTimer::singleShot(1500, this, [this, position, job = m_job] {
        if (job == m_job && m_fileMode && m_queueIndex == position)
            openQueued(position);
    });
}

void Backend::openQueued(int position, const QString &subtitles)
{
    const QString path = m_queue.at(position);
    m_queueIndex = position;
    Q_EMIT queueChanged();
    m_fileMode = true;
    m_converting = false;
    m_fileDone = false;
    m_filePath = path;
    m_subtitlePath = !m_withSubtitles ? QString() : !subtitles.isEmpty() ? subtitles : Subtitles::findFor(path);
    m_position = 0;
    m_duration = 0;
    m_paused = false;
    Q_EMIT progressChanged();
    if (m_queue.size() > 1)
        qCInfo(TELLY_APP).noquote() << "file" << position + 1 << "of" << m_queue.size();
    qCInfo(TELLY_APP).noquote() << "playing" << path << "with subtitles" << (m_subtitlePath.isEmpty() ? QStringLiteral("none") : m_subtitlePath) << "on"
                                << m_current.name << m_current.model << m_current.location;
    setState(State::Connecting, i18n("Opening %1...", mediaTitle()));

    // Looking into the file can take a moment, so it happens on a thread of its own.
    auto info = std::make_shared<MediaInfo>();
    QThread *thread = QThread::create([info, path] {
        *info = MediaInfo::inspect(path);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this, info, job = ++m_job] {
        if (job == m_job && m_fileMode && m_state == State::Connecting)
            onFileInspected(*info);
    });
    thread->start();
}

void Backend::onFileInspected(const MediaInfo &info)
{
    m_info = info;
    if (!info.ok) {
        fail(i18n("Cannot play %1: %2", QFileInfo(m_filePath).fileName(), info.error));
        return;
    }
    m_duration = info.durationMs;
    Q_EMIT progressChanged();
    QString why = info.whyConvert(m_current.isCast());
    if (why.isEmpty() && qEnvironmentVariableIntValue("TELLY_CONVERT") == 1)
        why = QStringLiteral("TELLY_CONVERT=1");
    if (!why.isEmpty())
        qCInfo(TELLY_APP).noquote() << "converting the file for" << m_current.name << "because of" << why;
    startFile(!why.isEmpty());
}

void Backend::startFile(bool convert)
{
    m_converting = convert;
    m_scratch.reset();

    // The subtitles, read once and turned into what each screen wants.
    QString srt;
    if (!m_subtitlePath.isEmpty()) {
        QString error;
        const QString text = Subtitles::read(m_subtitlePath, &error);
        if (text.isEmpty())
            qCWarning(TELLY_APP).noquote() << "playing without subtitles:" << error;
        else
            srt = Subtitles::toSrt(text);
    }

    if (convert) {
        setState(State::Connecting, i18n("Converting %1 for %2...", mediaTitle(), m_current.name));
        StreamOptions options;
        options.file = m_filePath;
        options.fileHasVideo = m_info.hasVideo();
        options.fileDurationMs = m_info.durationMs;
        options.audio = !m_info.audio.isEmpty();
        options.hls = m_current.isCast();
        options.encoder = encoder();
        // Films keep their own frame rate, up to 60.
        options.fps = m_info.fps >= 20 && m_info.fps <= 61 ? int(m_info.fps + 0.5) : 30;
        // A film needs more than the screen to look good, as nearly every frame changes.
        options.bitrate = quality() == Low ? 6000 : quality() == Balanced ? 12000 : 20000;
        if (!srt.isEmpty() && m_info.hasVideo()) {
            // Converting draws the subtitles into the picture, which works on every screen.
            m_scratch = std::make_unique<QTemporaryDir>();
            QFile out(m_scratch->filePath(QStringLiteral("subtitles.srt")));
            if (m_scratch->isValid() && out.open(QIODevice::WriteOnly)) {
                out.write(srt.toUtf8());
                options.subtitleFile = out.fileName();
            }
        }
        launchStream(options, mediaTitle());
        return;
    }

    setState(State::Connecting, i18n("Connecting to %1...", m_current.name));
    const QStringList mimes = m_info.mimeTypes();
    m_files = new FileServer(this);
    QString error;
    if (!m_files->start(m_filePath, mimes.first(), Renderer::fileFeatures(), &error)) {
        fail(i18n("Could not share the file: %1", error));
        return;
    }
    const QString local = Stream::localAddressFor(m_current.address);
    if (local.isEmpty()) {
        fail(i18n("%1 is not reachable from this computer", m_current.name));
        return;
    }
    const QString base = QStringLiteral("http://%1:%2").arg(local).arg(m_files->port());
    m_files->setBase(base);
    connect(m_files, &FileServer::viewerOpened, this, [this] {
        if (m_state == State::Connecting)
            setState(State::Sharing, i18n("Playing %1 on %2", mediaTitle(), m_current.name));
    });

    Media media;
    media.url = base + m_files->path();
    media.title = mediaTitle();
    media.mimeTypes = mimes;
    media.live = false;
    media.video = m_info.hasVideo();
    media.size = QFileInfo(m_filePath).size();
    media.durationMs = m_info.durationMs;
    if (!srt.isEmpty() && media.video) {
        m_files->setSubtitles(srt, Subtitles::toVtt(srt));
        media.srtUrl = base + m_files->subtitlePath(false);
        media.vttUrl = base + m_files->subtitlePath(true);
        media.subtitleLanguage = Subtitles::languageOf(m_subtitlePath);
    }
    qCInfo(TELLY_APP) << "serving the file at" << media.url;

    m_player = makePlayer();
    if (auto *renderer = qobject_cast<Renderer *>(m_player.data()))
        connect(renderer, &Renderer::mimeChosen, m_files, &FileServer::setMime);
    connect(m_player, &Player::progress, this, [this](qint64 position, qint64 duration, bool paused) {
        m_position = position;
        if (duration > 0)
            m_duration = duration;
        m_paused = paused;
        Q_EMIT progressChanged();
    });
    connect(m_player, &Player::ended, this, [this] {
        // Near the end means it played through; earlier, someone stopped it on the screen.
        // The screen says where it is only every second, so a short song needs a few seconds of room.
        finishFile(m_duration > 0 && m_position >= m_duration - std::clamp<qint64>(m_duration / 10, 5000, 30000));
    });
    connect(m_player, &Player::done, this, [this](bool ok, const QString &error) {
        if (!ok) {
            // The screen does not take the file as it is. Converting it works on any screen.
            qCWarning(TELLY_APP).noquote() << m_current.name << "did not play the file as it is:" << error << "- converting it";
            if (m_player)
                m_player->stop();
            cleanup(true);
            startFile(true);
            return;
        }
        if (m_state != State::Sharing)
            setState(State::Sharing, i18n("Playing %1 on %2", mediaTitle(), m_current.name));
    });
    m_player->play(media);
}

void Backend::finishFile(bool completed)
{
    // A file that played through goes on to the next one in the queue.
    if (completed && m_queueIndex + 1 < m_queue.size()) {
        qCInfo(TELLY_APP).noquote() << "finished playing" << mediaTitle() << "- next in the queue";
        playQueued(m_queueIndex + 1);
        return;
    }
    const QString message = completed ? i18n("Finished playing %1", mediaTitle()) : i18n("%1 stopped playing %2", m_current.name, mediaTitle());
    qCInfo(TELLY_APP).noquote() << message;
    if (m_player)
        m_player->stop();
    cleanup();
    setState(State::Idle, message);
}

void Backend::setPaused(bool paused)
{
    if (!canSeek() || !m_player)
        return;
    m_paused = paused;
    Q_EMIT progressChanged();
    m_player->setPaused(paused);
}

void Backend::seek(qint64 positionMs)
{
    if (!canSeek() || !m_player)
        return;
    m_position = std::clamp<qint64>(positionMs, 0, std::max<qint64>(0, m_duration - 1000));
    Q_EMIT progressChanged();
    m_player->seek(m_position);
}

void Backend::fail(const QString &message)
{
    qCWarning(TELLY_APP).noquote() << message;
    if (m_player)
        m_player->stop();
    cleanup();
    setState(State::Idle, message, true);
    Q_EMIT notify(i18n("Telly"), message);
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

void Backend::onPrepareForSleep(bool sleeping)
{
    if (!sleeping)
        return;
    m_miracast.stop();
    if (m_wfd) {
        qCInfo(TELLY_APP) << "the computer goes to sleep, ending Miracast";
        if (m_player)
            m_player->stop();
        cleanup();
        setState(State::Idle, i18n("Sharing to %1 ended because the computer went to sleep", m_current.name));
    }
}

void Backend::dismissMessage()
{
    if (m_state == State::Idle)
        setState(State::Idle);
}

void Backend::cleanup(bool keepFile)
{
    m_gone.stop();
    if (!keepFile) {
        DebugLog::setDevice({});
        if (m_fileMode) {
            m_fileMode = false;
            m_converting = false;
            ++m_job;
            m_scratch.reset();
        }
        if (!m_queue.isEmpty()) {
            m_queue.clear();
            m_queueIndex = -1;
            Q_EMIT queueChanged();
        }
    }
    if (m_files) {
        m_files->stop();
        m_files->deleteLater();
    }
    if (m_stream) {
        m_stream->stop();
        m_stream->deleteLater();
    }
    if (m_wfd) {
        m_wfd->stop();
        m_wfd->disconnect(this);
        m_wfd->deleteLater();
    }
    m_miracastPeer.clear();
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
