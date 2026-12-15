// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QStringList>

// What a screen is asked to play.
struct Media {
    QString url;
    QString title;
    // MIME types for it, best first; DLNA TVs get the first one they say they take.
    QStringList mimeTypes{QStringLiteral("video/mpeg")};
    // The screen stream: endless, no skipping. A file has a length and can be skipped through.
    bool live = true;
    bool video = true;
    qint64 size = -1;
    qint64 durationMs = 0;
    // Subtitles as SRT for DLNA TVs and WebVTT for Cast devices, empty for none.
    QString srtUrl;
    QString vttUrl;
    QString subtitleLanguage;
};

// Something that tells a screen to play our stream: a DLNA renderer or a Cast device.
class Player : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    // Start playing. Ends with done().
    virtual void play(const Media &media) = 0;
    // Ask the screen to stop. The object should live a few seconds more so the request goes out.
    virtual void stop() = 0;
    // For files: pause or go on, and jump to a time.
    virtual void setPaused(bool paused) = 0;
    virtual void seek(qint64 positionMs) = 0;

Q_SIGNALS:
    void done(bool ok, const QString &error);
    // The screen stopped on its own, for example someone closed it from a phone or remote,
    // or a file played to its end.
    void ended();
    // For files: where the screen is in it, from time to time.
    void progress(qint64 positionMs, qint64 durationMs, bool paused);
};
