#include "audio_fader_scale.h"
#include "audio_meter_widget.h"

#include "audio_level_units.h"
#include "skins/controller_skin.h"

#include "controller_scaling.h"
#include "language_text.h"

#include <QEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QSizePolicy>

#include <algorithm>
#include <cmath>

namespace {

constexpr double kMeterFloorDb = -60.0;
constexpr double kReleaseDbPerSecond = 72.0;
constexpr qint64 kClipHoldMs = 500;
constexpr qint64 kReadoutHoldMs = 1500;

} // namespace

AudioMeterWidget::AudioMeterWidget(QWidget *parent)
    : QWidget(parent)
{
    setAccessibleName(vtrpon::uiText("audio_meter.stereo_accessible"));
    setFixedWidth(vtrpon::scalePx(64));
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    const auto showUnit = [this] {
        setToolTip(vtrpon::LevelDisplayNotifier::instance()->settings().unitLabel());
        update();
    };
    showUnit();
    connect(vtrpon::LevelDisplayNotifier::instance(),
            &vtrpon::LevelDisplayNotifier::changed, this, showUnit);
}

void AudioMeterWidget::setMomentaryLoudness(double lufs)
{
    hasLoudness_ = true;
    loudnessLufs_ = lufs;
    if (vtrpon::LevelDisplayNotifier::instance()->settings().unit
        == vtrpon::LevelUnit::Lufs) {
        update();
    }
}

void AudioMeterWidget::clearLoudness()
{
    hasLoudness_ = false;
    loudnessLufs_ = -70.0;
    update();
}

void AudioMeterWidget::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        setAccessibleName(vtrpon::uiText("audio_meter.stereo_accessible"));
    }
}

void AudioMeterWidget::setCompactStripMode(bool compact)
{
    if (compactStripMode_ == compact) {
        return;
    }
    compactStripMode_ = compact;
    if (compact) {
        // VidDeck: at least 25 px, but fill a wider column (e.g. the 36 px
        // SIG / LIM column) so the bars sit centred over the button.
        setMinimumWidth(vtrpon::scalePx(25));
        setMaximumWidth(QWIDGETSIZE_MAX);
    } else {
        setFixedWidth(vtrpon::scalePx(64));
    }
    update();
}

void AudioMeterWidget::setExtendedTopRange(bool extended)
{
    if (extendedTopRange_ == extended) {
        return;
    }
    extendedTopRange_ = extended;
    update();
}

bool AudioMeterWidget::setPeakLevelsDbfs(double leftPeakDb, double rightPeakDb,
                                         bool clipped)
{
    if (!clipClock_.isValid()) {
        clipClock_.start();
    }
    if (clipped) {
        clipUntilMs_ = clipClock_.elapsed() + kClipHoldMs;
    }
    const bool clipIndicatorOn = clipClock_.elapsed() < clipUntilMs_;
    const auto updateHold = [](double &hold, QElapsedTimer &clock, double peak) {
        if (!clock.isValid() || peak >= hold || clock.elapsed() > kReadoutHoldMs) {
            hold = peak;
            clock.start();
        }
    };
    updateHold(leftHoldDb_, leftHoldClock_, leftPeakDb);
    updateHold(rightHoldDb_, rightHoldClock_, rightPeakDb);
    const double incomingPeak = (std::max)(leftPeakDb, rightPeakDb);
    if (!heldPeakClock_.isValid() || incomingPeak >= heldPeakDb_
        || heldPeakClock_.elapsed() > kReadoutHoldMs) {
        if (std::abs(incomingPeak - heldPeakDb_) >= 0.1) update();  // readout shows 0.1 dB
        heldPeakDb_ = incomingPeak;
        heldPeakClock_.start();
    }
    bool visualChanged = clipIndicatorOn_ != clipIndicatorOn;
    clipIndicatorOn_ = clipIndicatorOn;
    // Continuous bars: repaint only when a bar moves by a visible amount.
    const double previousLeft = leftPeakDb_;
    const double previousRight = rightPeakDb_;
    const double elapsedSeconds = releaseClock_.isValid() && animationPending_
        ? releaseClock_.nsecsElapsed() / 1.0e9 : 0.0;
    if (!releaseClock_.isValid()) {
        leftPeakDb_ = leftPeakDb;
        rightPeakDb_ = rightPeakDb;
    } else {
        const double maximumDrop = kReleaseDbPerSecond * elapsedSeconds;
        const auto applyRelease = [maximumDrop](double current, double target) {
            return target >= current
                ? target : (std::max)(target, current - maximumDrop);
        };
        leftPeakDb_ = applyRelease(leftPeakDb_, leftPeakDb);
        rightPeakDb_ = applyRelease(rightPeakDb_, rightPeakDb);
    }
    releaseClock_.start();
    constexpr double kVisibleStepDb = 0.25;
    visualChanged |= std::abs(leftPeakDb_ - previousLeft) >= kVisibleStepDb
        || std::abs(rightPeakDb_ - previousRight) >= kVisibleStepDb;
    if (visualChanged) update();
    animationPending_ = clipIndicatorOn_
        || leftPeakDb_ > leftPeakDb
        || rightPeakDb_ > rightPeakDb;
    return animationPending_;
}

void AudioMeterWidget::resetToSilence()
{
    const bool visualChanged = leftPeakDb_ != kMeterFloorDb
        || rightPeakDb_ != kMeterFloorDb
        || clipIndicatorOn_;

    leftPeakDb_ = kMeterFloorDb;
    rightPeakDb_ = kMeterFloorDb;
    heldPeakDb_ = kMeterFloorDb;
    heldPeakClock_.invalidate();
    leftHoldDb_ = rightHoldDb_ = kMeterFloorDb;
    leftHoldClock_.invalidate();
    rightHoldClock_.invalidate();
    hasLoudness_ = false;
    loudnessLufs_ = -70.0;
    releaseClock_.invalidate();
    clipClock_.invalidate();
    clipUntilMs_ = 0;
    clipIndicatorOn_ = false;
    animationPending_ = false;

    if (visualChanged) {
        update();
    }
}

void AudioMeterWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (!compactStripMode_) {
        painter.fillRect(rect(), QColor(QStringLiteral("#101214")));
    }
    painter.setRenderHint(QPainter::Antialiasing, false);

    // VidDeck: compact strips put the level readout between the bars and the
    // L/R labels. The meter top stays aligned with the fader scale; the area
    // below the labels is covered by strip buttons.
    const int readoutRow = compactStripMode_ ? vtrpon::scalePx(12) : 0;
    const int meterTop = vtrpon::scalePx(
        compactStripMode_ ? (extendedTopRange_ ? 22 : 43) : 10);
    const int meterBottom = (std::max)(
        meterTop + 1,
        height() - readoutRow - vtrpon::scalePx(compactStripMode_ ? 55 : 26));
    const int meterHeight = meterBottom - meterTop;
    // VidDeck: in the fader strips the two bars grow with the meter width
    // (same as SIG / LIM under it) and stay centred; 25 px = 7 px bars.
    const int compactGap = vtrpon::scalePx(3);
    const int barWidth = compactStripMode_
        ? (std::max)(vtrpon::scalePx(3), (width() - 2 * vtrpon::scalePx(4) - compactGap) / 2)
        : vtrpon::scalePx(8);
    const int leftBarX = compactStripMode_
        ? (width() - (2 * barWidth + compactGap)) / 2
        : vtrpon::scalePx(9);
    const int rightBarX = compactStripMode_ ? leftBarX + barWidth + compactGap
                                            : vtrpon::scalePx(21);
    const int scaleX = vtrpon::scalePx(38);
    const int clipLedSize = vtrpon::scalePx(6);

    const QRect clipLed((width() - clipLedSize) / 2,
                        vtrpon::scalePx(
                            compactStripMode_ ? (extendedTopRange_ ? 8 : 29) : 1),
                        clipLedSize, clipLedSize);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QColor(clipIndicatorOn_ ? QStringLiteral("#48171a")
                                          : QStringLiteral("#151718")));
    painter.setBrush(QColor(clipIndicatorOn_ ? QStringLiteral("#85252b")
                                            : QStringLiteral("#292c2e")));
    painter.drawEllipse(clipLed);
    painter.restore();

    const bool faderScale = compactStripMode_;
    const auto yForDb = [meterTop, meterBottom, meterHeight, faderScale](double db) {
        double proportion = 0.0;
        if (faderScale) {
            // VidDeck: strip meters use the adjacent fader's dB scale (top
            // = +6, 0 dBFS level with the fader's 0 dB), like Live.
            proportion = db <= kMeterFloorDb ? 0.0
                : vtrpon::audioFaderScale::positionForValue(
                      static_cast<int>(std::lround(std::min(db, 6.0) * 10.0)));
        } else {
            const double bounded = std::clamp(db, kMeterFloorDb, 0.0);
            proportion = (bounded - kMeterFloorDb) / -kMeterFloorDb;
        }
        return meterBottom
            - static_cast<int>(std::lround(proportion * meterHeight));
    };

    const vtrpon::LevelDisplaySettings &level =
        vtrpon::LevelDisplayNotifier::instance()->settings();
    const bool loudnessMode = level.unit == vtrpon::LevelUnit::Lufs;
    // Zones follow the alignment: green up to the reference level, yellow up
    // to the permitted maximum, red above. In LUFS/LKFS mode the reference
    // is the loudness target and red starts 6 LU above it.
    const double referenceDb = loudnessMode ? level.loudnessTarget()
                                            : level.alignmentDbfs();
    const double highDb = loudnessMode ? level.loudnessTarget() + 6.0
                                       : level.permittedMaximumDbfs();

    if (!compactStripMode_) {
        const int ticks[] = {0, -6, -12, -18, -24, -30, -40, -50, -60};
        QFont meterFont = painter.font();
        meterFont.setPixelSize(vtrpon::scalePx(10));
        painter.setFont(meterFont);
        const int tickInset = vtrpon::scalePx(3);
        const int tickTextTop = vtrpon::scalePx(8);
        const int tickTextHeight = vtrpon::scalePx(16);
        const int tickTextRightMargin = vtrpon::scalePx(2);
        for (const int db : ticks) {
            const int y = yForDb(db);
            painter.setPen(QColor(QStringLiteral("#454a4d")));
            painter.drawLine(tickInset, y, scaleX - tickInset, y);
            painter.setPen(QColor(QStringLiteral("#b7babc")));
            painter.drawText(QRect(scaleX, y - tickTextTop,
                                   width() - scaleX - tickTextRightMargin,
                                   tickTextHeight),
                             Qt::AlignVCenter | Qt::AlignLeft,
                             QString::number(loudnessMode
                                 ? db : qRound(level.fromDbfs(db))));
        }
    }

    const QColor highColor = compactStripMode_
        ? QColor(0xf0, 0x19, 0x24) : QColor(0xc0, 0x50, 0x50);
    const QColor middleColor = compactStripMode_
        ? QColor(0xf5, 0xe5, 0x00) : QColor(210, 160, 120);
    const QColor lowColor = compactStripMode_
        ? QColor(0x16, 0xc7, 0x33) : QColor(90, 130, 90);

    // VidDeck Flat: continuous bars with colour zones and a peak hold line
    // instead of 60 lit cells.
    const auto drawContinuousBar = [&](int x, double levelDb, double holdDb) {
        const QRect outline(x, meterTop, barWidth, meterHeight);
        painter.fillRect(outline, QColor(QStringLiteral("#0B0D10")));  // visible empty slot
        if (levelDb > kMeterFloorDb) {
            const int top = yForDb(levelDb);
            const int referenceY = yForDb(referenceDb);
            const int highY = yForDb(highDb);
            const auto zone = [&](int from, int to, const QColor &color) {
                const int a = (std::max)(from, top);
                if (to > a) painter.fillRect(QRect(x, a, barWidth, to - a), color);
            };
            zone(referenceY, meterBottom, lowColor);
            zone(highY, referenceY, middleColor);
            zone(meterTop, highY, highColor);
        }
        // Only above the falling bar; at the bar top it would hide the colour.
        if (holdDb > kMeterFloorDb + 0.5 && holdDb > levelDb + 0.5) {
            const int y = yForDb(holdDb);
            painter.fillRect(QRect(x, y, barWidth, (std::max)(1, vtrpon::scalePx(2))),
                             QColor(255, 255, 255, 220));
        }
    };
    const double leftLevel = loudnessMode
        ? (hasLoudness_ ? loudnessLufs_ : kMeterFloorDb) : leftPeakDb_;
    const double rightLevel = loudnessMode
        ? (hasLoudness_ ? loudnessLufs_ : kMeterFloorDb) : rightPeakDb_;
    drawContinuousBar(leftBarX, leftLevel, loudnessMode ? kMeterFloorDb : leftHoldDb_);
    drawContinuousBar(rightBarX, rightLevel, loudnessMode ? kMeterFloorDb : rightHoldDb_);


    // Alignment (or loudness target) reference mark across both bars.
    {
        const int y = yForDb(referenceDb);
        painter.setPen(QPen(QColor(255, 255, 255, 200), vtrpon::scalePx(1)));
        painter.drawLine(leftBarX - vtrpon::scalePx(2), y,
                         rightBarX + barWidth + vtrpon::scalePx(1), y);
    }

    painter.setPen(compactStripMode_
                       ? QColor(QStringLiteral("#7c8387"))
                       : QColor(QStringLiteral("#d7d9da")));
    const int channelLabelTop = meterBottom + readoutRow + vtrpon::scalePx(5);
    const int channelLabelHeight = vtrpon::scalePx(17);
    painter.drawText(QRect(leftBarX, channelLabelTop,
                           barWidth, channelLabelHeight),
                     Qt::AlignHCenter | Qt::AlignTop, QStringLiteral("L"));
    painter.drawText(QRect(rightBarX, channelLabelTop,
                           barWidth, channelLabelHeight),
                     Qt::AlignHCenter | Qt::AlignTop, QStringLiteral("R"));

    // Level readout in the selected unit (held peak, or momentary loudness).
    QString readout;
    if (loudnessMode) {
        readout = hasLoudness_ && loudnessLufs_ > -69.5
            ? QString::number(loudnessLufs_, 'f', 1) : QStringLiteral("--");
    } else {
        if (heldPeakDb_ > kMeterFloorDb + 0.05) {
            // Explicit "+" so dBu / dBV / dB SPL values read unambiguously.
            const double value = level.fromDbfs(heldPeakDb_);
            readout = (value >= 0.05 ? QStringLiteral("+") : QString())
                + QString::number(value, 'f', 1);
        } else {
            readout = QStringLiteral("--");
        }
    }
    QFont readoutFont = painter.font();
    readoutFont.setPixelSize(vtrpon::scalePx(9));
    painter.setFont(readoutFont);
    painter.setPen(QColor(QStringLiteral("#C4C6D0")));
    const QRect readoutRect = compactStripMode_
        ? QRect(0, meterBottom + vtrpon::scalePx(3), width(), readoutRow)
        : QRect(0, channelLabelTop + vtrpon::scalePx(15), width(),
                vtrpon::scalePx(12));
    painter.drawText(readoutRect, Qt::AlignHCenter | Qt::AlignVCenter, readout);
}

