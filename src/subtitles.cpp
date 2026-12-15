// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "subtitles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QStringDecoder>

#include <KLocalizedString>

namespace
{

const QStringList EXTENSIONS = {QStringLiteral("srt"), QStringLiteral("vtt")};

// Subtitle files larger than this are not subtitles.
constexpr qint64 MAX_SIZE = 8 * 1024 * 1024;

// The code page that subtitle files in a language usually come in when they are not UTF-8.
const char *codePageFor(const QString &language)
{
    static const QHash<QString, const char *> pages{
        {QStringLiteral("tr"), "windows-1254"}, {QStringLiteral("az"), "windows-1254"}, {QStringLiteral("el"), "windows-1253"},
        {QStringLiteral("ru"), "windows-1251"}, {QStringLiteral("uk"), "windows-1251"}, {QStringLiteral("bg"), "windows-1251"},
        {QStringLiteral("sr"), "windows-1251"}, {QStringLiteral("mk"), "windows-1251"}, {QStringLiteral("be"), "windows-1251"},
        {QStringLiteral("pl"), "windows-1250"}, {QStringLiteral("cs"), "windows-1250"}, {QStringLiteral("sk"), "windows-1250"},
        {QStringLiteral("hu"), "windows-1250"}, {QStringLiteral("ro"), "windows-1250"}, {QStringLiteral("hr"), "windows-1250"},
        {QStringLiteral("sl"), "windows-1250"}, {QStringLiteral("bs"), "windows-1250"}, {QStringLiteral("ar"), "windows-1256"},
        {QStringLiteral("fa"), "windows-1256"}, {QStringLiteral("he"), "windows-1255"}, {QStringLiteral("lt"), "windows-1257"},
        {QStringLiteral("lv"), "windows-1257"}, {QStringLiteral("et"), "windows-1257"}, {QStringLiteral("vi"), "windows-1258"},
        {QStringLiteral("th"), "windows-874"},  {QStringLiteral("zh"), "gb18030"},      {QStringLiteral("ja"), "shift_jis"},
        {QStringLiteral("ko"), "euc-kr"},
    };
    return pages.value(language, "windows-1252");
}

QString systemLanguage()
{
    return QLocale().name().section(QLatin1Char('_'), 0, 0);
}

// A cue timing line, in SRT (00:01:02,500) or WebVTT (01:02.500 or 00:01:02.500) form,
// with optional WebVTT cue settings after it.
const QRegularExpression &timing()
{
    static const QRegularExpression re(QStringLiteral(R"(^\s*((?:\d+:)?\d{1,2}:\d{2})[,.](\d{1,3})\s*-->\s*((?:\d+:)?\d{1,2}:\d{2})[,.](\d{1,3}))"));
    return re;
}

// 1:02 or 00:01:02 with its milliseconds, as SRT or WebVTT wants it: hours always there.
QString timestamp(const QString &clock, const QString &millis, QChar separator)
{
    QStringList parts = clock.split(QLatin1Char(':'));
    while (parts.size() < 3)
        parts.prepend(QStringLiteral("0"));
    return QStringLiteral("%1:%2:%3%4%5")
        .arg(parts[0].toInt(), 2, 10, QLatin1Char('0'))
        .arg(parts[1].toInt(), 2, 10, QLatin1Char('0'))
        .arg(parts[2].toInt(), 2, 10, QLatin1Char('0'))
        .arg(separator)
        .arg(millis.leftJustified(3, QLatin1Char('0')));
}

struct Cue {
    QString start;
    QString startMs;
    QString end;
    QString endMs;
    QStringList lines;
};

// Splits SRT or WebVTT text into cues, skipping numbers, the WebVTT header and its
// NOTE, STYLE and REGION blocks.
QList<Cue> parse(const QString &text)
{
    QString t = text;
    t.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(QLatin1Char('\r'), QLatin1Char('\n'));
    if (t.startsWith(QChar(0xfeff)))
        t.remove(0, 1);

    QList<Cue> cues;
    const QStringList blocks = t.split(QRegularExpression(QStringLiteral("\n[ \t]*\n")), Qt::SkipEmptyParts);
    for (const QString &block : blocks) {
        QStringList lines = block.split(QLatin1Char('\n'));
        while (!lines.isEmpty() && lines.first().trimmed().isEmpty())
            lines.removeFirst();
        // The timing line is the first or, after a number or cue name, the second line.
        int at = -1;
        for (int i = 0; i < std::min<qsizetype>(2, lines.size()); ++i) {
            if (timing().match(lines[i]).hasMatch()) {
                at = i;
                break;
            }
        }
        if (at < 0)
            continue; // the header, a NOTE or STYLE block, or something broken
        const auto m = timing().match(lines[at]);
        Cue cue{m.captured(1), m.captured(2), m.captured(3), m.captured(4), lines.mid(at + 1)};
        while (!cue.lines.isEmpty() && cue.lines.last().trimmed().isEmpty())
            cue.lines.removeLast();
        if (!cue.lines.isEmpty())
            cues.append(cue);
    }
    return cues;
}

} // namespace

namespace Subtitles
{

bool isSupported(const QString &path)
{
    return EXTENSIONS.contains(QFileInfo(path).suffix().toLower());
}

QString languageOf(const QString &subtitlePath)
{
    // movie.tr.srt or movie.pt-BR.srt
    const QString base = QFileInfo(subtitlePath).completeBaseName();
    static const QRegularExpression code(QStringLiteral(R"(\.([A-Za-z]{2,3})(?:[-_][A-Za-z]{2})?$)"));
    const auto m = code.match(base);
    return m.hasMatch() ? m.captured(1).toLower() : QString();
}

QString findFor(const QString &videoPath)
{
    const QFileInfo video(videoPath);
    const QString base = video.completeBaseName();
    QStringList filters;
    for (const QString &ext : EXTENSIONS)
        filters << base + QStringLiteral(".*") + ext << base + QLatin1Char('.') + ext;
    // Square brackets in names like "Movie [1080p]" would otherwise be read as patterns.
    for (QString &f : filters)
        f.replace(QLatin1Char('['), QStringLiteral("[[]"));
    const QFileInfoList found = video.dir().entryInfoList(filters, QDir::Files | QDir::Readable, QDir::Name);

    const QString mine = systemLanguage();
    QString plain;
    QString english;
    QString any;
    for (const QFileInfo &f : found) {
        if (!isSupported(f.filePath()))
            continue;
        const QString rest = f.completeBaseName().mid(base.size());
        if (rest.isEmpty() && plain.isEmpty())
            plain = f.filePath();
        else if (!rest.startsWith(QLatin1Char('.')))
            continue; // movie2.srt belongs to another video
        const QString lang = languageOf(f.filePath());
        if (!lang.isEmpty() && lang == mine)
            return f.filePath();
        if (lang == QLatin1String("en") || lang == QLatin1String("eng"))
            english = f.filePath();
        if (any.isEmpty())
            any = f.filePath();
    }
    if (!plain.isEmpty())
        return plain;
    return english.isEmpty() ? any : english;
}

QString decode(const QByteArray &data, const QString &language)
{
    if (data.startsWith("\xef\xbb\xbf"))
        return QString::fromUtf8(data.mid(3));
    if (data.startsWith("\xff\xfe") || data.startsWith("\xfe\xff")) {
        QStringDecoder utf16(QStringDecoder::Utf16);
        return utf16.decode(data);
    }
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString text = utf8.decode(data);
    if (!utf8.hasError())
        return text;
    QStringDecoder legacy(codePageFor(language.isEmpty() ? systemLanguage() : language));
    if (!legacy.isValid())
        legacy = QStringDecoder(QStringDecoder::Latin1);
    return legacy.decode(data);
}

QString read(const QString &path, QString *error)
{
    QFile file(path);
    if (file.size() > MAX_SIZE) {
        if (error)
            *error = i18n("The subtitle file is too large");
        return {};
    }
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = file.errorString();
        return {};
    }
    const QString text = decode(file.readAll(), languageOf(path));
    if (parse(text).isEmpty()) {
        if (error)
            *error = i18n("No subtitles found in %1", QFileInfo(path).fileName());
        return {};
    }
    return text;
}

QString toSrt(const QString &text)
{
    QString out;
    int n = 0;
    for (const Cue &cue : parse(text)) {
        QStringList lines = cue.lines;
        // TVs show WebVTT voice and class tags as text; keep the plain words and <i>, <b>, <u>.
        static const QRegularExpression tags(QStringLiteral(R"(</?(?:c|v|lang|ruby|rt)(?:[.\s][^>]*)?>|<\d+:\d{2}[^>]*>)"));
        for (QString &l : lines)
            l.remove(tags);
        out += QStringLiteral("%1\n%2 --> %3\n%4\n\n")
                   .arg(++n)
                   .arg(timestamp(cue.start, cue.startMs, QLatin1Char(',')), timestamp(cue.end, cue.endMs, QLatin1Char(',')), lines.join(QLatin1Char('\n')));
    }
    return out;
}

QString toVtt(const QString &text)
{
    QString out = QStringLiteral("WEBVTT\n\n");
    for (const Cue &cue : parse(text)) {
        // A line that is only "-->" text or empty would end the cue early in WebVTT.
        QStringList lines;
        for (const QString &l : cue.lines) {
            if (!l.trimmed().isEmpty())
                lines << QString(l).replace(QStringLiteral("-->"), QStringLiteral("->"));
        }
        out += QStringLiteral("%1 --> %2\n%3\n\n")
                   .arg(timestamp(cue.start, cue.startMs, QLatin1Char('.')), timestamp(cue.end, cue.endMs, QLatin1Char('.')), lines.join(QLatin1Char('\n')));
    }
    return out;
}

} // namespace Subtitles
