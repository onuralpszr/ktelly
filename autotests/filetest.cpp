// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fileserver.h"
#include "mediainfo.h"
#include "renderer.h"
#include "subtitles.h"

#include <QFile>
#include <QLocale>
#include <QTemporaryDir>
#include <QTest>

// Playing files: subtitles, byte ranges and what to tell a TV.
class FileTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        // The subtitle search prefers the language of the computer; pick one the tests know.
        QLocale::setDefault(QLocale(QLocale::Japanese, QLocale::Japan));
    }

    void srtBecomesVtt()
    {
        const QString srt = QStringLiteral("1\r\n00:00:01,000 --> 00:00:04,250\r\nHello\r\nthere\r\n\r\n2\r\n01:02:03,5 --> 01:02:04,000\r\n<i>Bye</i>\r\n");
        QCOMPARE(Subtitles::toVtt(srt),
                 QStringLiteral("WEBVTT\n\n00:00:01.000 --> 00:00:04.250\nHello\nthere\n\n01:02:03.500 --> 01:02:04.000\n<i>Bye</i>\n\n"));
    }

    void vttBecomesSrt()
    {
        const QString vtt = QStringLiteral(
            "WEBVTT - a title\n\nNOTE made by hand\n\nSTYLE\n::cue { color: yellow }\n\n"
            "intro\n00:01.000 --> 00:02.500 align:start position:10%\n<v Ann>Hi <c.loud>you</c></v>\n\n"
            "00:00:03.000 --> 00:00:04.000\n<b>Two</b>\n");
        QCOMPARE(Subtitles::toSrt(vtt), QStringLiteral("1\n00:00:01,000 --> 00:00:02,500\nHi you\n\n2\n00:00:03,000 --> 00:00:04,000\n<b>Two</b>\n\n"));
    }

    void brokenCuesAreSkipped()
    {
        const QString srt = QStringLiteral("1\nnot a time\nHello\n\n2\n00:00:01,000 --> 00:00:02,000\n\n3\n00:00:03,000 --> 00:00:04,000\nKept\n");
        QCOMPARE(Subtitles::toSrt(srt), QStringLiteral("1\n00:00:03,000 --> 00:00:04,000\nKept\n\n"));
    }

    void decodesLegacyCodePages()
    {
        // "Güneş ışığı" in windows-1254, as Turkish subtitle files often come.
        const QByteArray turkish("G\xfcne\xfe \xfd\xfe\xfd\xf0\xfd");
        QCOMPARE(Subtitles::decode(turkish, QStringLiteral("tr")), QStringLiteral("Güneş ışığı"));
        // Valid UTF-8 stays UTF-8 whatever the language, with or without a byte order mark.
        QCOMPARE(Subtitles::decode(QByteArray("G\xc3\xbcne\xc5\x9f"), QStringLiteral("tr")), QStringLiteral("Güneş"));
        QCOMPARE(Subtitles::decode(QByteArray("\xef\xbb\xbfOK"), QStringLiteral("tr")), QStringLiteral("OK"));
        // UTF-16 with its byte order mark.
        QCOMPARE(Subtitles::decode(QByteArray("\xff\xfeO\0K\0", 6), {}), QStringLiteral("OK"));
    }

    void languageFromName()
    {
        QCOMPARE(Subtitles::languageOf(QStringLiteral("/m/Movie.tr.srt")), QStringLiteral("tr"));
        QCOMPARE(Subtitles::languageOf(QStringLiteral("/m/Movie.pt-BR.srt")), QStringLiteral("pt"));
        QCOMPARE(Subtitles::languageOf(QStringLiteral("/m/Movie.srt")), QString());
        QCOMPARE(Subtitles::languageOf(QStringLiteral("/m/Movie.2019.srt")), QString());
    }

    void findsSubtitlesNextToTheVideo()
    {
        QTemporaryDir dir;
        auto touch = [&dir](const QString &name) {
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
        };
        touch(QStringLiteral("Film [1080p].mkv"));
        touch(QStringLiteral("Film [1080p].de.srt"));
        touch(QStringLiteral("Film [1080p] extras.srt"));
        touch(QStringLiteral("Other.srt"));
        QCOMPARE(Subtitles::findFor(dir.filePath(QStringLiteral("Film [1080p].mkv"))), dir.filePath(QStringLiteral("Film [1080p].de.srt")));
        // English beats other languages, a file without a language beats both, and the
        // language of the computer beats everything.
        touch(QStringLiteral("Film [1080p].en.vtt"));
        QCOMPARE(Subtitles::findFor(dir.filePath(QStringLiteral("Film [1080p].mkv"))), dir.filePath(QStringLiteral("Film [1080p].en.vtt")));
        touch(QStringLiteral("Film [1080p].srt"));
        QCOMPARE(Subtitles::findFor(dir.filePath(QStringLiteral("Film [1080p].mkv"))), dir.filePath(QStringLiteral("Film [1080p].srt")));
        touch(QStringLiteral("Film [1080p].ja.srt"));
        QCOMPARE(Subtitles::findFor(dir.filePath(QStringLiteral("Film [1080p].mkv"))), dir.filePath(QStringLiteral("Film [1080p].ja.srt")));
        QCOMPARE(Subtitles::findFor(dir.filePath(QStringLiteral("Nothing.mkv"))), QString());
    }

    void byteRanges()
    {
        using R = std::optional<FileServer::Range>;
        auto check = [](const R &r, qint64 first, qint64 last) {
            QVERIFY(r.has_value());
            QCOMPARE(r->first, first);
            QCOMPARE(r->last, last);
        };
        QVERIFY(!FileServer::parseRange({}, 1000).has_value());
        QVERIFY(!FileServer::parseRange("items=1-2", 1000).has_value());
        check(FileServer::parseRange("bytes=0-", 1000), 0, 999);
        check(FileServer::parseRange("bytes=100-199", 1000), 100, 199);
        check(FileServer::parseRange("bytes=900-5000", 1000), 900, 999);
        check(FileServer::parseRange("bytes=-100", 1000), 900, 999);
        check(FileServer::parseRange("bytes = 5-9, 20-30", 1000), 5, 9);
        // Past the end: the caller answers 416.
        const R past = FileServer::parseRange("bytes=2000-", 1000);
        QVERIFY(past.has_value() && past->first >= 1000);
    }

    void clockAndMime()
    {
        QCOMPARE(Renderer::clock(3723000), QStringLiteral("1:02:03"));
        QCOMPARE(Renderer::parseClock(QStringLiteral("1:02:03.5")), qint64(3723500));
        QCOMPARE(Renderer::parseClock(QStringLiteral("0:00:07")), qint64(7000));
        QCOMPARE(Renderer::parseClock(QStringLiteral("NOT_IMPLEMENTED")), qint64(0));

        const QString samsung = QStringLiteral("http-get:*:video/mp4:*,http-get:*:video/x-mkv:*,http-get:*:audio/mpeg:*");
        const QStringList mkv{QStringLiteral("video/x-matroska"), QStringLiteral("video/x-mkv")};
        QCOMPARE(Renderer::pickMime(mkv, samsung), QStringLiteral("video/x-mkv"));
        QCOMPARE(Renderer::pickMime(mkv, QString()), QStringLiteral("video/x-matroska"));
    }

    void metadataCarriesSubtitles()
    {
        Media m;
        m.url = QStringLiteral("http://10.0.0.2:47800/media.mkv");
        m.title = QStringLiteral("Tom & Jerry");
        m.live = false;
        m.size = 1234;
        m.durationMs = 5400000;
        m.srtUrl = QStringLiteral("http://10.0.0.2:47800/subtitles.srt");
        const QString meta = Renderer::metadata(m, QStringLiteral("video/x-mkv"));
        QVERIFY(meta.contains(QStringLiteral("<dc:title>Tom &amp; Jerry</dc:title>")));
        QVERIFY(meta.contains(QStringLiteral("http-get:*:video/x-mkv:DLNA.ORG_OP=01")));
        QVERIFY(meta.contains(QStringLiteral("size=\"1234\" duration=\"1:30:00.000\"")));
        QVERIFY(meta.contains(QStringLiteral("<sec:CaptionInfoEx sec:type=\"srt\">http://10.0.0.2:47800/subtitles.srt</sec:CaptionInfoEx>")));

        Media live;
        live.url = QStringLiteral("http://10.0.0.2:47800/screen.ts");
        live.title = QStringLiteral("Ktelly");
        const QString liveMeta = Renderer::metadata(live, QStringLiteral("video/mpeg"));
        QVERIFY(liveMeta.contains(QStringLiteral("DLNA.ORG_OP=00")));
        QVERIFY(!liveMeta.contains(QStringLiteral("sec:")));
    }

    void whenToConvert()
    {
        MediaInfo film;
        film.ok = true;
        film.container = QStringLiteral("mkv");
        film.video = QStringLiteral("h264");
        film.audio = {QStringLiteral("aac")};
        QVERIFY(film.whyConvert(false).isEmpty());
        QVERIFY(film.whyConvert(true).isEmpty());
        QCOMPARE(film.mimeTypes().first(), QStringLiteral("video/x-matroska"));

        // Many TVs cannot play DTS sound, and Cast devices not AC-3 either.
        film.audio = {QStringLiteral("dts"), QStringLiteral("aac")};
        QVERIFY(!film.whyConvert(false).isEmpty());
        film.audio = {QStringLiteral("ac3")};
        QVERIFY(film.whyConvert(false).isEmpty());
        QVERIFY(!film.whyConvert(true).isEmpty());

        film.audio = {QStringLiteral("aac")};
        film.container = QStringLiteral("avi");
        QVERIFY(film.whyConvert(false).isEmpty());
        QVERIFY(!film.whyConvert(true).isEmpty());

        MediaInfo song;
        song.ok = true;
        song.container = QStringLiteral("mp3");
        song.audio = {QStringLiteral("mp3")};
        QVERIFY(song.whyConvert(false).isEmpty());
        QVERIFY(song.whyConvert(true).isEmpty());
        QCOMPARE(song.mimeTypes().first(), QStringLiteral("audio/mpeg"));
    }
};

QTEST_GUILESS_MAIN(FileTest)
#include "filetest.moc"
