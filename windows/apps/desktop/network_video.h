#pragma once
#include "network_video_source.h"
#include <QByteArray>
#include <QList>
#include <QString>
#include <array>
#include <memory>

typedef struct _GstBuffer GstBuffer;
struct ID3D11RenderTargetView;

namespace vtrpon {
enum class NetworkVideoKind { Composite, Fill, Key, Alpha };
constexpr unsigned networkVideoBit(NetworkVideoKind kind) { return 1u << unsigned(kind); }
struct NetworkVideoSettings {
    bool outputEnabled = false;
    QString outputName;
    bool compositeEnabled = true, fillEnabled = false, keyEnabled = false, alphaEnabled = false;
    bool premultipliedFill = false;
    unsigned outputMask() const {
        return (compositeEnabled ? 1u : 0u) | (fillEnabled ? 2u : 0u)
            | (keyEnabled ? 4u : 0u) | (alphaEnabled ? 8u : 0u);
    }
    bool operator==(const NetworkVideoSettings &) const = default;
};
struct NetworkVideoState {
    struct Output {
        QString name, error;
        bool ready = false, running = false;
        quint64 sentFrames = 0;
    };
    std::array<Output, 4> outputs;
    QString error;
    bool outputRunning = false;
    quint64 sentFrames = 0;
};
QString networkVideoOutputName(const NetworkVideoSettings &settings, NetworkVideoKind kind);
QString networkVideoAddonPath();
bool networkVideoAddonInstalled();
NetworkVideoSettings savedNetworkVideoSettings();
// VidDeck 1.39.4: Settings > NDI "Enable NDI output" (ndi_outputs.h). Off:
// nothing is sent over NDI, and the audio routed to NDI is left out of the
// programme pipeline (from its next start).
bool ndiOutputEnabledSetting();
void applyNetworkVideoSettings(const NetworkVideoSettings &settings);
void saveNetworkVideoSettings(const NetworkVideoSettings &settings);
// VidDeck 1.23.0 (Audio Only projects): stops every NDI output while
// suppressed. Nothing is saved; the last applied
// settings come back when the suppression ends.
void setNetworkVideoOutputSuppressed(bool suppressed);
bool networkVideoOutputSuppressed();
// The settings in effect: outputEnabled is off while suppressed.
NetworkVideoSettings effectiveNetworkVideoSettings(const NetworkVideoSettings &settings, bool suppressed);
NetworkVideoState networkVideoState();

class NetworkVideoRuntime final {
public:
    NetworkVideoRuntime();
    ~NetworkVideoRuntime();
    void requestShutdown();
    bool shutdownComplete() const;
private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

// Nonblocking, bounded publications. Called on the compositor/audio threads.
quint64 networkVideoOutputGeneration();
unsigned networkVideoOutputMask();
qint64 networkVideoTimecode();
// Both buffers belong to the same render. Alpha pixels are premultiplied BGRA.
void publishNetworkVideo(QByteArray composite, QByteArray alpha, int width, int height,
                         quint64 generation, qint64 timecode);
// VidDeck 1.14.2: NDI audio comes from the stereo PROGRAM mix, or from an
// extra audio output routed to NDI (1-16 channels). Only the selected source
// is sent.
enum class NetworkAudioSource { Program, Routed };
void setNetworkAudioSource(NetworkAudioSource source);
void publishNetworkAudio(GstBuffer *buffer, qint64 timecode = 0, int channels = 2,
                         NetworkAudioSource source = NetworkAudioSource::Program);
void reportNetworkVideoOutputError(const QString &message);

// VidDeck 1.38.0: the preview output's own NDI source (video only), apart
// from the OUT 1 NDI outputs above. One sender; frames come from the
// compositor's draw thread through NetworkVideoOutput(true).
struct PreviewNetworkVideoState {
    QString name, error;
    bool running = false;
    quint64 sentFrames = 0;
};
void setPreviewNetworkVideoOutput(bool enabled, const QString &name);
quint64 previewNetworkVideoGeneration();
void publishPreviewNetworkVideo(QByteArray pixels, int width, int height, quint64 generation,
                                qint64 timecode);
PreviewNetworkVideoState previewNetworkVideoState();
void reportPreviewNetworkVideoError(const QString &message);

class NetworkVideoOutput final {
public:
    explicit NetworkVideoOutput(bool preview = false);
    ~NetworkVideoOutput();
    void publish(ID3D11RenderTargetView *target, ID3D11RenderTargetView *alpha = nullptr,
                 qint64 timecode = 0);
private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}
