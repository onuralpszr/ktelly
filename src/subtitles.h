// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QString>

// Subtitles that sit next to a video as a file of their own. TVs want them as SRT,
// Google Cast devices as WebVTT, and both in UTF-8.
namespace Subtitles
{

// Whether Ktelly can read this subtitle file, going by its extension.
bool isSupported(const QString &path);

// Subtitles next to a video, like movie.srt or movie.en.srt for movie.mkv. Prefers the
// language of the computer, then a file without a language. Empty when there are none.
QString findFor(const QString &videoPath);

// The language code in a name like movie.tr.srt, or empty.
QString languageOf(const QString &subtitlePath);

// Turns the bytes of a subtitle file into text. Files without a byte order mark that are not
// valid UTF-8 are read with the Windows code page that goes with language, like
// windows-1254 for Turkish, which is what most such files use.
QString decode(const QByteArray &data, const QString &language);

// Reads a subtitle file, see decode(). Empty with error set when it cannot be read.
QString read(const QString &path, QString *error = nullptr);

// Converts SRT or WebVTT text to SRT.
QString toSrt(const QString &text);
// Converts SRT or WebVTT text to WebVTT.
QString toVtt(const QString &text);

} // namespace Subtitles
