#pragma once

#include "video_frame_capture.h"

#include <cstdint>
#include <array>
#include <vector>
#include <cstddef>
#include <memory>
#include <string>

typedef struct _GstElement GstElement;
typedef struct _GstContext GstContext;

// VidDeck 1.29: refresh rate of the ON AIR monitor (15 = single view, 10 =
// the 4-split view, like OUT 2 / OUT 3). Any thread.
void setProgramMonitorFrameRate(int framesPerSecond);
// VidDeck 1.33.0: frames handed to the ON AIR monitor so far (the footer
// shows the preview's frame rate from it). Any thread.
std::uint64_t programMonitorFramesShown();

class ProgramGpuCompositor final
{
public:
    struct OutputGeometry {
        std::uint32_t width = 1920;
        std::uint32_t height = 1080;
    };

    ProgramGpuCompositor(std::uintptr_t fullscreenWindowHandle,
                         std::uintptr_t monitorWindowHandle,
                         OutputGeometry outputGeometry = {});
    ~ProgramGpuCompositor();

    ProgramGpuCompositor(const ProgramGpuCompositor &) = delete;
    ProgramGpuCompositor &operator=(const ProgramGpuCompositor &) = delete;

    bool start();
    bool configureDeckInput(int deckIndex, GstElement *playbin,
                            GstElement *appSink);
    bool tryConfigureDeckInput(int deckIndex, GstElement *playbin,
                               GstElement *appSink);
    void setDeckFrameUpdatesEnabled(int deckIndex, bool enabled);
    bool suspendDeckFrameUpdatesAndClear(int deckIndex);
    bool configureDskInput(int dskIndex, GstElement *pipeline,
                           GstElement *appSink);
    GstContext *createInputContext() const;
    void clearDeckFrame(int deckIndex);
    void clearDskFrame(int dskIndex);
    bool deckFrameReady(int deckIndex) const;
    bool dskFrameReady(int dskIndex) const;
    bool setDeckLayers(int upperDeck, float upperOpacity,
                       int lowerDeck, float lowerOpacity);
    bool setDskLayers(int upperDsk, float upperOpacity,
                      int lowerDsk, float lowerOpacity);
    bool takeDskRenderError();
    bool takeRuntimeError(std::string &detail);
    void setItemFadeProgress(float progress);
    void setFtbCoverage(float coverage);
    void setBackgroundColor(std::uint32_t rgb);
    bool prepareShutdown();
    bool stop();
    VideoFrameCapture captureStillFrame() const;
    bool isAvailable() const;
    std::uint64_t presentedFrameCount() const;
    // VidDeck playout health: fullscreen presents later than 1.5 frames, and
    // frames missing in a deck's decoded sequence.
    std::uint64_t latePresentCount() const;
    // Fullscreen output keystone (output->source homography, row-major).
    void setOutputKeystone(const std::array<float, 9> &homography, bool enabled);
    // VidDeck: crosshatch test pattern through the keystone (adjustment aid).
    void setOutputCrosshatch(bool enabled);
    // VidDeck 1.26: keystone of the NDI program output (output 1; 0 was DeckLink)
    // program outputs, and their crosshatch while it is adjusted.
    void setExtraOutputKeystone(int output, const std::array<float, 9> &homography, bool enabled);
    void setExtraOutputCrosshatch(int output, bool enabled);
    // VidDeck 1.38.0: preview output windows (native HWNDs) that show OUT 1
    // with the preview overlay; guides picks the overlay with guides.
    // Called on the GUI thread; replaces the previous set.
    struct PreviewTarget {
        std::uintptr_t window = 0;
        bool guides = false;
    };
    void setPreviewOutputTargets(const std::vector<PreviewTarget> &targets);
    std::uint64_t deckDroppedFrames(int deck) const;
    std::uint64_t renderedFrameCount() const;

    // VidDeck 1.23.2: Program output health. Cheap and safe to call while the
    // output or a deck streaming thread is blocked (atomics and leaf locks).
    // Ages are milliseconds since the event, -1 when it never happened.
    struct Health {
        bool running = false;
        std::uint64_t renderCount = 0;
        std::int64_t renderAgeMs = -1;
        std::uint64_t presentCount = 0;
        const char *drawPhase = "idle";
        std::int64_t drawPhaseAgeMs = -1;
        std::uint32_t drawThreadId = 0;
        std::size_t pendingReleases = 0;
        std::array<std::uint64_t, 2> deckFrames{};
        std::array<std::int64_t, 2> deckFrameAgeMs{-1, -1};
        std::array<std::int64_t, 2> deckFrameIntervalMs{-1, -1};
        std::array<bool, 2> deckUpdatesEnabled{};
        std::array<bool, 2> deckVideoEos{}; // the deck's video branch ended
        // -1 when the callback bookkeeping was busy.
        std::array<int, 2> deckActiveCallbacks{};
    };
    Health health() const;
    // Media (stream) time in ms of the deck frame last drawn on Program, -1
    // when that deck has not been drawn since its source was bound/cleared.
    std::int64_t deckPresentedPositionMs(int deck) const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
