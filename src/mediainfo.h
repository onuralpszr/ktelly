// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <QStringList>

// What is inside a video or music file: the container and the codecs of its streams,
// in short names like mkv, h264 and aac.
struct MediaInfo {
    bool ok = false;
    QString error;
    QString container;
    QString video; // empty for music
    QStringList audio;
    qint64 durationMs = 0;
    double fps = 0;
    int width = 0;
    int height = 0;

    bool hasVideo() const
    {
        return !video.isEmpty();
    }

    // Looks into a file. Blocks for up to a few seconds, so run it away from the window.
    static MediaInfo inspect(const QString &path);

    // The MIME types to tell a screen, best first. TVs differ in the name they know for some,
    // like video/x-mkv and video/x-matroska.
    QStringList mimeTypes() const;

    // Why a screen cannot play the file as it is, or empty when it can. cast: a Google Cast
    // device, otherwise a DLNA TV.
    QString whyConvert(bool cast) const;
};
