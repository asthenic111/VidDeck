// VidDeck 1.36.0: manual check of a long idle on a real device (not a ctest:
// it needs an audio device).
//
//   audio-idle-check.exe [idle-seconds] [play-seconds] [--output=NAME] [--level=X] [--plain]
//
// Builds the device end of the PROGRAM audio like the application: a live
// audiomixer (silence flagged GAP while nothing plays), vtrpondriftfollow,
// wasapi2sink with the idle-silence probe. A 1 s tick source is held back by
// a valve for idle-seconds, then plays for play-seconds. WASAPI loopback of
// the same endpoint (PC-clock timestamps) times every tick against the time
// it belongs to. Ticks at -120 dBFS by default (below hearing).
// Prints the follower state every minute and, after playing, each tick's
// offset: a jump after the idle (the 1.35.10 crackle) shows as a step.
#include "audio_drift_follow.h"
#include "audio_idle_silence.h"

#include <gst/gst.h>
#include <gst/base/gstbasesink.h>

#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

#include <QCoreApplication>
#include <QString>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

float gLevel = 1e-6F;

struct Capture {
    std::mutex mutex;
    std::vector<double> onsets;  // PC ns
    std::atomic<bool> stop{false};
    std::atomic<bool> ready{false};
    bool failed = false;
};

std::wstring findOutput(const std::wstring &part, std::string &label) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> devices;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))
        || FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices)))
        return {};
    UINT count = 0;
    devices->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        ComPtr<IPropertyStore> store;
        if (FAILED(devices->Item(i, &device)) || FAILED(device->OpenPropertyStore(STGM_READ, &store))) continue;
        PROPVARIANT name;
        PropVariantInit(&name);
        if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &name)) && name.vt == VT_LPWSTR) {
            const QString text = QString::fromWCharArray(name.pwszVal);
            if (text.contains(QString::fromStdWString(part), Qt::CaseInsensitive)) {
                LPWSTR id = nullptr;
                device->GetId(&id);
                std::wstring result = id ? id : L"";
                CoTaskMemFree(id);
                label = text.toUtf8().toStdString();
                PropVariantClear(&name);
                return result;
            }
        }
        PropVariantClear(&name);
    }
    return {};
}

void loopback(Capture &capture, std::wstring deviceId) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> reader;
    WAVEFORMATEX *mix = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
    if (SUCCEEDED(hr)) hr = deviceId.empty() ? enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)
                                             : enumerator->GetDevice(deviceId.c_str(), &device);
    if (SUCCEEDED(hr)) hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client);
    if (SUCCEEDED(hr)) hr = client->GetMixFormat(&mix);
    if (SUCCEEDED(hr)) hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 200000, 0, mix, nullptr);
    if (SUCCEEDED(hr)) hr = client->GetService(IID_PPV_ARGS(&reader));
    if (SUCCEEDED(hr)) hr = client->Start();
    if (FAILED(hr) || mix->wBitsPerSample != 32) {
        capture.failed = true;
        capture.ready = true;
        return;
    }
    const int channels = mix->nChannels;
    const double rate = mix->nSamplesPerSec;
    const float threshold = gLevel * 0.3F;
    capture.ready = true;
    int silent = int(rate);
    while (!capture.stop) {
        Sleep(5);
        UINT32 packet = 0;
        while (SUCCEEDED(reader->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE *data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            UINT64 qpc = 0;
            if (FAILED(reader->GetBuffer(&data, &frames, &flags, nullptr, &qpc))) break;
            const auto *samples = reinterpret_cast<const float *>(data);
            for (UINT32 i = 0; i < frames; ++i) {
                const float value = (flags & AUDCLNT_BUFFERFLAGS_SILENT) ? 0.0F
                    : std::abs(samples[size_t(i) * size_t(channels)]);
                if (value > threshold && silent > int(rate / 100)) {
                    std::lock_guard lock(capture.mutex);
                    capture.onsets.push_back(double(qpc) * 100.0 + double(i) / rate * 1e9);
                }
                silent = value > threshold ? 0 : silent + 1;
            }
            reader->ReleaseBuffer(frames);
        }
    }
    client->Stop();
    CoTaskMemFree(mix);
}

bool gPlain = false;  // --plain: no follower, to tell device glitches from follower ones

void printFollower(GstElement *follow, const char *when) {
    if (gPlain) return;
    gboolean active = FALSE;
    double ppm = 0, errorMs = 0, offsetMs = 0;
    guint jumps = 0;
    gboolean synced = FALSE;
    double progress = 0;
    g_object_get(follow, "active", &active, "ppm", &ppm, "error-ms", &errorMs, "offset-ms", &offsetMs,
                 "jumps", &jumps, "synced", &synced, "progress", &progress, nullptr);
    std::printf("%s: active %d, rate change %+.1f ppm, error %+.2f ms, offset %+.2f ms, jumps %u, synced %d, progress %.0f%%%c",
                when, int(active), ppm, errorMs, offsetMs, jumps, int(synced), progress * 100.0, 10);
    std::fflush(stdout);
}

void pumpBus(GstBus *bus) {
    while (GstMessage *message = gst_bus_pop(bus)) {
        if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR || GST_MESSAGE_TYPE(message) == GST_MESSAGE_WARNING) {
            GError *e = nullptr;
            if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR) gst_message_parse_error(message, &e, nullptr);
            else gst_message_parse_warning(message, &e, nullptr);
            std::printf("bus: %s%c", e ? e->message : "?", 10);
            if (e) g_error_free(e);
        }
        gst_message_unref(message);
    }
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    gst_init(&argc, &argv);
    vtrpon::registerAudioDriftFollow();
    int idleSeconds = 3600, playSeconds = 300, numbers = 0;
    std::wstring outputName;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg.startsWith(QLatin1String("--output="))) outputName = arg.mid(9).toStdWString();
        else if (arg == QLatin1String("--plain")) gPlain = true;
        else if (arg.startsWith(QLatin1String("--level="))) gLevel = arg.mid(8).toFloat();
        else if (numbers++ == 0) idleSeconds = std::max(0, arg.toInt());
        else playSeconds = std::max(10, arg.toInt());
    }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string label = "default";
    const std::wstring outputId = outputName.empty() ? std::wstring() : findOutput(outputName, label);
    if (!outputName.empty() && outputId.empty()) {
        std::printf("device not found%c", 10);
        return 2;
    }
    std::printf("output: %s, idle %d s, play %d s, level %g%s%c", label.c_str(), idleSeconds, playSeconds,
                double(gLevel), gPlain ? ", plain (no follower)" : "", 10);

    Capture capture;
    std::thread reader(loopback, std::ref(capture), outputId);
    while (!capture.ready) Sleep(10);
    if (capture.failed) { std::printf("loopback failed%c", 10); return 2; }

    const std::string device = outputId.empty() ? ""
        : " device=\"" + QString::fromStdWString(outputId).toStdString() + "\"";
    const std::string text =
        "audiomixer name=mix force-live=true ignore-inactive-pads=true ! "
        "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved ! "
        + std::string(gPlain ? "identity name=follow ! wasapi2sink name=out slave-method=none" : "vtrpondriftfollow name=follow ! wasapi2sink name=out")
        + " continue-on-error=true" + device + " "
        "audiotestsrc is-live=true wave=ticks freq=1000 volume=" + std::to_string(gLevel) + " samplesperbuffer=480 ! "
        "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved ! "
        "valve name=hold drop=true drop-mode=forward-sticky-events ! mix.";
    GError *error = nullptr;
    GstElement *pipeline = gst_parse_launch(text.c_str(), &error);
    if (error) { std::printf("%s%c", error->message, 10); return 2; }
    GstClock *system = gst_system_clock_obtain();
    gst_pipeline_use_clock(GST_PIPELINE(pipeline), system);
    vtrpon::keepSkewCorrectionWhileIdle(pipeline, "out");
    GstElement *follow = gst_bin_get_by_name(GST_BIN(pipeline), "follow");
    GstElement *hold = gst_bin_get_by_name(GST_BIN(pipeline), "hold");
    GstElement *out = gst_bin_get_by_name(GST_BIN(pipeline), "out");
    GstBus *bus = gst_element_get_bus(pipeline);
    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    gst_element_get_state(pipeline, nullptr, nullptr, 10 * GST_SECOND);

    for (int t = 0; t < idleSeconds; ++t) {
        Sleep(1000);
        pumpBus(bus);
        if (std::getenv("CHECK_EARLY") && t < 240 && (t + 1) % 5 == 0) {
            const std::string when = "idle " + std::to_string(t + 1) + " s";
            printFollower(follow, when.c_str());
        } else if ((t + 1) % 60 == 0) {
            const std::string when = "idle " + std::to_string((t + 1) / 60) + " min";
            printFollower(follow, when.c_str());
        }
    }
    {
        std::lock_guard lock(capture.mutex);
        capture.onsets.clear();  // nothing should have sounded while idle
    }
    const double playStart = double(gst_clock_get_time(system));
    // Trace what reaches the follower and the sink around the start.
    static std::atomic<int> traceLeft{0};
    auto trace = [](GstPad *pad, GstPadProbeInfo *info, gpointer) -> GstPadProbeReturn {
        GstBuffer *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
        static std::atomic<int> allLeft{0};
        if (std::getenv("CHECK_TRACE_ALL") && traceLeft.load() > 0 && allLeft.load() == 0) allLeft = 40;
        const bool printAll = allLeft.load() > 0 && traceLeft.load() > 0;
        if (printAll) allLeft.fetch_sub(1);
        if (buffer && traceLeft.load() > 0
            && (printAll || GST_BUFFER_IS_DISCONT(buffer) || GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_RESYNC))) {
            gchar *name = gst_object_get_path_string(GST_OBJECT(pad));
            std::printf("  %s: %s%s%s pts %.4f s dur %.4f%c", name, GST_BUFFER_IS_DISCONT(buffer) ? "DISCONT " : "",
                        GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_RESYNC) ? "RESYNC " : "",
                        GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_GAP) ? "GAP " : "",
                        double(GST_BUFFER_PTS(buffer)) / 1e9, double(GST_BUFFER_DURATION(buffer)) / 1e9, 10);
            g_free(name);
        }
        return GST_PAD_PROBE_OK;
    };
    for (GstElement *element : {follow, out}) {
        GstPad *pad = gst_element_get_static_pad(element, "sink");
        gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, trace, nullptr, nullptr);
        gst_object_unref(pad);
    }
    traceLeft = 1;
    printFollower(follow, "before play");
    g_object_set(hold, "drop", FALSE, nullptr);
    std::printf("play starts%c", 10);
    for (int i = 1; i <= 30; ++i) {
        Sleep(100);
        double raw = 0;
        if (!gPlain) g_object_get(follow, "raw-ms", &raw, nullptr);
        const std::string when = "  +" + std::to_string(i * 100) + " ms (raw " + std::to_string(raw) + ")";
        printFollower(follow, when.c_str());
    }
    traceLeft = 0;
    for (int t = 0; t < playSeconds; ++t) {
        Sleep(1000);
        pumpBus(bus);
        if ((t + 1) % 60 == 0 || t + 1 == 10) {
            const std::string when = "play " + std::to_string(t + 1) + " s";
            printFollower(follow, when.c_str());
        }
    }
    const double base = double(gst_element_get_base_time(pipeline));
    const double latency = double(gst_base_sink_get_latency(GST_BASE_SINK(out)));
    gst_element_set_state(pipeline, GST_STATE_NULL);
    capture.stop = true;
    reader.join();

    std::vector<double> onsets;
    {
        std::lock_guard lock(capture.mutex);
        onsets = capture.onsets;
    }
    std::printf("latency %.1f ms, %zu ticks heard while playing%c", latency / 1e6, onsets.size(), 10);
    if (onsets.size() < 5) return 1;
    std::vector<double> late;
    for (double onset : onsets) {
        if (onset < playStart) continue;
        const double belongs = std::round((onset - base - latency) / 1e9);
        late.push_back((onset - (base + belongs * 1e9 + latency)) / 1e6);
    }
    const auto range = std::minmax_element(late.begin(), late.end());
    double sum = 0;
    for (double v : late) sum += v;
    std::printf("tick leaves PC time + %.3f ms on average; varies %.3f ms (%.3f .. %.3f)%c",
                sum / double(late.size()), *range.second - *range.first, *range.first, *range.second, 10);
    double biggestStep = 0;
    for (size_t i = 1; i < late.size(); ++i) biggestStep = std::max(biggestStep, std::abs(late[i] - late[i - 1]));
    std::printf("largest step between ticks %.3f ms%c", biggestStep, 10);
    for (size_t i = 0; i < late.size(); ++i) std::printf("%zu:%.2f ", i, late[i]);
    std::printf("%c", 10);
    gst_object_unref(bus);
    gst_object_unref(out);
    gst_object_unref(hold);
    gst_object_unref(follow);
    gst_object_unref(pipeline);
    gst_object_unref(system);
    return 0;
}
