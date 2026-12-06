#include "range_marker_slider.h"

#include "controller_scaling.h"
#include "skins/controller_skin.h"
#include "language_text.h"

#include <QEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QStylePainter>

#include <algorithm>
#include <limits>

RangeMarkerSlider::RangeMarkerSlider(QWidget *parent)
    : QSlider(Qt::Horizontal, parent) {
  setMinimumHeight(vtrpon::scalePx(22));
  setTracking(true);
  setRange(0, 0);
  clearRangeMarkers();
}

void RangeMarkerSlider::setTimelineDuration(qint64 durationMs) {
  timelineDurationMs_ = durationMs;
  if (durationMs < 0) {
    setRange(0, 0);
  } else {
    const qint64 maximum = (std::min)(
        durationMs, static_cast<qint64>((std::numeric_limits<int>::max)()));
    setRange(0, static_cast<int>(maximum));
  }
  update();
}

void RangeMarkerSlider::setTimelinePosition(qint64 positionMs) {
  setValue(sliderValueForTime(positionMs));
}

qint64 RangeMarkerSlider::timelinePosition() const {
  return timeForSliderValue(value());
}

void RangeMarkerSlider::setRangeMarkers(qint64 inPointMs,
                                        std::optional<qint64> outPointMs) {
  inPointMs = (std::max)(inPointMs, qint64{0});
  if (outPointMs) {
    *outPointMs = (std::max)(*outPointMs, qint64{0});
  }
  if (inMarkerMs_ == inPointMs && outMarkerMs_ == outPointMs) {
    return;
  }
  inMarkerMs_ = inPointMs;
  outMarkerMs_ = outPointMs;
  updateAccessibleDescription();
  update();
}

void RangeMarkerSlider::clearRangeMarkers() {
  inMarkerMs_.reset();
  outMarkerMs_.reset();
  showStartMarkerMs_.reset();
  showEndMarkerMs_.reset();
  updateAccessibleDescription();
  update();
}

void RangeMarkerSlider::changeEvent(QEvent *event) {
  QSlider::changeEvent(event);
  if (event->type() == QEvent::LanguageChange) {
    updateAccessibleDescription();
  }
}

void RangeMarkerSlider::updateAccessibleDescription() {
  setAccessibleDescription(
      inMarkerMs_ ? outPointMarkerDescription(*inMarkerMs_, outMarkerMs_)
                  : vtrpon::uiText("range_markers.none"));
}

void RangeMarkerSlider::paintEvent(QPaintEvent *) {
  QStyleOptionSlider option;
  initStyleOption(&option);
  QStylePainter stylePainter(this);
  QStyleOptionSlider grooveOption = option;
  grooveOption.subControls = QStyle::SC_SliderGroove;
  if (tickPosition() != QSlider::NoTicks) {
    grooveOption.subControls |= QStyle::SC_SliderTickmarks;
  }

  if (maximum() > minimum()) {
    const int minimumX = markerCenterX(option, minimum());
    const int maximumX = markerCenterX(option, maximum());
    const int trackLeft = (std::min)(minimumX, maximumX);
    const int trackRight = (std::max)(minimumX, maximumX);
    stylePainter.save();
    stylePainter.setClipRect(
        QRect(trackLeft, 0, trackRight - trackLeft + 1, height()));
    stylePainter.drawComplexControl(QStyle::CC_Slider, grooveOption);
    stylePainter.restore();
  } else {
    stylePainter.drawComplexControl(QStyle::CC_Slider, grooveOption);
  }

  QStyleOptionSlider handleOption = option;
  handleOption.subControls = QStyle::SC_SliderHandle;
  stylePainter.drawComplexControl(QStyle::CC_Slider, handleOption);


  if (maximum() <= minimum() || !inMarkerMs_) {
    return;
  }
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, false);
  drawInactiveRanges(painter, option);
  drawMarker(painter, option, sliderValueForTime(*inMarkerMs_), true);
  if (outMarkerMs_) {
    drawMarker(painter, option, sliderValueForTime(*outMarkerMs_), false);
  }
  const QColor showColor(QStringLiteral("#FFB020"));
  for (const auto &marker : {showStartMarkerMs_, showEndMarkerMs_}) {
    if (!marker) continue;
    const int x = markerCenterX(option, sliderValueForTime(*marker));
    painter.fillRect(QRect(x - vtrpon::scalePx(1), vtrpon::scalePx(2), (std::max)(2, vtrpon::scalePx(2)),
                           height() - vtrpon::scalePx(4)),
                     showColor);
  }
}

void RangeMarkerSlider::setShowMarkers(std::optional<qint64> startMs,
                                       std::optional<qint64> endMs) {
  if (showStartMarkerMs_ == startMs && showEndMarkerMs_ == endMs) return;
  showStartMarkerMs_ = startMs;
  showEndMarkerMs_ = endMs;
  update();
}

QString RangeMarkerSlider::outPointMarkerDescription(
    qint64 inPointMs, const std::optional<qint64> &outPointMs) {
  if (!outPointMs) {
    return vtrpon::uiText("range_markers.in_only")
        .arg(inPointMs);
  }
  return vtrpon::uiText("range_markers.both")
      .arg(inPointMs)
      .arg(*outPointMs);
}

int RangeMarkerSlider::sliderValueForTime(qint64 positionMs) const {
  if (timelineDurationMs_ <= 0 || maximum() <= 0) {
    return 0;
  }
  const qint64 clamped = std::clamp(positionMs, qint64{0}, timelineDurationMs_);
  if (timelineDurationMs_ <= (std::numeric_limits<int>::max)()) {
    return static_cast<int>(clamped);
  }
  const long double ratio = static_cast<long double>(clamped) /
                            static_cast<long double>(timelineDurationMs_);
  return static_cast<int>(ratio * maximum());
}

qint64 RangeMarkerSlider::timeForSliderValue(int sliderValue) const {
  if (timelineDurationMs_ <= 0 || maximum() <= 0) {
    return 0;
  }
  if (timelineDurationMs_ <= (std::numeric_limits<int>::max)()) {
    return std::clamp(sliderValue, minimum(), maximum());
  }
  const long double ratio =
      static_cast<long double>(std::clamp(sliderValue, minimum(), maximum())) /
      static_cast<long double>(maximum());
  return static_cast<qint64>(ratio * timelineDurationMs_);
}

int RangeMarkerSlider::markerCenterX(const QStyleOptionSlider &baseOption,
                                     int value) const {
  QStyleOptionSlider markerOption = baseOption;
  const int markerValue = std::clamp(value, minimum(), maximum());
  markerOption.sliderPosition = markerValue;
  markerOption.sliderValue = markerValue;
  return style()
      ->subControlRect(QStyle::CC_Slider, &markerOption,
                       QStyle::SC_SliderHandle, this)
      .center()
      .x();
}

void RangeMarkerSlider::drawInactiveRanges(QPainter &painter,
                                           const QStyleOptionSlider &option) {
  const QRect groove = style()->subControlRect(QStyle::CC_Slider, &option,
                                               QStyle::SC_SliderGroove, this);
  if (groove.isEmpty()) {
    return;
  }
  const int inactiveTrackHeight = 4;
  const int minimumX = markerCenterX(option, minimum());
  const int maximumX = markerCenterX(option, maximum());
  const int trackLeft = (std::min)(minimumX, maximumX);
  const int trackRight = (std::max)(minimumX, maximumX);
  const QRect track(trackLeft,
                    groove.center().y() - inactiveTrackHeight / 2,
                    trackRight - trackLeft + 1, inactiveTrackHeight);
  const int inX = markerCenterX(option, sliderValueForTime(*inMarkerMs_));
  const QColor inactiveRangeColor(QStringLiteral("#44494b"));
  painter.save();
  painter.setPen(Qt::NoPen);
  painter.setBrush(inactiveRangeColor);
  if (inX > track.left()) {
    painter.drawRect(track.left(), track.top(), inX - track.left(),
                     track.height());
  }
  if (outMarkerMs_) {
    const int outX = markerCenterX(option, sliderValueForTime(*outMarkerMs_));
    if (outX < track.right()) {
      painter.drawRect(outX + 1, track.top(), track.right() - outX,
                       track.height());
    }
  }
  painter.restore();
}

void RangeMarkerSlider::drawMarker(QPainter &painter,
                                   const QStyleOptionSlider &baseOption,
                                   int value, bool inMarker) {
  const QRect groove = style()->subControlRect(QStyle::CC_Slider, &baseOption,
                                               QStyle::SC_SliderGroove, this);
  const int x = markerCenterX(baseOption, value);
  const QColor fill = inMarker ? QColor(QStringLiteral("#66d19e"))
                               : QColor(QStringLiteral("#f2a65a"));
  painter.setPen(QPen(QColor(QStringLiteral("#101112")), vtrpon::uiScale()));
  painter.setBrush(fill);
  const int halfWidth = vtrpon::scalePx(5);
  const int markerHeight = vtrpon::scalePx(7);
  const int gap = vtrpon::scalePx(1);
  if (inMarker) {
    const int top = gap;
    const QPolygon marker(
        {QPoint(x - halfWidth, top), QPoint(x + halfWidth, top),
         QPoint(x, top + markerHeight)});
    painter.drawPolygon(marker);
    painter.setPen(QPen(fill, 2 * vtrpon::uiScale()));
    painter.drawLine(x, top + markerHeight, x, groove.top() - gap);
  } else {
    const int bottom = height() - vtrpon::scalePx(2);
    const QPolygon marker(
        {QPoint(x - halfWidth, bottom), QPoint(x + halfWidth, bottom),
         QPoint(x, bottom - markerHeight)});
    painter.drawPolygon(marker);
    painter.setPen(QPen(fill, 2 * vtrpon::uiScale()));
    painter.drawLine(x, groove.bottom() + gap, x, bottom - markerHeight);
  }
}
