// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "discovery.h"
#include "mediainfo.h"
#include "wfdiscovery.h"

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include <memory>

class FileServer;
class Portal;
class Player;
class Stream;
class MiracastSession;
struct MiracastFormat;
struct Media;
struct StreamOptions;

// Everything the window and the tray share: the device list and the casting state.
class Backend : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchingChanged)
    Q_PROPERTY(bool idle READ idle NOTIFY stateChanged)
    Q_PROPERTY(bool sharing READ sharing NOTIFY stateChanged)
    Q_PROPERTY(QString message READ message NOTIFY stateChanged)
    Q_PROPERTY(bool messageIsWarning READ messageIsWarning NOTIFY stateChanged)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY stateChanged)
    Q_PROPERTY(bool rememberChoice READ rememberChoice WRITE setRememberChoice NOTIFY rememberChoiceChanged)
    // Video settings, used from the next share on.
    Q_PROPERTY(QVariantList encoders READ encoders CONSTANT)
    Q_PROPERTY(QString encoder READ encoder WRITE setEncoder NOTIFY videoSettingsChanged)
    Q_PROPERTY(int frameRate READ frameRate WRITE setFrameRate NOTIFY videoSettingsChanged)
    Q_PROPERTY(int quality READ quality WRITE setQuality NOTIFY videoSettingsChanged)
    Q_PROPERTY(bool debugLog READ debugLog WRITE setDebugLog NOTIFY debugLogChanged)
    Q_PROPERTY(QString logPath READ logPath CONSTANT)
    Q_PROPERTY(bool miracast READ miracast WRITE setMiracast NOTIFY miracastChanged)
    Q_PROPERTY(bool miracastAvailable READ miracastAvailable CONSTANT)
    Q_PROPERTY(QVariantList miracastDevices READ miracastDevices NOTIFY miracastChanged)
    // Playing a file instead of sharing the screen.
    Q_PROPERTY(bool playingFile READ playingFile NOTIFY stateChanged)
    Q_PROPERTY(QString mediaTitle READ mediaTitle NOTIFY stateChanged)
    Q_PROPERTY(bool canSeek READ canSeek NOTIFY stateChanged)
    Q_PROPERTY(qint64 position READ position NOTIFY progressChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY progressChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY progressChanged)
    // The files to play one after another, by name, and which one is playing.
    Q_PROPERTY(QStringList queue READ queue NOTIFY queueChanged)
    Q_PROPERTY(int queueIndex READ queueIndex NOTIFY queueChanged)
    // Files opened with Telly from the file manager, waiting for the user to pick a screen.
    Q_PROPERTY(QList<QUrl> offeredFiles READ offeredFiles NOTIFY offeredFilesChanged)

public:
    enum class State {
        Idle,
        Picking, // the screen picker is open
        Connecting, // waiting for the screen to start playing
        Sharing,
    };
    Q_ENUM(State)

    // keepDevices: load and save the device list. The command line modes leave it alone.
    explicit Backend(bool keepDevices = true, QObject *parent = nullptr);
    ~Backend() override;

    QVariantList devices() const;
    int deviceCount() const
    {
        return int(m_devices.size());
    }
    Device device(int index) const
    {
        return m_devices.value(index);
    }
    bool isOnline(int index) const;
    bool searching() const
    {
        return m_discovery.searching();
    }
    State state() const
    {
        return m_state;
    }
    bool idle() const
    {
        return m_state == State::Idle;
    }
    // The Miracast TV whose name contains target or whose address is target, or -1.
    int miracastIndexOf(const QString &target) const
    {
        for (int i = 0; i < m_miracastPeers.size(); ++i) {
            const MiracastPeer &p = m_miracastPeers.at(i);
            if (p.hwAddress.compare(target, Qt::CaseInsensitive) == 0 || p.name.contains(target, Qt::CaseInsensitive))
                return i;
        }
        return -1;
    }
    bool sharing() const
    {
        return m_state == State::Sharing;
    }
    // A stable name for the state, used by the D-Bus interface: idle, picking, connecting or casting.
    QString stateName() const;
    QString message() const
    {
        return m_message;
    }
    bool messageIsWarning() const
    {
        return m_warning;
    }
    QString deviceName() const
    {
        return m_current.name;
    }
    bool rememberChoice() const;
    void setRememberChoice(bool on);

    // The installed H.264 encoders, fastest first, each as {id, name, hardware}.
    QVariantList encoders() const;
    // The encoder to try first, empty for the fastest one that works.
    QString encoder() const;
    void setEncoder(const QString &id);
    // 30 or 60 frames a second.
    int frameRate() const;
    void setFrameRate(int fps);
    enum Quality {
        Low, // for weak Wi-Fi
        Balanced,
        High,
    };
    Q_ENUM(Quality)
    int quality() const;
    void setQuality(int quality);

    // Saving a debug log, to attach to a bug report. Stays on for the next starts until turned off.
    bool debugLog() const;
    void setDebugLog(bool on);
    QString logPath() const;
    // Whether the settings ask for a debug log, for the start of the app.
    static bool debugLogWanted();

    // Experimental: find Miracast TVs over Wi-Fi Direct. They are listed, sharing to them comes later.
    bool miracast() const;
    void setMiracast(bool on);
    bool miracastAvailable() const
    {
        return m_miracast.isAvailable();
    }
    QVariantList miracastDevices() const;

    bool playingFile() const
    {
        return m_fileMode;
    }
    QString mediaTitle() const;
    // A file played as it is, so the screen can skip around in it.
    bool canSeek() const
    {
        return m_fileMode && !m_converting && m_state == State::Sharing;
    }
    qint64 position() const
    {
        return m_position;
    }
    qint64 duration() const
    {
        return m_duration;
    }
    bool paused() const
    {
        return m_paused;
    }
    QStringList queue() const;
    int queueIndex() const
    {
        return m_queueIndex;
    }
    QList<QUrl> offeredFiles() const
    {
        return m_offeredFiles;
    }
    void offerFiles(const QList<QUrl> &files);
    // The window took the offered files.
    Q_INVOKABLE void clearOfferedFiles();

    // Subtitles found next to a video, for the window to show. Empty when there are none.
    Q_INVOKABLE QUrl subtitlesFor(const QUrl &file) const;

    // Used by --test: stream a test pattern instead of asking for the screen.
    void setTestPattern(bool on)
    {
        m_testPattern = on;
    }

public Q_SLOTS:
    void search();
    void addAddress(const QString &text);
    void forget(int index);
    void cast(int index);
    // Share the screen to a Miracast TV from miracastDevices.
    void castMiracast(int index);
    // Looks for Miracast TVs even when the setting is off, for telly --miracast.
    void searchMiracast();
    // For tests with TELLY_MIRACAST_LOCAL: lists a pretend Miracast TV with this name.
    void addTestMiracastPeer(const QString &name);
    void stop();
    // Hides the last message, like a warning about sharing that failed.
    void dismissMessage();
    void openLogFolder();
    // Play a video or music file on a screen. subtitles empty finds them next to the file,
    // unless withSubtitles is off.
    void playFile(int index, const QUrl &file, const QUrl &subtitles = {}, bool withSubtitles = true);
    // Play several files one after another. Each gets the subtitles found next to it.
    void playFiles(int index, const QList<QUrl> &files, bool withSubtitles = true);
    // Skip to the next or the previous file of the queue.
    void playNext();
    void playPrevious();
    void setPaused(bool paused);
    void seek(qint64 positionMs);

Q_SIGNALS:
    void devicesChanged();
    void searchingChanged();
    void stateChanged();
    void rememberChoiceChanged();
    void videoSettingsChanged();
    void debugLogChanged();
    void miracastChanged();
    void progressChanged();
    void offeredFilesChanged();
    void queueChanged();
    // The log file was started from the settings; path is empty when it could not be opened.
    void debugLogStarted(const QString &path);
    // Something the user should hear about even when the window is closed.
    void notify(const QString &title, const QString &text);

private Q_SLOTS:
    // Ends Miracast before the computer sleeps, so no Wi-Fi Direct link is left over on wake up.
    void onPrepareForSleep(bool sleeping);

private:
    void addDevice(const Device &dev);
    void save() const;
    void setState(State state, const QString &message = {}, bool warning = false);
    void pickScreen();
    void startStream(int fd, uint node);
    void startMiracast(int fd, uint node);
    void launchStream(const StreamOptions &options, const QString &title);
    Player *makePlayer();
    void startFile(bool convert);
    void onFileInspected(const MediaInfo &info);
    void finishFile(bool completed);
    // Opens the file at this place in the queue, on the screen chosen for it.
    void startQueue(int index, const QList<QUrl> &files, bool withSubtitles, const QString &subtitles);
    void openQueued(int position, const QString &subtitles = {});
    void playQueued(int position);
    void fail(const QString &message);
    // keepFile: a file about to be tried again, converted this time.
    void cleanup(bool keepFile = false);

    Discovery m_discovery;
    WifiDirectDiscovery m_miracast;
    QList<MiracastPeer> m_miracastPeers;
    QList<Device> m_devices;
    QSet<QString> m_online; // locations that answered in this session
    State m_state = State::Idle;
    QString m_message;
    bool m_warning = false;
    Device m_current;
    QPointer<Portal> m_portal;
    QPointer<Stream> m_stream;
    QPointer<MiracastSession> m_wfd;
    QString m_miracastPeer; // NetworkManager path of the Miracast TV we share to
    QPointer<Player> m_player;
    QTimer m_gone; // fires when the screen stopped reading for a while
    bool m_testPattern = false;
    bool m_keepDevices = true;

    // Playing a file
    bool m_fileMode = false;
    bool m_converting = false;
    bool m_fileDone = false; // a converted file was sent to the end
    int m_job = 0; // counts files opened, so a late answer about an old one is ignored
    QString m_filePath;
    QString m_subtitlePath;
    bool m_withSubtitles = true;
    MediaInfo m_info;
    QPointer<FileServer> m_files;
    std::unique_ptr<QTemporaryDir> m_scratch;
    qint64 m_position = 0;
    qint64 m_duration = 0;
    bool m_paused = false;
    QList<QUrl> m_offeredFiles;
    QStringList m_queue; // paths
    int m_queueIndex = -1;
};
