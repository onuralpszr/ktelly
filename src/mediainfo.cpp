// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mediainfo.h"
#include "logging.h"

#include <QUrl>

#include <KLocalizedString>

#include <gst/pbutils/pbutils.h>

namespace
{

// A short name for what a stream or container holds, from its GStreamer caps.
QString nameOf(const GstCaps *caps)
{
    if (!caps || gst_caps_is_empty(caps))
        return {};
    const GstStructure *s = gst_caps_get_structure(caps, 0);
    const QString type = QString::fromUtf8(gst_structure_get_name(s));
    int version = 0;
    int layer = 0;

    static const QHash<QString, QString> names{
        {QStringLiteral("video/x-h264"), QStringLiteral("h264")},      {QStringLiteral("video/x-h265"), QStringLiteral("h265")},
        {QStringLiteral("video/x-vp8"), QStringLiteral("vp8")},        {QStringLiteral("video/x-vp9"), QStringLiteral("vp9")},
        {QStringLiteral("video/x-av1"), QStringLiteral("av1")},        {QStringLiteral("video/x-divx"), QStringLiteral("mpeg4")},
        {QStringLiteral("video/x-xvid"), QStringLiteral("mpeg4")},     {QStringLiteral("video/x-wmv"), QStringLiteral("vc1")},
        {QStringLiteral("video/x-theora"), QStringLiteral("theora")},  {QStringLiteral("image/jpeg"), QStringLiteral("mjpeg")},
        {QStringLiteral("audio/x-ac3"), QStringLiteral("ac3")},        {QStringLiteral("audio/ac3"), QStringLiteral("ac3")},
        {QStringLiteral("audio/x-eac3"), QStringLiteral("eac3")},      {QStringLiteral("audio/x-dts"), QStringLiteral("dts")},
        {QStringLiteral("audio/x-true-hd"), QStringLiteral("truehd")}, {QStringLiteral("audio/x-flac"), QStringLiteral("flac")},
        {QStringLiteral("audio/x-opus"), QStringLiteral("opus")},      {QStringLiteral("audio/x-vorbis"), QStringLiteral("vorbis")},
        {QStringLiteral("audio/x-raw"), QStringLiteral("pcm")},        {QStringLiteral("audio/x-wma"), QStringLiteral("wma")},
        {QStringLiteral("audio/x-alac"), QStringLiteral("alac")},      {QStringLiteral("video/quicktime"), QStringLiteral("mp4")},
        {QStringLiteral("video/x-matroska"), QStringLiteral("mkv")},   {QStringLiteral("video/webm"), QStringLiteral("webm")},
        {QStringLiteral("audio/webm"), QStringLiteral("webm")},        {QStringLiteral("video/x-msvideo"), QStringLiteral("avi")},
        {QStringLiteral("video/mpegts"), QStringLiteral("ts")},        {QStringLiteral("video/x-ms-asf"), QStringLiteral("asf")},
        {QStringLiteral("video/x-flv"), QStringLiteral("flv")},        {QStringLiteral("application/ogg"), QStringLiteral("ogg")},
        {QStringLiteral("audio/ogg"), QStringLiteral("ogg")},          {QStringLiteral("audio/x-wav"), QStringLiteral("wav")},
        {QStringLiteral("application/x-id3"), QStringLiteral("mp3")},  {QStringLiteral("application/x-apetag"), QStringLiteral("mp3")},
    };
    if (names.contains(type))
        return names.value(type);
    if (type == QLatin1String("video/mpeg")) {
        gst_structure_get_int(s, "mpegversion", &version);
        if (gst_structure_has_field(s, "systemstream") && gst_structure_get_boolean(s, "systemstream", &layer) && layer)
            return QStringLiteral("mpg");
        return version == 4 ? QStringLiteral("mpeg4") : QStringLiteral("mpeg2");
    }
    if (type == QLatin1String("audio/mpeg")) {
        gst_structure_get_int(s, "mpegversion", &version);
        if (version == 1) {
            gst_structure_get_int(s, "layer", &layer);
            return layer == 3 || layer == 0 ? QStringLiteral("mp3") : QStringLiteral("mp2");
        }
        return QStringLiteral("aac");
    }
    return type; // unknown, kept whole for the log
}

} // namespace

MediaInfo MediaInfo::inspect(const QString &path)
{
    MediaInfo info;
    GError *err = nullptr;
    GstDiscoverer *discoverer = gst_discoverer_new(15 * GST_SECOND, &err);
    if (!discoverer) {
        info.error = err ? QString::fromUtf8(err->message) : i18n("GStreamer cannot look into files");
        if (err)
            g_error_free(err);
        return info;
    }
    const QByteArray uri = QUrl::fromLocalFile(path).toEncoded();
    GstDiscovererInfo *found = gst_discoverer_discover_uri(discoverer, uri.constData(), &err);
    const GstDiscovererResult result = found ? gst_discoverer_info_get_result(found) : GST_DISCOVERER_ERROR;

    if (result == GST_DISCOVERER_OK || result == GST_DISCOVERER_MISSING_PLUGINS) {
        info.ok = true;
        info.durationMs = qint64(gst_discoverer_info_get_duration(found) / GST_MSECOND);
        if (GstDiscovererStreamInfo *top = gst_discoverer_info_get_stream_info(found)) {
            if (GST_IS_DISCOVERER_CONTAINER_INFO(top)) {
                GstCaps *caps = gst_discoverer_stream_info_get_caps(top);
                info.container = nameOf(caps);
                if (caps)
                    gst_caps_unref(caps);
            }
            gst_discoverer_stream_info_unref(top);
        }
        GList *videos = gst_discoverer_info_get_video_streams(found);
        for (GList *l = videos; l; l = l->next) {
            auto *v = static_cast<GstDiscovererVideoInfo *>(l->data);
            // Cover pictures in music files show up as a one frame video.
            if (gst_discoverer_video_info_is_image(v))
                continue;
            GstCaps *caps = gst_discoverer_stream_info_get_caps(GST_DISCOVERER_STREAM_INFO(v));
            info.video = nameOf(caps);
            if (caps)
                gst_caps_unref(caps);
            info.width = int(gst_discoverer_video_info_get_width(v));
            info.height = int(gst_discoverer_video_info_get_height(v));
            const guint denom = gst_discoverer_video_info_get_framerate_denom(v);
            info.fps = denom ? double(gst_discoverer_video_info_get_framerate_num(v)) / denom : 0;
            break;
        }
        gst_discoverer_stream_info_list_free(videos);
        GList *audios = gst_discoverer_info_get_audio_streams(found);
        for (GList *l = audios; l; l = l->next) {
            GstCaps *caps = gst_discoverer_stream_info_get_caps(GST_DISCOVERER_STREAM_INFO(l->data));
            info.audio << nameOf(caps);
            if (caps)
                gst_caps_unref(caps);
        }
        gst_discoverer_stream_info_list_free(audios);
        // A plain MP3, FLAC or AAC file has no container around its one stream.
        if (info.container.isEmpty() && !info.hasVideo() && info.audio.size() == 1)
            info.container = info.audio.first();
        if (!info.hasVideo() && info.audio.isEmpty()) {
            info.ok = false;
            info.error = i18n("There is no video or sound in this file");
        }
    } else {
        info.error = err ? QString::fromUtf8(err->message) : i18n("This file cannot be played");
    }
    if (err)
        g_error_free(err);
    if (found)
        gst_discoverer_info_unref(found);
    g_object_unref(discoverer);

    qCInfo(KTELLY_APP).noquote() << "file" << path << "container" << info.container << "video" << info.video << info.width << "x" << info.height << info.fps
                                 << "fps audio" << info.audio.join(QLatin1Char(',')) << "length" << info.durationMs / 1000 << "s" << info.error;
    return info;
}

QStringList MediaInfo::mimeTypes() const
{
    const QString c = container;
    if (c == QLatin1String("mp4"))
        return {hasVideo() ? QStringLiteral("video/mp4") : QStringLiteral("audio/mp4"), QStringLiteral("video/quicktime"), QStringLiteral("audio/x-m4a")};
    if (c == QLatin1String("mkv"))
        return {QStringLiteral("video/x-matroska"), QStringLiteral("video/x-mkv")};
    if (c == QLatin1String("webm"))
        return {hasVideo() ? QStringLiteral("video/webm") : QStringLiteral("audio/webm")};
    if (c == QLatin1String("avi"))
        return {QStringLiteral("video/x-msvideo"), QStringLiteral("video/avi"), QStringLiteral("video/x-avi")};
    if (c == QLatin1String("ts"))
        return {QStringLiteral("video/mp2t"), QStringLiteral("video/vnd.dlna.mpeg-tts"), QStringLiteral("video/mpeg")};
    if (c == QLatin1String("mpg"))
        return {QStringLiteral("video/mpeg")};
    if (c == QLatin1String("asf"))
        return {QStringLiteral("video/x-ms-asf"), QStringLiteral("video/x-ms-wmv")};
    if (c == QLatin1String("flv"))
        return {QStringLiteral("video/x-flv")};
    if (c == QLatin1String("ogg"))
        return {QStringLiteral("audio/ogg"), QStringLiteral("application/ogg")};
    if (c == QLatin1String("mp3"))
        return {QStringLiteral("audio/mpeg")};
    if (c == QLatin1String("aac"))
        return {QStringLiteral("audio/aac"), QStringLiteral("audio/vnd.dlna.adts"), QStringLiteral("audio/mp4")};
    if (c == QLatin1String("flac"))
        return {QStringLiteral("audio/flac"), QStringLiteral("audio/x-flac")};
    if (c == QLatin1String("wav"))
        return {QStringLiteral("audio/wav"), QStringLiteral("audio/x-wav")};
    return {hasVideo() ? QStringLiteral("video/mpeg") : QStringLiteral("audio/mpeg")};
}

QString MediaInfo::whyConvert(bool cast) const
{
    // What TVs from the last years play, and what the media player of Cast devices plays.
    static const QStringList tvContainers{QStringLiteral("mp4"),
                                          QStringLiteral("mkv"),
                                          QStringLiteral("webm"),
                                          QStringLiteral("avi"),
                                          QStringLiteral("ts"),
                                          QStringLiteral("mpg"),
                                          QStringLiteral("asf"),
                                          QStringLiteral("flv"),
                                          QStringLiteral("ogg"),
                                          QStringLiteral("mp3"),
                                          QStringLiteral("aac"),
                                          QStringLiteral("flac"),
                                          QStringLiteral("wav")};
    static const QStringList tvVideo{QStringLiteral("h264"),
                                     QStringLiteral("h265"),
                                     QStringLiteral("mpeg4"),
                                     QStringLiteral("mpeg2"),
                                     QStringLiteral("vp8"),
                                     QStringLiteral("vp9"),
                                     QStringLiteral("vc1"),
                                     QStringLiteral("mjpeg")};
    // Many TVs since 2018 dropped DTS, and almost none play Dolby TrueHD.
    static const QStringList tvAudio{QStringLiteral("aac"),
                                     QStringLiteral("mp3"),
                                     QStringLiteral("mp2"),
                                     QStringLiteral("ac3"),
                                     QStringLiteral("eac3"),
                                     QStringLiteral("flac"),
                                     QStringLiteral("opus"),
                                     QStringLiteral("vorbis"),
                                     QStringLiteral("pcm"),
                                     QStringLiteral("wma")};
    static const QStringList castContainers{QStringLiteral("mp4"),
                                            QStringLiteral("mkv"),
                                            QStringLiteral("webm"),
                                            QStringLiteral("ogg"),
                                            QStringLiteral("mp3"),
                                            QStringLiteral("aac"),
                                            QStringLiteral("flac"),
                                            QStringLiteral("wav")};
    static const QStringList castVideo{QStringLiteral("h264"), QStringLiteral("h265"), QStringLiteral("vp8"), QStringLiteral("vp9")};
    static const QStringList castAudio{QStringLiteral("aac"),
                                       QStringLiteral("mp3"),
                                       QStringLiteral("flac"),
                                       QStringLiteral("opus"),
                                       QStringLiteral("vorbis"),
                                       QStringLiteral("pcm")};

    const QStringList &containers = cast ? castContainers : tvContainers;
    const QStringList &videos = cast ? castVideo : tvVideo;
    const QStringList &audios = cast ? castAudio : tvAudio;
    if (!containers.contains(container))
        return i18n("the %1 file format", container.isEmpty() ? i18n("unknown") : container);
    if (hasVideo() && !videos.contains(video))
        return i18n("%1 video", video);
    // The TV plays the first sound track, which is the one that has to work.
    if (!audio.isEmpty() && !audios.contains(audio.first()))
        return i18n("%1 sound", audio.first());
    return {};
}
