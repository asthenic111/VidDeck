#pragma once

// VidDeck 1.23.2: Program output stall rules (pure logic, unit tested).
//
// A stall is either
//   * Render: the Program compositor, which renders continuously (black at
//     60 fps while OFF AIR), has not finished a frame for kStallMs, or
//   * OnAirFrames: a video clip is ON AIR and playing (not paused, not at its
//     end, not a still image, not fully covered by FTB, rate != 0) and its
//     deck has delivered no new frame for kStallMs (or three frame intervals
//     for very low frame rates), ignoring the first kGraceMs after any
//     intentional timeline change (TAKE, seek, play/pause, rate, ...).

#include <QtGlobal>

#include <algorithm>

namespace vtrpon {

struct ProgramStallInputs {
    // Compositor
    bool compositorRunning = false;
    qint64 renderAgeMs = -1;
    // ON AIR clip
    bool onAir = false;
    bool playing = false;
    bool hasVideo = false;
    bool stillImage = false;
    bool ended = false;       // end of stream reported / end-hold / near the end
                              // / the video branch reached EOS (audio goes on)
    bool reopening = false;   // the deck is reopening the clip (decoder retry)
    bool ftbCovered = false;  // FTB fully covers the picture
    double rate = 1.0;
    qint64 timelineChangeAgeMs = -1;
    qint64 frameAgeMs = -1;
    qint64 frameIntervalMs = -1;
};

enum class ProgramStall { None, Render, OnAirFrames };

constexpr qint64 kProgramStallMs = 1000;
constexpr qint64 kProgramStallGraceMs = 1500;
// VidDeck 1.23.2: after a TAKE/seek/resume the first new frame may take
// long (long-GOP 4K, software or interlaced decoding, network files).
constexpr qint64 kProgramFirstFrameMs = 5000;

inline bool programRenderAliveFor(bool compositorRunning, qint64 renderAgeMs)
{
    return compositorRunning && renderAgeMs >= 0 && renderAgeMs < kProgramStallMs;
}

inline qint64 programFrameStallThresholdMs(qint64 frameIntervalMs)
{
    return (std::max)(kProgramStallMs, frameIntervalMs > 0 ? 3 * frameIntervalMs : 0);
}

inline ProgramStall evaluateProgramStall(const ProgramStallInputs &in)
{
    if (in.compositorRunning && in.renderAgeMs >= kProgramStallMs) {
        return ProgramStall::Render;
    }
    if (!in.compositorRunning || !in.onAir || !in.playing || !in.hasVideo
        || in.stillImage || in.ended || in.reopening || in.ftbCovered
        || in.rate == 0.0) {
        return ProgramStall::None;
    }
    if (in.timelineChangeAgeMs >= 0 && in.timelineChangeAgeMs < kProgramStallGraceMs) {
        return ProgramStall::None;
    }
    if (in.frameAgeMs < 0) {
        return ProgramStall::None; // no frame bookkeeping for this deck
    }
    const qint64 threshold = programFrameStallThresholdMs(in.frameIntervalMs);
    // VidDeck 1.23.2: a frame older than the last timeline change (e.g. the
    // preroll before the TAKE) says nothing about the new timeline. Until
    // the first new frame arrives, judge the time since the change against
    // the generous first-frame limit.
    if (in.timelineChangeAgeMs >= 0 && in.frameAgeMs > in.timelineChangeAgeMs) {
        return in.timelineChangeAgeMs >= (std::max)(kProgramFirstFrameMs, threshold)
            ? ProgramStall::OnAirFrames : ProgramStall::None;
    }
    return in.frameAgeMs >= threshold ? ProgramStall::OnAirFrames : ProgramStall::None;
}

inline const char *programStallName(ProgramStall stall)
{
    switch (stall) {
    case ProgramStall::Render: return "render";
    case ProgramStall::OnAirFrames: return "on-air-frames";
    case ProgramStall::None: break;
    }
    return "none";
}

} // namespace vtrpon
