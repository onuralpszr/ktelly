// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "stream.h"
#include "logging.h"
#include "ports.h"
#include "renderer.h"

#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QTcpSocket>

#include <KLocalizedString>

#include <gst/app/gstappsink.h>
#include <pipewire/pipewire.h>

#include <fcntl.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace
{

// How much video may wait for a slow viewer, in seconds. Anything more is old by the time it
// arrives, so it is thrown away and the viewer skips ahead to the newest picture.
constexpr double MAX_BEHIND_SECONDS = 1.0;
constexpr double FILE_MAX_BEHIND_SECONDS = 30.0;

// How long a viewer may read nothing at all before we give up on it.
constexpr qint64 STALLED_MS = 20000;

// Data handed to the socket at once; the rest waits in our own queue, where it can be dropped.
constexpr qint64 SOCKET_CHUNK = 64 * 1024;

// MPEG-TS packet size. A skip must never cut one in half, or the TV shows a broken picture.
constexpr int TS_PACKET = 188;

// When a viewer falls behind, the bitrate drops to this share of what it was, but never
// below the floor. After a calm while it climbs back a step at a time.
constexpr int SLOWER_PERCENT = 70;
constexpr int MIN_BITRATE = 1500; // kbit/s
constexpr int FASTER_PERCENT = 110;
constexpr qint64 CALM_MS = 20000;

// Keep the kernel from holding seconds of video on its side of the connection.
constexpr int SEND_BUFFER = 64 * 1024;

// HLS: two second segments, a playlist of six. With one second segments Chromecast kept
// running out of video, so the picture stuttered and the sound was dropped. The encoder
// makes a keyframe every second, so every segment starts with one.
constexpr int HLS_SEGMENT_SECONDS = 2;
constexpr int HLS_PLAYLIST_LENGTH = 6;
// A player fetches a new segment every two seconds; this long without one means it left.
constexpr int HLS_IDLE_MS = 15000;

// Pipelines stop on threads of their own, so a hanging stop never freezes the app. The program
// waits for them as it exits: NVIDIA's encoder crashes when it is unloaded while it stops.
struct Stopping {
    std::mutex lock;
    std::condition_variable idle;
    int running = 0;

    ~Stopping()
    {
        std::unique_lock<std::mutex> guard(lock);
        idle.wait_for(guard, std::chrono::seconds(5), [this] {
            return running == 0;
        });
    }
};

Stopping &stopping()
{
    static Stopping s;
    return s;
}

void stopInBackground(GstElement *pipeline)
{
    Stopping &s = stopping();
    {
        std::lock_guard<std::mutex> guard(s.lock);
        ++s.running;
    }
    std::thread([pipeline, &s] {
        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(pipeline);
        std::lock_guard<std::mutex> guard(s.lock);
        --s.running;
        s.idle.notify_all();
    }).detach();
}

bool hasElement(const char *name)
{
    GstElementFactory *factory = gst_element_factory_find(name);
    if (factory) {
        gst_object_unref(factory);
    }
    return factory != nullptr;
}

// H.264 encoders, fastest first. Hardware encoders take almost no processor time and add
// the least delay; x264 is the best looking software encoder, OpenH264 ships almost everywhere.
struct EncoderInfo {
    const char *element;
    const char *name; // for the settings, translated where shown
    bool hardware;
};
constexpr EncoderInfo ENCODERS[] = {
    {"vah264lpenc", "Intel graphics, low power (VA-API)", true},
    {"vah264enc", "Graphics card (VA-API)", true},
    {"nvh264enc", "NVIDIA graphics (NVENC)", true},
    {"x264enc", "x264 (processor)", false},
    {"openh264enc", "OpenH264 (processor)", false},
};

// The pipeline part for one encoder. format gets the raw format it takes, codec the
// RFC 6381 name of what it makes, for the HLS playlist.
QString encoderPipeline(const QString &element, int kbps, int fps, QString *format, QString *codec, bool baseline = false)
{
    // An encoder that cannot make the profile fails to start, and the next one is tried.
    const auto profile = [baseline](const char *usual) {
        return baseline ? QStringLiteral("constrained-baseline") : QLatin1String(usual);
    };
    // Every encoder makes a keyframe each second and no B-frames, so screens can start
    // quickly and nothing waits for frames from the future.
    if (element.startsWith(QLatin1String("vah264"))) {
        *format = QStringLiteral("NV12");
        *codec = QStringLiteral("avc1.4d0028"); // Main profile, level 4.0
        return QStringLiteral(
                   "%1 name=enc bitrate=%2 key-int-max=%3 rate-control=cbr target-usage=7 b-frames=0 "
                   "! video/x-h264,profile=%4,stream-format=byte-stream")
            .arg(element)
            .arg(kbps)
            .arg(fps)
            .arg(profile("main"));
    }
    if (element == QLatin1String("nvh264enc")) {
        *format = QStringLiteral("NV12");
        *codec = QStringLiteral("avc1.640028"); // High profile, level 4.0
        // The fastest preset, tuned for the least delay.
        return QStringLiteral(
                   "nvh264enc name=enc bitrate=%1 gop-size=%2 rc-mode=cbr bframes=0 preset=p1 tune=ultra-low-latency zerolatency=true "
                   "! video/x-h264,profile=%3,stream-format=byte-stream")
            .arg(kbps)
            .arg(fps)
            .arg(profile("high"));
    }
    if (element == QLatin1String("x264enc")) {
        *format = QStringLiteral("I420");
        *codec = QStringLiteral("avc1.640028"); // High profile, level 4.0
        // At 60 frames a second the processor has half the time per frame.
        return QStringLiteral(
                   "x264enc name=enc tune=zerolatency speed-preset=%3 bitrate=%1 key-int-max=%2 "
                   "! video/x-h264,profile=%4,stream-format=byte-stream")
            .arg(kbps)
            .arg(fps)
            .arg(fps > 30 ? QStringLiteral("ultrafast") : QStringLiteral("superfast"))
            .arg(profile("high"));
    }
    *format = QStringLiteral("I420");
    *codec = QStringLiteral("avc1.42c028"); // Constrained Baseline, level 4.0
    return QStringLiteral(
               "openh264enc name=enc bitrate=%1 rate-control=bitrate complexity=low usage-type=screen gop-size=%2 "
               "! video/x-h264,stream-format=byte-stream")
        .arg(kbps * 1000)
        .arg(fps);
}

// Encodes a few test frames with a hardware encoder on its own. A driver that cannot encode
// fails here, instead of in the middle of starting a share. The answer is kept per run.
bool hardwareEncoderWorks(const QString &element)
{
    static QHash<QString, bool> known;
    if (known.contains(element))
        return known.value(element);
    QString format;
    QString codec;
    const QString desc =
        QStringLiteral("videotestsrc num-buffers=5 ! video/x-raw,width=1920,height=1080,framerate=30/1 ! videoconvert ! video/x-raw,format=%1 ! %2 ! fakesink")
            .arg(QStringLiteral("NV12"), encoderPipeline(element, 4000, 30, &format, &codec));
    bool works = false;
    GError *err = nullptr;
    GstElement *pipeline = gst_parse_launch(desc.toUtf8().constData(), &err);
    if (err)
        g_error_free(err);
    if (pipeline && gst_element_set_state(pipeline, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE) {
        GstBus *bus = gst_element_get_bus(pipeline);
        GstMessage *msg = gst_bus_timed_pop_filtered(bus, 5 * GST_SECOND, GstMessageType(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
        works = msg && GST_MESSAGE_TYPE(msg) == GST_MESSAGE_EOS;
        if (msg)
            gst_message_unref(msg);
        gst_object_unref(bus);
    }
    if (pipeline)
        stopInBackground(pipeline);
    qCInfo(TELLY_STREAM) << element << (works ? "works" : "does not work on this computer, skipping it");
    known.insert(element, works);
    return works;
}

QString audioEncoder()
{
    for (const char *name : {"fdkaacenc", "avenc_aac", "voaacenc", "faac"}) {
        if (hasElement(name)) {
            return QStringLiteral("%1 bitrate=160000").arg(QLatin1String(name));
        }
    }
    return {}; // no AAC encoder: share the picture without sound
}

} // namespace

Stream::Stream(const StreamOptions &options, QObject *parent)
    : QObject(parent)
    , m_options(options)
{
    connect(&m_server, &QTcpServer::newConnection, this, &Stream::onConnection);

    m_playlistCheck.setInterval(300);
    connect(&m_playlistCheck, &QTimer::timeout, this, &Stream::checkPlaylist);
    m_hlsIdle.setSingleShot(true);
    m_hlsIdle.setInterval(HLS_IDLE_MS);
    connect(&m_hlsIdle, &QTimer::timeout, this, [this] {
        m_hlsWatching = false;
        qCInfo(TELLY_STREAM) << "the player stopped fetching the video";
        Q_EMIT viewerClosed();
    });
}

QString Stream::path() const
{
    return m_options.hls ? QStringLiteral("/screen.m3u8") : QStringLiteral("/screen.ts");
}

Stream::~Stream()
{
    stop();
    if (m_options.pipewireFd >= 0)
        ::close(m_options.pipewireFd);
}

QString Stream::pipewireSerial(int fd, uint node)
{
    // PipeWire 1.x picks streams by serial, but the portal hands out a node id. Ask PipeWire
    // over the portal connection for the serial of that node.
    struct Lookup {
        pw_main_loop *loop = nullptr;
        uint node = 0;
        int seq = 0;
        QString serial;
    } lookup;
    lookup.node = node;

    pw_init(nullptr, nullptr);
    lookup.loop = pw_main_loop_new(nullptr);
    pw_context *context = pw_context_new(pw_main_loop_get_loop(lookup.loop), nullptr, 0);
    pw_core *core = pw_context_connect_fd(context, fcntl(fd, F_DUPFD_CLOEXEC, 3), nullptr, 0);
    if (core) {
        pw_registry *registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);

        pw_registry_events registryEvents{};
        registryEvents.version = PW_VERSION_REGISTRY_EVENTS;
        registryEvents.global = [](void *data, uint32_t id, uint32_t, const char *, uint32_t, const spa_dict *props) {
            auto *l = static_cast<Lookup *>(data);
            const char *serial = props ? spa_dict_lookup(props, PW_KEY_OBJECT_SERIAL) : nullptr;
            if (id == l->node && serial) {
                l->serial = QString::fromUtf8(serial);
            }
        };
        pw_core_events coreEvents{};
        coreEvents.version = PW_VERSION_CORE_EVENTS;
        coreEvents.done = [](void *data, uint32_t id, int seq) {
            auto *l = static_cast<Lookup *>(data);
            if (id == PW_ID_CORE && seq == l->seq) {
                pw_main_loop_quit(l->loop);
            }
        };

        spa_hook registryListener{}, coreListener{};
        pw_registry_add_listener(registry, &registryListener, &registryEvents, &lookup);
        pw_core_add_listener(core, &coreListener, &coreEvents, &lookup);
        // The sync answer comes after every object the registry already knows about.
        lookup.seq = pw_core_sync(core, PW_ID_CORE, 0);

        timespec timeout{3, 0};
        spa_source *timer = pw_loop_add_timer(
            pw_main_loop_get_loop(lookup.loop),
            [](void *data, uint64_t) {
                pw_main_loop_quit(static_cast<Lookup *>(data)->loop);
            },
            &lookup);
        pw_loop_update_timer(pw_main_loop_get_loop(lookup.loop), timer, &timeout, nullptr, false);
        pw_main_loop_run(lookup.loop);

        spa_hook_remove(&registryListener);
        spa_hook_remove(&coreListener);
        pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
        pw_core_disconnect(core);
    }
    pw_context_destroy(context);
    pw_main_loop_destroy(lookup.loop);
    return lookup.serial.isEmpty() ? QString::number(node) : lookup.serial;
}

QString Stream::localAddressFor(const QString &remote)
{
    // Connecting a UDP socket sends nothing but tells us which local address reaches the remote.
    int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    QString result;
    if (fd >= 0 && ::inet_pton(AF_INET, remote.toUtf8().constData(), &to.sin_addr) == 1 && ::connect(fd, reinterpret_cast<sockaddr *>(&to), sizeof(to)) == 0) {
        sockaddr_in local{};
        socklen_t len = sizeof(local);
        if (::getsockname(fd, reinterpret_cast<sockaddr *>(&local), &len) == 0) {
            char buf[INET_ADDRSTRLEN] = {};
            ::inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf));
            result = QString::fromLatin1(buf);
        }
    }
    if (fd >= 0)
        ::close(fd);
    return result;
}

QVariantList Stream::encoders()
{
    QVariantList list;
    for (const EncoderInfo &e : ENCODERS) {
        if (hasElement(e.element)) {
            list.append(QVariantMap{{QStringLiteral("id"), QLatin1String(e.element)},
                                    {QStringLiteral("name"), QLatin1String(e.name)},
                                    {QStringLiteral("hardware"), e.hardware}});
        }
    }
    return list;
}

bool Stream::start(QString *error)
{
    const auto &o = m_options;

    // The chosen encoder first, then the rest as a fallback. TELLY_ENCODER forces one, for testing.
    const QString forced = qEnvironmentVariable("TELLY_ENCODER");
    const QString first = forced.isEmpty() ? o.encoder : forced;
    m_candidates.clear();
    m_candidate = 0;
    if (!first.isEmpty() && hasElement(first.toUtf8().constData()))
        m_candidates << first;
    if (forced.isEmpty()) {
        for (const EncoderInfo &e : ENCODERS) {
            if (hasElement(e.element) && !m_candidates.contains(QLatin1String(e.element)))
                m_candidates << QLatin1String(e.element);
        }
    }
    // Hardware encoders only stay in when a quick test shows they work.
    for (const EncoderInfo &e : ENCODERS) {
        if (e.hardware && m_candidates.contains(QLatin1String(e.element)) && m_candidates.size() > 1 && !hardwareEncoderWorks(QLatin1String(e.element)))
            m_candidates.removeAll(QLatin1String(e.element));
    }
    if (m_candidates.isEmpty()) {
        if (error)
            *error = i18n("No H.264 encoder found. Install the OpenH264 or x264 GStreamer plugin.");
        return false;
    }

    if (o.hls) {
        m_hlsDir = std::make_unique<QTemporaryDir>();
        if (!m_hlsDir->isValid()) {
            if (error)
                *error = m_hlsDir->errorString();
            return false;
        }
    }

    // Use the fixed port when it is free, so a firewall rule for it works. Miracast needs no server.
    if (o.rtpHost.isEmpty() && !m_server.listen(QHostAddress::AnyIPv4, Ports::Stream)) {
        qCWarning(TELLY_STREAM) << "port" << Ports::Stream << "is busy, using a random port that a firewall may block";
    }
    if (o.rtpHost.isEmpty() && !m_server.isListening() && !m_server.listen(QHostAddress::AnyIPv4, 0)) {
        if (error)
            *error = m_server.errorString();
        return false;
    }

    // Try the encoders in turn until one starts.
    QString lastError;
    for (; m_candidate < m_candidates.size(); ++m_candidate) {
        if (launch(&lastError))
            break;
        qCWarning(TELLY_STREAM) << m_candidates.at(m_candidate) << "did not start:" << lastError;
        if (!m_encoderFailed)
            break; // the screen capture or something else failed, not the encoder
    }
    if (!m_pipeline) {
        if (error)
            *error = lastError;
        stop();
        return false;
    }
    if (o.hls)
        m_playlistCheck.start();
    return true;
}

bool Stream::launch(QString *error)
{
    const auto &o = m_options;
    m_encoderWorks = false;
    m_encoderFailed = true; // until a failure shows otherwise

    QString src;
    if (!o.file.isEmpty()) {
        // Decode the file, draw the subtitles into it and hand it on at normal playing speed.
        // videoconvert only takes video, so the sound of the file cannot end up here.
        src = QStringLiteral("filesrc name=file ! decodebin name=dec ");
        if (o.fileHasVideo) {
            src += QStringLiteral("dec. ! queue ! videoconvert ! ");
            if (!o.subtitleFile.isEmpty())
                src += QStringLiteral("subtitleoverlay name=overlay ! ");
        } else {
            // Music: a black picture, since TVs expect one in a video stream.
            // It ends with the music, so the stream ends too.
            const qint64 frames = o.fileDurationMs > 0 ? o.fileDurationMs * o.fps / 1000 + 1 : -1;
            src += QStringLiteral("videotestsrc pattern=black num-buffers=%2 ! video/x-raw,width=640,height=360,framerate=%1/1 ! ").arg(o.fps).arg(frames);
        }
        src += QStringLiteral("clocksync name=src");
    } else if (o.pipewireFd < 0) {
        src = QStringLiteral(
            "videotestsrc name=src is-live=true pattern=smpte ! clockoverlay time-format=\"%H:%M:%S\" "
            "font-desc=\"Sans 120\" halignment=center valignment=center");
    } else {
        // Some compositors report a broken pixel shape (like 1/2147483647). The scaler then cannot
        // keep the proportions and stretches the picture, so say the pixels are square.
        // capssetter accepts anything, so the plain video/x-raw before it is needed: without it
        // PipeWire cannot tell this is a video stream and will not connect it to the screen.
        src = QStringLiteral(
                  "pipewiresrc name=src fd=%1 target-object=%2 do-timestamp=true keepalive-time=%3 "
                  "! video/x-raw ! capssetter caps=\"video/x-raw,pixel-aspect-ratio=1/1\"")
                  .arg(o.pipewireFd)
                  .arg(pipewireSerial(o.pipewireFd, o.pipewireNode))
                  // The screen only sends frames when something changes. Repeating the last one
                  // every frame keeps videorate from holding it back for up to a second.
                  .arg(1000 / o.fps);
    }

    QString format;
    const QString encoder = encoderPipeline(m_candidates.at(m_candidate), o.bitrate, o.fps, &format, &m_videoCodec, o.baseline);
    m_bitrate = o.bitrate;
    m_sinceSlowdown.start();
    qCInfo(TELLY_STREAM).noquote() << "video encoder:" << m_candidates.at(m_candidate) << "audio encoder:"
                                   << (audioEncoder().isEmpty() ? QStringLiteral("none found, sharing without sound")
                                                                : audioEncoder().section(QLatin1Char(' '), 0, 0));

    QString sink;
    if (o.hls) {
        sink = QStringLiteral(
                   "hlssink2 name=mux target-duration=%1 playlist-length=%2 max-files=%3 send-keyframe-requests=false "
                   "location=\"%4/segment%05d.ts\" playlist-location=\"%4/media.m3u8\" ")
                   .arg(HLS_SEGMENT_SECONDS)
                   .arg(HLS_PLAYLIST_LENGTH)
                   .arg(HLS_PLAYLIST_LENGTH * 3)
                   .arg(m_hlsDir->path());
    } else if (!o.rtpHost.isEmpty()) {
        // Miracast: seven TS packets in each RTP packet, as the TV expects.
        sink = QStringLiteral("mpegtsmux name=mux alignment=7 ! rtpmp2tpay ! udpsink host=%1 port=%2 sync=false async=false ").arg(o.rtpHost).arg(o.rtpPort);
    } else {
        sink = QStringLiteral("mpegtsmux name=mux ! appsink name=out sync=false max-buffers=200 drop=true ");
    }
    // hlssink2 takes its video and sound on pads of their own; mpegtsmux picks pads itself.
    // Miracast TVs look for the video and sound on the PIDs the standard names: 0x1011 and 0x1100.
    const QString videoPad = o.hls ? QStringLiteral("mux.video") : !o.rtpHost.isEmpty() ? QStringLiteral("mux.sink_4113") : QStringLiteral("mux.");
    const QString audioPad = o.hls ? QStringLiteral("mux.audio") : !o.rtpHost.isEmpty() ? QStringLiteral("mux.sink_4352") : QStringLiteral("mux.");

    // Drop surplus frames first, so only the frames we send get converted. videoconvertscale
    // converts and scales in one pass on all cores; older GStreamer has the two steps apart.
    const QString convert = hasElement("videoconvertscale") ? QStringLiteral("videoconvertscale n-threads=0")
                                                            : QStringLiteral("videoconvert n-threads=0 ! videoscale n-threads=0 ! videoconvert n-threads=0");
    QString desc = QStringLiteral(
                       "%1 ! videorate ! video/x-raw,framerate=%4/1 ! %8 "
                       "! video/x-raw,width=%2,height=%3,pixel-aspect-ratio=1/1,format=%9 ! queue leaky=downstream max-size-buffers=2 "
                       "! %5 ! h264parse config-interval=-1 ! queue ! %6 %7")
                       .arg(src)
                       .arg(o.width)
                       .arg(o.height)
                       .arg(o.fps)
                       .arg(encoder, videoPad, sink, convert, format);
    m_hasAudio = o.audio && !audioEncoder().isEmpty();
    if (m_hasAudio) {
        // The test picture comes with a ticking tone, the screen with whatever the computer plays.
        // A small capture buffer keeps the sound from holding back the video in the muxer.
        QString audioSrc;
        if (!o.file.isEmpty())
            audioSrc = QStringLiteral("dec. ! queue ! audioconvert ! clocksync");
        else if (o.pipewireFd < 0)
            audioSrc = QStringLiteral("audiotestsrc is-live=true wave=ticks volume=0.4");
        else
            audioSrc = QStringLiteral("pulsesrc device=@DEFAULT_MONITOR@ do-timestamp=true buffer-time=40000 latency-time=10000");
        // With debug output on, log how loud the captured sound is, to tell silence from a problem.
        const QString level = TELLY_STREAM().isDebugEnabled() ? QStringLiteral("level interval=3000000000 ! ") : QString();
        desc += QStringLiteral("%1 ! audioconvert ! audioresample ! audio/x-raw,rate=48000,channels=2 ! %4%2 ! aacparse ! queue ! %3 ")
                    .arg(audioSrc, audioEncoder(), audioPad, level);
    }

    if (!o.file.isEmpty() && !o.subtitleFile.isEmpty() && o.fileHasVideo)
        desc += QStringLiteral("filesrc name=subtitles ! subparse ! overlay.subtitle_sink ");

    qCDebug(TELLY_STREAM).noquote() << "video pipeline:" << desc;

    GError *err = nullptr;
    m_pipeline = gst_parse_launch(desc.toUtf8().constData(), &err);
    if (!m_pipeline || err) {
        if (error)
            *error = err ? QString::fromUtf8(err->message) : i18n("Could not build the video pipeline");
        if (err)
            g_error_free(err);
        teardown();
        return false;
    }

    // Paths go in after parsing, so no character in a file name can break the description.
    if (GstElement *file = gst_bin_get_by_name(GST_BIN(m_pipeline), "file")) {
        g_object_set(file, "location", o.file.toUtf8().constData(), nullptr);
        gst_object_unref(file);
    }
    if (GstElement *subtitles = gst_bin_get_by_name(GST_BIN(m_pipeline), "subtitles")) {
        g_object_set(subtitles, "location", o.subtitleFile.toUtf8().constData(), nullptr);
        gst_object_unref(subtitles);
    }

    if (GstElement *out = gst_bin_get_by_name(GST_BIN(m_pipeline), "out")) {
        GstAppSinkCallbacks callbacks{};
        callbacks.new_sample = &Stream::onSample;
        gst_app_sink_set_callbacks(GST_APP_SINK(out), &callbacks, this, nullptr);
        gst_object_unref(out);
    }

    // The first encoded frame shows the encoder works. Until then a failure means: try the next one.
    if (GstElement *enc = gst_bin_get_by_name(GST_BIN(m_pipeline), "enc")) {
        GstPad *pad = gst_element_get_static_pad(enc, "src");
        m_encoderPad = pad; // keeps the reference, teardown drops it
        m_encoderProbe = gst_pad_add_probe(
            pad,
            GST_PAD_PROBE_TYPE_BUFFER,
            [](GstPad *, GstPadProbeInfo *, gpointer self) {
                static_cast<Stream *>(self)->m_encoderWorks = true;
                return GST_PAD_PROBE_OK;
            },
            this,
            nullptr);
        gst_object_unref(enc);
    }

    // Log the size and format the screen capture sends, and every time it changes.
    if (TELLY_STREAM().isDebugEnabled()) {
        GstElement *source = gst_bin_get_by_name(GST_BIN(m_pipeline), "src");
        GstPad *pad = gst_element_get_static_pad(source, "src");
        gst_pad_add_probe(
            pad,
            GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM,
            [](GstPad *, GstPadProbeInfo *info, gpointer) {
                GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
                if (GST_EVENT_TYPE(event) == GST_EVENT_CAPS) {
                    GstCaps *caps = nullptr;
                    gst_event_parse_caps(event, &caps);
                    gchar *text = gst_caps_to_string(caps);
                    qCDebug(TELLY_STREAM) << "picture from the source:" << text;
                    g_free(text);
                }
                return GST_PAD_PROBE_OK;
            },
            nullptr,
            nullptr);
        gst_object_unref(pad);
        gst_object_unref(source);
    }

    GstBus *bus = gst_pipeline_get_bus(GST_PIPELINE(m_pipeline));
    m_busWatch = gst_bus_add_watch(bus, &Stream::onBus, this);
    gst_object_unref(bus);

    if (gst_element_set_state(m_pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        // Only a failing encoder is worth trying the next one for. When the screen capture
        // failed, every encoder would fail the same way.
        m_encoderFailed = false;
        QString reason;
        GstBus *pipelineBus = gst_element_get_bus(m_pipeline);
        while (GstMessage *msg = gst_bus_pop_filtered(pipelineBus, GST_MESSAGE_ERROR)) {
            GError *err = nullptr;
            gst_message_parse_error(msg, &err, nullptr);
            if (qstrcmp(GST_OBJECT_NAME(GST_MESSAGE_SRC(msg)), "enc") == 0)
                m_encoderFailed = true;
            if (reason.isEmpty() && err)
                reason = QString::fromUtf8(err->message);
            qCWarning(TELLY_STREAM) << "GStreamer error from" << GST_OBJECT_NAME(GST_MESSAGE_SRC(msg)) << ":" << (err ? err->message : "");
            if (err)
                g_error_free(err);
            gst_message_unref(msg);
        }
        gst_object_unref(pipelineBus);
        if (error)
            *error = reason.isEmpty() ? i18n("The video pipeline did not start") : i18n("The video pipeline did not start: %1", reason);
        teardown();
        return false;
    }
    return true;
}

void Stream::teardown()
{
    if (!m_pipeline)
        return;
    // Nothing from the old pipeline may reach this object any more.
    if (m_busWatch)
        g_source_remove(m_busWatch);
    m_busWatch = 0;
    if (GstElement *out = gst_bin_get_by_name(GST_BIN(m_pipeline), "out")) {
        GstAppSinkCallbacks none{};
        gst_app_sink_set_callbacks(GST_APP_SINK(out), &none, nullptr, nullptr);
        gst_object_unref(out);
    }
    if (m_encoderPad) {
        if (m_encoderProbe)
            gst_pad_remove_probe(m_encoderPad, m_encoderProbe);
        gst_object_unref(m_encoderPad);
        m_encoderPad = nullptr;
        m_encoderProbe = 0;
    }
    // Stopping waits for the streaming threads, and the screen capture can hang while it is
    // still agreeing on a format. Stop in the background so that never freezes the app.
    stopInBackground(std::exchange(m_pipeline, nullptr));
}

void Stream::onPipelineError(const QString &text, bool fromEncoder)
{
    // An encoder that fails before its first frame, like a hardware encoder without driver
    // support, makes way for the next one. Later errors end the share.
    if (m_pipeline && fromEncoder && !m_encoderWorks && m_candidate + 1 < m_candidates.size()) {
        qCWarning(TELLY_STREAM) << m_candidates.at(m_candidate) << "failed before its first frame:" << text << "- trying the next encoder";
        teardown();
        QString error;
        for (++m_candidate; m_candidate < m_candidates.size(); ++m_candidate) {
            if (launch(&error))
                return;
            qCWarning(TELLY_STREAM) << m_candidates.at(m_candidate) << "did not start:" << error;
            if (!m_encoderFailed)
                break;
        }
        Q_EMIT failed(error);
        return;
    }
    Q_EMIT failed(text);
}

void Stream::stop()
{
    m_playlistCheck.stop();
    m_hlsIdle.stop();
    teardown();
    m_server.close();
    const auto viewers = m_viewers;
    m_viewers.clear();
    for (const Viewer &v : viewers) {
        v.socket->disconnect(this);
        v.socket->abort();
        v.socket->deleteLater();
    }
}

GstFlowReturn Stream::onSample(GstAppSink *sink, gpointer self)
{
    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (!sample)
        return GST_FLOW_OK;
    GstBuffer *buf = gst_sample_get_buffer(sample);
    GstMapInfo map;
    if (buf && gst_buffer_map(buf, &map, GST_MAP_READ)) {
        QByteArray data(reinterpret_cast<const char *>(map.data), qsizetype(map.size));
        gst_buffer_unmap(buf, &map);
        auto *stream = static_cast<Stream *>(self);
        // Hand the data to the Qt thread, where the sockets live.
        QMetaObject::invokeMethod(
            stream,
            [stream, data] {
                stream->onData(data);
            },
            Qt::QueuedConnection);
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

gboolean Stream::onBus(GstBus *, GstMessage *msg, gpointer self)
{
    if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_EOS) {
        auto *stream = static_cast<Stream *>(self);
        QMetaObject::invokeMethod(
            stream,
            [stream] {
                if (stream->m_options.file.isEmpty())
                    Q_EMIT stream->failed(i18n("Screen sharing ended"));
                else
                    Q_EMIT stream->finished();
            },
            Qt::QueuedConnection);
    } else if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ELEMENT && gst_message_has_name(msg, "level")) {
        const GValue *rms = gst_structure_get_value(gst_message_get_structure(msg), "rms");
        if (rms && G_VALUE_HOLDS(rms, G_TYPE_VALUE_ARRAY)) {
            G_GNUC_BEGIN_IGNORE_DEPRECATIONS
            auto *channels = static_cast<GValueArray *>(g_value_get_boxed(rms));
            QStringList db;
            for (guint i = 0; channels && i < channels->n_values; ++i)
                db << QString::number(g_value_get_double(g_value_array_get_nth(channels, i)), 'f', 1);
            G_GNUC_END_IGNORE_DEPRECATIONS
            qCDebug(TELLY_STREAM).noquote() << "sound level (dB, -700 or less is silence):" << db.join(QStringLiteral(" "));
        }
    } else if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_WARNING) {
        GError *err = nullptr;
        gchar *details = nullptr;
        gst_message_parse_warning(msg, &err, &details);
        qCWarning(TELLY_STREAM) << "GStreamer:" << (err ? err->message : "") << details;
        if (err)
            g_error_free(err);
        g_free(details);
    } else if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ERROR) {
        GError *err = nullptr;
        gchar *details = nullptr;
        gst_message_parse_error(msg, &err, &details);
        const QString text = err ? QString::fromUtf8(err->message) : QStringLiteral("unknown error");
        const bool fromEncoder = qstrcmp(GST_OBJECT_NAME(GST_MESSAGE_SRC(msg)), "enc") == 0;
        qCWarning(TELLY_STREAM) << "GStreamer error from" << GST_OBJECT_NAME(GST_MESSAGE_SRC(msg)) << ":" << text << details;
        if (err)
            g_error_free(err);
        g_free(details);
        auto *stream = static_cast<Stream *>(self);
        QMetaObject::invokeMethod(
            stream,
            [stream, text, fromEncoder] {
                stream->onPipelineError(text, fromEncoder);
            },
            Qt::QueuedConnection);
    }
    return G_SOURCE_CONTINUE;
}

void Stream::onData(const QByteArray &data)
{
    bool waiting = false;
    for (const Viewer &v : std::as_const(m_viewers))
        waiting |= !v.ready;
    const int start = waiting ? m_scanner.scan(data) : -1;
    // A file is not live, so smooth playback matters more than delay there.
    const double seconds = m_options.file.isEmpty() ? MAX_BEHIND_SECONDS : FILE_MAX_BEHIND_SECONDS;
    const qint64 maxBehind = qint64(m_bitrate) * 1000 / 8 * seconds;
    if (!m_viewers.isEmpty() && m_bitrate < m_options.bitrate && m_sinceSlowdown.elapsed() > CALM_MS) {
        setBitrate(std::min(m_options.bitrate, m_bitrate * FASTER_PERCENT / 100));
        m_sinceSlowdown.restart();
    }

    QList<QTcpSocket *> drop;
    for (Viewer &v : m_viewers) {
        if (!v.ready) {
            if (start < 0)
                continue;
            v.ready = true;
            v.pending.append(m_scanner.tables() + data.mid(start));
        } else {
            v.pending.append(data);
        }
        if (v.pending.size() > maxBehind) {
            // The viewer fell behind, like a TV that pauses reading while it starts or a
            // slow Wi-Fi moment. Old video only adds delay: drop it and wait for a keyframe.
            if (v.sinceDrained.elapsed() > STALLED_MS) {
                drop.append(v.socket);
                continue;
            }
            qCDebug(TELLY_STREAM) << "viewer fell behind by" << v.pending.size() / 1024 << "KiB, skipping ahead to the newest picture";
            // The front may be the rest of a packet the socket already has half of.
            v.pending.truncate(v.pending.size() % TS_PACKET);
            v.ready = false;
            flush(v);
            slowDown();
            continue;
        }
        flush(v);
    }
    for (QTcpSocket *s : drop) {
        qCInfo(TELLY_STREAM) << "dropped a viewer that stopped reading";
        dropViewer(s);
    }
}

void Stream::slowDown()
{
    // Sending less is the only way to stop falling behind on a slow network, and a fresh
    // keyframe lets the viewer show the newest picture at once instead of after a second.
    if (m_bitrate > MIN_BITRATE)
        setBitrate(std::max(MIN_BITRATE, m_bitrate * SLOWER_PERCENT / 100));
    m_sinceSlowdown.restart();
    if (m_encoderPad) {
        GstStructure *s = gst_structure_new("GstForceKeyUnit", "all-headers", G_TYPE_BOOLEAN, TRUE, nullptr);
        gst_pad_send_event(m_encoderPad, gst_event_new_custom(GST_EVENT_CUSTOM_UPSTREAM, s));
    }
}

void Stream::setBitrate(int kbps)
{
    if (kbps == m_bitrate || !m_pipeline)
        return;
    GstElement *enc = gst_bin_get_by_name(GST_BIN(m_pipeline), "enc");
    if (!enc)
        return;
    const bool inBits = m_candidates.value(m_candidate) == QLatin1String("openh264enc");
    g_object_set(enc, "bitrate", guint(inBits ? kbps * 1000 : kbps), nullptr);
    gst_object_unref(enc);
    qCInfo(TELLY_STREAM) << "video bitrate" << m_bitrate << "to" << kbps << "kbit/s";
    m_bitrate = kbps;
}

void Stream::flush(Viewer &v)
{
    // Keep only a little in the socket, so most of what waits can still be dropped.
    const qint64 room = SOCKET_CHUNK - v.socket->bytesToWrite();
    if (room <= 0 || v.pending.isEmpty())
        return;
    const qint64 n = std::min<qint64>(room, v.pending.size());
    v.socket->write(v.pending.constData(), n);
    v.pending.remove(0, n);
    if (v.pending.isEmpty())
        v.sinceDrained.restart();
}

void Stream::onConnection()
{
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        socket->setParent(this);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
            onRequest(socket);
        });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            dropViewer(socket);
        });
    }
}

void Stream::onRequest(QTcpSocket *socket)
{
    for (const Viewer &v : std::as_const(m_viewers)) {
        if (v.socket == socket) {
            socket->readAll(); // nothing more to read from a viewer
            return;
        }
    }
    QByteArray head = socket->property("head").toByteArray() + socket->readAll();
    if (!head.contains("\r\n\r\n")) {
        if (head.size() > 16384)
            socket->abort();
        else
            socket->setProperty("head", head);
        return;
    }
    qCDebug(TELLY_STREAM).noquote() << "request from" << socket->peerAddress().toString() << "\n" << head.trimmed();
    if (m_options.hls) {
        serveFile(socket, head);
        return;
    }
    const bool isHead = head.startsWith("HEAD ");
    const bool isGet = head.startsWith("GET ");
    if (!isHead && !isGet) {
        socket->write("HTTP/1.1 405 Method Not Allowed\r\nConnection: close\r\n\r\n");
        socket->disconnectFromHost();
        return;
    }
    const QByteArray headers = QByteArrayLiteral("HTTP/1.1 200 OK\r\nContent-Type: video/mpeg")
        + "\r\ntransferMode.dlna.org: Streaming\r\ncontentFeatures.dlna.org: " + Renderer::features()
        + "\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
    socket->write(headers);
    if (isHead) {
        socket->disconnectFromHost();
        return;
    }
    socket->setSocketOption(QAbstractSocket::SendBufferSizeSocketOption, SEND_BUFFER);
    socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    Viewer viewer;
    viewer.socket = socket;
    viewer.sinceDrained.start();
    m_viewers.append(viewer);
    connect(socket, &QTcpSocket::bytesWritten, this, [this, socket] {
        for (Viewer &v : m_viewers) {
            if (v.socket == socket) {
                flush(v);
                break;
            }
        }
    });
    qCInfo(TELLY_STREAM) << "viewer opened the stream:" << socket->peerAddress().toString();
    Q_EMIT viewerOpened(socket->peerAddress().toString());
}

void Stream::dropViewer(QTcpSocket *socket)
{
    bool wasViewer = false;
    for (qsizetype i = 0; i < m_viewers.size(); ++i) {
        if (m_viewers[i].socket == socket) {
            m_viewers.removeAt(i);
            wasViewer = true;
            break;
        }
    }
    socket->disconnect(this);
    socket->abort();
    socket->deleteLater();
    if (wasViewer) {
        qCInfo(TELLY_STREAM) << "viewer closed the stream";
        Q_EMIT viewerClosed();
    }
}

void Stream::checkPlaylist()
{
    QFile playlist(m_hlsDir->filePath(QStringLiteral("media.m3u8")));
    if (!playlist.open(QIODevice::ReadOnly))
        return;
    // Two segments give the player something to start with and one to fetch next.
    if (playlist.readAll().count("#EXTINF") >= 2) {
        m_playlistCheck.stop();
        qCDebug(TELLY_STREAM) << "the HLS playlist is ready";
        Q_EMIT mediaReady();
    }
}

void Stream::serveFile(QTcpSocket *socket, const QByteArray &head)
{
    // Only our own playlist and segments, nothing else from the folder or the disk.
    static const QRegularExpression request(QStringLiteral("^(GET|HEAD|OPTIONS) /(screen\\.m3u8|media\\.m3u8|segment\\d{5}\\.ts)(\\?\\S*)? HTTP"));
    const auto match = request.match(QString::fromLatin1(head.left(head.indexOf('\r'))));
    const QByteArray cors = "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Headers: *\r\n";

    QByteArray reply;
    if (!match.hasMatch()) {
        reply = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n" + cors + "Connection: close\r\n\r\n";
    } else if (match.captured(1) == QLatin1String("OPTIONS")) {
        reply = "HTTP/1.1 204 No Content\r\n" + cors + "Access-Control-Allow-Methods: GET, HEAD, OPTIONS\r\nConnection: close\r\n\r\n";
    } else {
        QFile file(m_hlsDir->filePath(match.captured(2)));
        const bool isMaster = match.captured(2) == QLatin1String("screen.m3u8");
        if (!isMaster && !file.open(QIODevice::ReadOnly)) {
            reply = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n" + cors + "Connection: close\r\n\r\n";
        } else {
            const QByteArray body = isMaster ? masterPlaylist() : file.readAll();
            const bool isPlaylist = match.captured(2).endsWith(QLatin1String(".m3u8"));
            reply = "HTTP/1.1 200 OK\r\nContent-Type: " + QByteArray(isPlaylist ? "application/vnd.apple.mpegurl" : "video/mp2t")
                + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nCache-Control: no-cache\r\n" + cors + "Connection: close\r\n\r\n";
            if (match.captured(1) == QLatin1String("GET"))
                reply += body;

            m_hlsIdle.start();
            if (!m_hlsWatching) {
                m_hlsWatching = true;
                qCInfo(TELLY_STREAM) << "viewer opened the stream:" << socket->peerAddress().toString();
                Q_EMIT viewerOpened(socket->peerAddress().toString());
            }
        }
    }
    socket->write(reply);
    socket->disconnectFromHost();
}

QByteArray Stream::masterPlaylist() const
{
    // Players like Chromecast guess the codecs when a playlist does not name them, and often
    // guess there is no sound. This top playlist names them and points to the real one.
    const QString codecs = m_hasAudio ? m_videoCodec + QStringLiteral(",mp4a.40.2") : m_videoCodec;
    return QStringLiteral(
               "#EXTM3U\n#EXT-X-VERSION:3\n"
               "#EXT-X-STREAM-INF:BANDWIDTH=%1,CODECS=\"%2\",RESOLUTION=%3x%4,FRAME-RATE=%5\n"
               "media.m3u8\n")
        .arg((m_options.bitrate + 200) * 1000)
        .arg(codecs)
        .arg(m_options.width)
        .arg(m_options.height)
        .arg(m_options.fps)
        .toUtf8();
}
