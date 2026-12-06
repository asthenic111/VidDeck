#pragma once

#include <QElapsedTimer>
#include <QWidget>

#include <array>

class QPaintEvent;
class QEvent;

class AudioMeterWidget final : public QWidget
{
public:
    explicit AudioMeterWidget(QWidget *parent = nullptr);

    void setCompactStripMode(bool compact);
    void setExtendedTopRange(bool extended);
    // Returns true while release, cell fade, or clip hold needs another sample.
    bool setPeakLevelsDbfs(double leftPeakDb, double rightPeakDb, bool clipped);
    // VidDeck: momentary loudness (ITU-R BS.1770, 400 ms) for LUFS/LKFS mode.
    void setMomentaryLoudness(double lufs);
    void clearLoudness();
    void resetToSilence();

protected:
    void changeEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    double leftPeakDb_ = -60.0;
    double rightPeakDb_ = -60.0;
    QElapsedTimer releaseClock_;
    QElapsedTimer clipClock_;
    qint64 clipUntilMs_ = 0;
    bool clipIndicatorOn_ = false;
    bool animationPending_ = false;
    bool compactStripMode_ = false;
    bool extendedTopRange_ = false;
    // Peak readout, held so the figure can be read (dBFS).
    double heldPeakDb_ = -60.0;
    QElapsedTimer heldPeakClock_;
    double loudnessLufs_ = -70.0;
    bool hasLoudness_ = false;
    // Per-channel peak hold line for the continuous (flat skin) meter.
    double leftHoldDb_ = -60.0;
    double rightHoldDb_ = -60.0;
    QElapsedTimer leftHoldClock_;
    QElapsedTimer rightHoldClock_;
};
