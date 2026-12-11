#include "monitor_neon_outline.h"
#include "program_panel.h"
#include "controller_button_focus.h"
#include "audio_delay_control.h"
#include "time_settings.h"
#include <QDebug>

#include "audio_fader_widget.h"
#include "audio_meter_widget.h"
#include "controller_scaling.h"
#include "hardware_panel_widget.h"
#include "playlist_item_display.h"
#include "range_marker_slider.h"
#include "language_text.h"
#include "skins/controller_skin.h"

#include <QAbstractSpinBox>
#include <QAction>
#include <QColorDialog>
#include <QApplication>
#include <QConicalGradient>
#include <QRadialGradient>
#include <QMenu>
#include <QSignalBlocker>
#include <QDoubleSpinBox>
#include <QDialog>
#include <QDial>
#include <QEasingCurve>
#include <QEvent>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFrame>
#include <QImage>
#include <QPainterPath>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QSizePolicy>
#include <QStackedLayout>
#include <QTimer>
#include <QToolButton>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <functional>
#include <cmath>

namespace {

// VidDeck: section heading like EDIT (accent title on the left + a rule to
// the right edge).
QHBoxLayout *programTitleRow(QLabel *title, QWidget *parent) {
  title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  title->setFixedHeight(vtrpon::scalePx(16));
  auto *row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(vtrpon::scalePx(8));
  row->addWidget(title);
  auto *rule = new QFrame(parent);
  rule->setObjectName(QStringLiteral("programControlModuleRule"));
  rule->setFixedHeight(1);
  rule->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  row->addWidget(rule, 1, Qt::AlignVCenter);
  return row;
}

// VidDeck 1.35.5: the drop-down arrow is drawn here, centred on the swatch
// (the style's menu indicator sat lower than the swatch).
QIcon backgroundSwatch(const QColor &color) {
  const QSize logical = vtrpon::scaleSize(32, 12);
  const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
  QPixmap pixmap(logical * dpr);
  pixmap.setDevicePixelRatio(dpr);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing, true);
  const qreal swatchWidth = vtrpon::scalePx(22);
  const qreal height = logical.height();
  painter.setPen(QColor(QStringLiteral("#92999f")));
  painter.setBrush(color);
  painter.drawRect(QRectF(0.5, 0.5, swatchWidth - 1.0, height - 1.0));
  // Arrow: a small downward triangle, vertically centred.
  const qreal arrowWidth = vtrpon::scalePx(7);
  const qreal arrowHeight = arrowWidth / 2.0 + 0.5;
  const qreal left = swatchWidth + (logical.width() - swatchWidth - arrowWidth) / 2.0;
  const qreal top = (height - arrowHeight) / 2.0;
  const QPointF arrow[] = {{left, top}, {left + arrowWidth, top},
                           {left + arrowWidth / 2.0, top + arrowHeight}};
  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor(QStringLiteral("#c8cdd1")));
  painter.drawPolygon(arrow, 3);
  return QIcon(pixmap);
}

constexpr int kProgramSurfaceWidth = 592;
constexpr int kProgramSurfaceHeight = 333;
constexpr int kAudioStripWidth = 224;
// VidDeck: SIG / LIM under the meters, wider than the 25 px meter.
constexpr int kIndicatorWidth = 36;
constexpr int kFaderBankMinimumHeight = 400;
constexpr int kPanelMargin = 12;
constexpr int kPanelSpacing = 6;
constexpr int kTransportButtonWidth = 100;
constexpr int kTransportButtonHeight = 24;
constexpr int kCompactButtonHeight = 20;
constexpr int kFadeButtonWidth = 34;
constexpr int kFadeControlHeight = 24;
constexpr int kFaderButtonHeight = 20;
constexpr int kPlaybackRateButtonWidth = 38;
constexpr int kPlaybackRateButtonSpacing = 8;
constexpr int kFadeDurationWidth = 41;
constexpr int kFadeDurationStepButtonWidth = 18;
constexpr int kFadeDurationStepButtonHeight = 12;
constexpr double kMinimumManualFadeSeconds = 0.1;
constexpr double kMaximumManualFadeSeconds = 60.0;
constexpr double kDefaultManualFadeSeconds = 3.0;
constexpr int kRemainingAlertThresholdMs = 5000;
constexpr auto kPlaybackRates = std::to_array<double>(
    {0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0});
constexpr auto kPlaybackRateButtonNames = std::to_array<const char *>({
    "programPlaybackRate050Button", "programPlaybackRate075Button",
    "programPlaybackRate100Button", "programPlaybackRate125Button",
    "programPlaybackRate150Button", "programPlaybackRate200Button",
    "programPlaybackRate300Button",
});

QPushButton *addButton(QHBoxLayout *layout, const QString &text) {
  auto *button = new QPushButton(text);
  layout->addWidget(button);
  return button;
}

QString formatRemainingTime(qint64 remainingMs) {
  const qint64 totalCentiseconds = (std::max)(remainingMs, qint64{0}) / 10;
  const qint64 centiseconds = totalCentiseconds % 100;
  const qint64 totalSeconds = totalCentiseconds / 100;
  const qint64 seconds = totalSeconds % 60;
  const qint64 totalMinutes = totalSeconds / 60;
  const qint64 minutes = totalMinutes % 60;
  const qint64 hours = totalMinutes / 60;
  return QStringLiteral("%1:%2:%3.%4")
      .arg(hours, 2, 10, QLatin1Char('0'))
      .arg(minutes, 2, 10, QLatin1Char('0'))
      .arg(seconds, 2, 10, QLatin1Char('0'))
      .arg(centiseconds, 2, 10, QLatin1Char('0'));
}

void repolish(QWidget *widget)
{
  widget->style()->unpolish(widget);
  widget->style()->polish(widget);
  widget->update();
}

void setButtonActive(QPushButton *button, bool active)
{
  if (button->property("active").toBool() == active) {
    return;
  }
  button->setProperty("active", active);
  repolish(button);
}

} // namespace

ProgramPanel::FadeControlWidgets ProgramPanel::createFadeControl(
    const QString &objectNamePrefix, const QString &buttonText,
    QWidget *parent) {
  FadeControlWidgets widgets;
  widgets.control = new QWidget(parent);
  widgets.control->setObjectName(objectNamePrefix + QStringLiteral("Control"));
  widgets.control->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  auto *controlLayout = new QHBoxLayout(widgets.control);
  controlLayout->setContentsMargins(0, 0, 0, 0);
  const int controlSpacing = vtrpon::scalePx(4);
  controlLayout->setSpacing(controlSpacing);

  widgets.button = new QPushButton(buttonText, widgets.control);
  widgets.button->setObjectName(objectNamePrefix + QStringLiteral("Button"));
  widgets.button->setProperty("programFadeButton", true);
  widgets.button->setFixedSize(
      vtrpon::scaleSize(kFadeButtonWidth, kFadeControlHeight));
  controlLayout->addWidget(widgets.button);

  auto *durationControl = new QWidget(widgets.control);
  durationControl->setObjectName(objectNamePrefix
                                 + QStringLiteral("DurationControl"));
  durationControl->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  auto *durationLayout = new QHBoxLayout(durationControl);
  durationLayout->setContentsMargins(0, 0, 0, 0);
  const int durationSpacing = vtrpon::scalePx(1);
  durationLayout->setSpacing(durationSpacing);

  widgets.durationSpinBox = new QDoubleSpinBox(durationControl);
  widgets.durationSpinBox->setObjectName(
      objectNamePrefix + QStringLiteral("DurationSpinBox"));
  widgets.durationSpinBox->setProperty("fadeDurationSpinBox", true);
  widgets.durationSpinBox->setButtonSymbols(QAbstractSpinBox::NoButtons);
  widgets.durationSpinBox->setDecimals(1);
  widgets.durationSpinBox->setRange(kMinimumManualFadeSeconds,
                                    kMaximumManualFadeSeconds);
  widgets.durationSpinBox->setSingleStep(0.1);
  widgets.durationSpinBox->setValue(kDefaultManualFadeSeconds);
  widgets.durationSeconds = kDefaultManualFadeSeconds;
  widgets.durationSpinBox->setSuffix(QStringLiteral(" s"));
  widgets.durationSpinBox->setFixedSize(
      vtrpon::scaleSize(kFadeDurationWidth, kFadeControlHeight));
  widgets.durationSpinBox->setKeyboardTracking(false);
  durationLayout->addWidget(widgets.durationSpinBox);

  auto *buttonColumn = new QWidget(durationControl);
  buttonColumn->setFixedSize(
      vtrpon::scaleSize(kFadeDurationStepButtonWidth, kFadeControlHeight));
  auto *buttonColumnLayout = new QVBoxLayout(buttonColumn);
  buttonColumnLayout->setContentsMargins(0, 0, 0, 0);
  buttonColumnLayout->setSpacing(0);
  const auto createStepButton = [buttonColumn](Qt::ArrowType arrowType,
                                                const QString &objectName) {
    auto *button = new QToolButton(buttonColumn);
    button->setObjectName(objectName);
    button->setProperty("fadeDurationStepButton", true);
    button->setArrowType(arrowType);
    button->setAutoRepeat(true);
    button->setAutoRepeatDelay(400);
    button->setAutoRepeatInterval(80);
    button->setFixedSize(
        vtrpon::scaleSize(kFadeDurationStepButtonWidth,
                          kFadeDurationStepButtonHeight));
    button->setFocusPolicy(Qt::StrongFocus);
    return button;
  };
  widgets.increaseButton = createStepButton(
      Qt::UpArrow,
      objectNamePrefix + QStringLiteral("DurationIncreaseButton"));
  widgets.decreaseButton = createStepButton(
      Qt::DownArrow,
      objectNamePrefix + QStringLiteral("DurationDecreaseButton"));
  buttonColumnLayout->addWidget(widgets.increaseButton);
  buttonColumnLayout->addWidget(widgets.decreaseButton);
  durationLayout->addWidget(buttonColumn);
  durationControl->setFixedSize(
      widgets.durationSpinBox->width() + durationSpacing
          + buttonColumn->width(),
      vtrpon::scalePx(kFadeControlHeight));
  controlLayout->addWidget(durationControl);
  widgets.control->setFixedSize(
      widgets.button->width() + controlSpacing + durationControl->width(),
      vtrpon::scalePx(kFadeControlHeight));

  connect(widgets.increaseButton, &QToolButton::clicked,
          widgets.durationSpinBox, &QAbstractSpinBox::stepUp);
  connect(widgets.decreaseButton, &QToolButton::clicked,
          widgets.durationSpinBox, &QAbstractSpinBox::stepDown);
  return widgets;
}

void ProgramPanel::retranslateFadeControl(FadeControlWidgets &control,
                                          const QString &channelName,
                                          const QString &fadeName) {
  const QString actionName = QStringLiteral("%1 %2")
                                 .arg(channelName, fadeName);
  control.button->setAccessibleName(actionName);
  control.button->setToolTip(actionName);
  const QString durationName =
      vtrpon::uiText("program.manual_fade_duration.accessible")
          .arg(channelName, fadeName);
  control.durationSpinBox->setAccessibleName(durationName);
  const QString increaseText =
      vtrpon::uiText("edit.duration.increase.accessible")
          .arg(durationName);
  const QString decreaseText =
      vtrpon::uiText("edit.duration.decrease.accessible")
          .arg(durationName);
  control.increaseButton->setAccessibleName(increaseText);
  control.increaseButton->setToolTip(increaseText);
  control.decreaseButton->setAccessibleName(decreaseText);
  control.decreaseButton->setToolTip(decreaseText);
}

void ProgramPanel::startManualFade(AudioFaderWidget *fader,
                                   QPushButton *button,
                                   double durationSeconds,
                                   double targetGain,
                                   ManualFadeTarget target) {
  cancelManualFade();
  manualFadeTarget_ = target;
  activeFadeButton_ = button;
  setButtonActive(activeFadeButton_, true);
  if (target == ManualFadeTarget::Item) {
    itemAudioAutomationOverridden_ = true;
  }
  manualFadeAnimation_->setDuration(qRound(
      std::clamp(durationSeconds, kMinimumManualFadeSeconds,
                 kMaximumManualFadeSeconds)
      * 1000.0));
  manualFadeAnimation_->setStartValue(fader->linearGain());
  manualFadeAnimation_->setEndValue(targetGain);
  manualFadeAnimation_->start();
}

void ProgramPanel::cancelManualFade() {
  if (manualFadeAnimation_) {
    manualFadeAnimation_->stop();
  }
  if (activeFadeButton_) {
    setButtonActive(activeFadeButton_, false);
  }
  activeFadeButton_ = nullptr;
  manualFadeTarget_ = ManualFadeTarget::None;
}

void ProgramPanel::handleUserFaderOperation(AudioFaderWidget *fader) {
  cancelManualFade();
  if (fader == itemFader_) {
    itemAudioAutomationOverridden_ = true;
  }
}

namespace {
// VidDeck 1.24: OUT2 / OUT3 quadrant of the ON AIR monitor.
class AuxMonitorView final : public QWidget {
public:
  AuxMonitorView(int column, QWidget *parent) : QWidget(parent), column_(column) {
    setAttribute(Qt::WA_OpaquePaintEvent, true);
  }
  void setFrame(const QImage &frame, bool onAir) {
    // VidDeck 1.31.0: polled every 20 ms; repaint only for a new frame.
    if (onAir_ == onAir && frame_.cacheKey() == frame.cacheKey()) return;
    frame_ = frame;
    onAir_ = onAir;
    update();
  }
  void setCoverage(double coverage) {
    if (std::abs(coverage_ - coverage) < 0.001) return;
    coverage_ = coverage;
    update();
  }

protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.fillRect(rect(), Qt::black);
    if (!frame_.isNull()) {
      const QSize fitted = frame_.size().scaled(size(), Qt::KeepAspectRatio);
      const QRect picture((width() - fitted.width()) / 2, (height() - fitted.height()) / 2,
                          fitted.width(), fitted.height());
      painter.drawImage(picture, frame_);
      if (coverage_ > 0.0) painter.fillRect(picture, QColor(0, 0, 0, int(std::lround(255.0 * coverage_))));
    } else {
      QFont font = this->font();
      font.setPixelSize(vtrpon::scaleTextPx(11));
      painter.setFont(font);
      painter.setPen(QColor(QStringLiteral("#3D4955")));
      painter.drawText(rect(), Qt::AlignCenter, vtrpon::uiText("multi_output.monitor.no_clip"));
    }
  }

private:
  int column_ = 1;
  QImage frame_;
  bool onAir_ = false;
  double coverage_ = 0.0;
};
// VidDeck 1.34.0: the fourth quadrant of the 4-split view: a small 2x2
// map telling where OUT 1 / OUT 2 / OUT 3 are (nothing is drawn over the
// pictures themselves).
class QuadLegend final : public QWidget {
public:
  explicit QuadLegend(QWidget *parent) : QWidget(parent) {
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
  }

protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    painter.setRenderHint(QPainter::Antialiasing, true);
    // A 16:9 map, about 60 % of the quadrant, centred.
    const int mapHeight = height() * 6 / 10;
    const int mapWidth = std::min(width() * 8 / 10, mapHeight * 16 / 9);
    const QRect map((width() - mapWidth) / 2, (height() - mapHeight) / 2, mapWidth, mapHeight);
    const int gap = std::max(2, vtrpon::scalePx(3));
    const int cellWidth = (map.width() - gap) / 2;
    const int cellHeight = (map.height() - gap) / 2;
    const auto cell = [&](int column, int row) {
      return QRect(map.left() + column * (cellWidth + gap), map.top() + row * (cellHeight + gap), cellWidth, cellHeight);
    };
    QFont font = this->font();
    font.setBold(true);
    font.setPixelSize(std::max(8, std::min(vtrpon::scaleTextPx(11), cellHeight / 2)));
    painter.setFont(font);
    const struct { int column, row; const char *colour; int output; } cells[] = {
        {0, 0, "#2BD1BE", 1}, {1, 0, "#E8A93A", 2}, {0, 1, "#9B7BFF", 3}};
    for (const auto &entry : cells) {
      const QRect r = cell(entry.column, entry.row);
      const QColor colour(QString::fromLatin1(entry.colour));
      QColor fill = colour;
      fill.setAlpha(55);
      painter.setPen(QPen(colour, 1.5));
      painter.setBrush(fill);
      painter.drawRoundedRect(QRectF(r).adjusted(0.75, 0.75, -0.75, -0.75), 2, 2);
      painter.setPen(colour.lighter(115));
      painter.drawText(r, Qt::AlignCenter, QStringLiteral("OUT %1").arg(entry.output));
    }
    // This quadrant: an outline only.
    painter.setPen(QPen(QColor(QStringLiteral("#3D4955")), 1, Qt::DotLine));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(cell(1, 1)).adjusted(0.5, 0.5, -0.5, -0.5), 2, 2);
  }
};
} // namespace

ProgramPanel::ProgramPanel(QWidget *parent, ControllerOperations *operations)
    : QWidget(parent), monitorWindow_(new QWidget(this)) {
  setObjectName(QStringLiteral("programControlPanel"));
  setAttribute(Qt::WA_StyledBackground, true);
  setFixedWidth(vtrpon::scalePx(kProgramSurfaceWidth + 2 * kPanelMargin));
  setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);

  // VidDeck 1.24: the ON AIR monitor sits in a host of the same size; in
  // the multi-output view it shrinks to the top-left quadrant and OUT2 /
  // OUT3 previews fill two more.
  quadHost_ = new QWidget(this);
  quadHost_->setObjectName(QStringLiteral("onAirQuadMonitor"));
  quadHost_->setAttribute(Qt::WA_NativeWindow, true);
  quadHost_->setAutoFillBackground(true);
  {
    QPalette black = quadHost_->palette();
    black.setColor(QPalette::Window, Qt::black);
    quadHost_->setPalette(black);
  }
  quadHost_->setFixedSize(vtrpon::scaleSize(kProgramSurfaceWidth, kProgramSurfaceHeight));
  quadHost_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  monitorWindow_->setParent(quadHost_);
  monitorWindow_->setObjectName(QStringLiteral("onAirMonitor"));
  monitorWindow_->setAttribute(Qt::WA_NativeWindow, true);
  monitorWindow_->setFixedSize(vtrpon::scaleSize(kProgramSurfaceWidth,
                                                 kProgramSurfaceHeight));
  monitorWindow_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  monitorWindow_->move(0, 0);
  monitorWindow_->winId();
  for (int deck = 0; deck < 2; ++deck) {
    auto *view = new AuxMonitorView(deck + 1, quadHost_);
    view->setObjectName(QStringLiteral("onAirAuxMonitor%1").arg(deck + 2));
    view->hide();
    auxMonitors_[size_t(deck)] = view;
  }
  quadLegend_ = new QuadLegend(quadHost_);
  quadLegend_->setObjectName(QStringLiteral("onAirQuadLegend"));
  quadLegend_->setAttribute(Qt::WA_NativeWindow, true);
  quadLegend_->hide();

  auto *sectionHeader = new QHBoxLayout;
  sectionHeader->setContentsMargins(2, 0, 2, 0);
  sectionHeader->setSpacing(vtrpon::scalePx(kPanelSpacing));
  auto *sectionTitle = new QLabel(vtrpon::uiText("program.section"), this);
  sectionTitle->setObjectName(QStringLiteral("programSectionTitle"));
  sectionHeader->addWidget(sectionTitle);
  sectionHeader->addStretch(1);
  // VidDeck: ON AIR master 16 ch channel volume (Audio Channels window).
  auto *channelMixerButton = new QPushButton(QStringLiteral("2CH"), this);
  channelMixerButton_ = channelMixerButton;
  channelMixerButton->setObjectName(QStringLiteral("programChannelMixerButton"));
  channelMixerButton->setProperty("remainingModeButton", true);
  channelMixerButton->setFixedSize(vtrpon::scaleSize(44, 22));
  channelMixerButton->setToolTip(vtrpon::uiText("audio_channels.button_tooltip"));
  connect(channelMixerButton, &QPushButton::clicked, this, &ProgramPanel::channelMixerRequested);
  sectionHeader->addWidget(channelMixerButton);
  // VidDeck 1.24: MULTI | SINGLE (two buttons, the active one filled).
  // Right-click opens the Multi-Output settings.
  multiOutputButton_ = new QPushButton(QStringLiteral("MULTI"), this);
  multiOutputButton_->setObjectName(QStringLiteral("programMultiOutputButton"));
  videoOutputButton_ = new QPushButton(QStringLiteral("SINGLE"), this);
  videoOutputButton_->setObjectName(QStringLiteral("programVideoOutputButton"));
  auto *modeGroup = new QWidget(this);
  modeGroup->setObjectName(QStringLiteral("programVideoModeGroup"));
  auto *modeLayout = new QHBoxLayout(modeGroup);
  modeLayout->setContentsMargins(0, 0, 0, 0);
  modeLayout->setSpacing(0);
  for (QPushButton *button : {multiOutputButton_, videoOutputButton_}) {
    button->setCheckable(true);
    button->setFocusPolicy(Qt::NoFocus);
    button->setFixedSize(vtrpon::scaleSize(60, 22));
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(button, &QWidget::customContextMenuRequested, this, &ProgramPanel::videoOutputRequested);
    modeLayout->addWidget(button);
  }
  // Hidden until multi output is configured (setVideoOutputModeSwitchVisible).
  multiOutputButton_->hide();
  videoOutputButton_->hide();
  multiOutputButton_->setToolTip(vtrpon::uiText("video_output.multi_tooltip"));
  videoOutputButton_->setToolTip(vtrpon::uiText("video_output.single_tooltip"));
  connect(multiOutputButton_, &QPushButton::clicked, this, [this] {
    multiOutputButton_->setChecked(multiView_);
    emit videoOutputModeRequested(true);
  });
  connect(videoOutputButton_, &QPushButton::clicked, this, [this] {
    videoOutputButton_->setChecked(!multiView_);
    emit videoOutputModeRequested(false);
  });
  sectionHeader->addWidget(modeGroup);
  backgroundColorButton_ = new QToolButton(this);
  backgroundColorButton_->setObjectName(QStringLiteral("programBackgroundColorButton"));
  backgroundColorButton_->setFixedSize(vtrpon::scaleSize(42, 22));
  backgroundColorButton_->setIconSize(vtrpon::scaleSize(32, 12));  // swatch + arrow
  backgroundColorButton_->setFocusPolicy(Qt::StrongFocus);
  backgroundColorButton_->setPopupMode(QToolButton::InstantPopup);
  backgroundColorMenu_ = new QMenu(backgroundColorButton_);
  backgroundColorMenu_->setObjectName(QStringLiteral("programBackgroundColorMenu"));
  backgroundColorButton_->setMenu(backgroundColorMenu_);
  backgroundColorTitleAction_ = backgroundColorMenu_->addAction(QString());
  backgroundColorTitleAction_->setObjectName(QStringLiteral("programBackgroundColorTitle"));
  backgroundColorTitleAction_->setEnabled(false);
  QFont backgroundTitleFont = backgroundColorTitleAction_->font();
  backgroundTitleFont.setBold(true);
  backgroundColorTitleAction_->setFont(backgroundTitleFont);
  const QColor colors[] = {QColor(Qt::black), QColor("#00ff00"),
                           QColor("#0000ff"), QColor(Qt::white)};
  for (int i = 0; i < 4; ++i) {
    auto *action = backgroundColorMenu_->addAction(backgroundSwatch(colors[i]), QString());
    backgroundColorActions_[i] = action;
    action->setData(colors[i]);
    action->setCheckable(true);
    connect(action, &QAction::triggered, this, [this, color = colors[i]] {
      // Selection reflects applied settings, including when saving is rejected.
      updateBackgroundPresentation();
      emit playerBackgroundRequested(color);
    });
  }
  otherBackgroundColorAction_ = backgroundColorMenu_->addAction(QString());
  connect(otherBackgroundColorAction_, &QAction::triggered, this, [this] {
    const QColor color = QColorDialog::getColor(playerBackgroundColor_, this,
        vtrpon::uiText("settings.background.picker"));
    if (color.isValid()) emit playerBackgroundRequested(color);
  });
  sectionHeader->addWidget(backgroundColorButton_);

  fileLabel_ = new QLabel(vtrpon::uiText("program.file.none"), this);
  fileLabel_->setObjectName(QStringLiteral("onAirFileLabel"));
  fileLabel_->setAccessibleName(vtrpon::uiText("program.file.none_accessible"));
  fileLabel_->setAlignment(Qt::AlignCenter);
  fileLabel_->setMinimumHeight(vtrpon::scalePx(22));
  fileLabel_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

  auto *actionPanel = new QWidget(this);
  actionPanel->setObjectName(QStringLiteral("programActionPanel"));
  actionPanel->setAccessibleName(vtrpon::uiText("program.actions.accessible"));
  actionPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  auto *actionLayout = new QHBoxLayout(actionPanel);
  actionLayout->setContentsMargins(0, 0, 0, 0);
  actionLayout->setSpacing(vtrpon::scalePx(kPanelSpacing));

  auto *effectsPanel = new QWidget(this);
  effectsPanel->setObjectName(QStringLiteral("programEffectsActionPanel"));
  effectsPanel->setAccessibleName(
      vtrpon::uiText("program.effects.accessible"));
  effectsPanel->setAttribute(Qt::WA_StyledBackground, true);
  effectsPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  auto *effectsButtons = new QHBoxLayout(effectsPanel);
  effectsButtons->setContentsMargins(vtrpon::scalePx(10),
                                     vtrpon::scalePx(6),
                                     vtrpon::scalePx(10),
                                     vtrpon::scalePx(6));
  effectsButtons->setSpacing(vtrpon::scalePx(kPanelSpacing));
  effectsButtons->setAlignment(Qt::AlignHCenter);
  dskOnButton_ = addButton(effectsButtons, QStringLiteral("DSK"));
  dskPlayButton_ = addButton(effectsButtons,
                             vtrpon::uiText("common.play").toUpper());
  dskPauseButton_ = addButton(effectsButtons,
                              vtrpon::uiText("common.pause").toUpper());

  auto *transportPanel = new QWidget(actionPanel);
  transportPanel->setObjectName(
      QStringLiteral("programTransportActionPanel"));
  transportPanel->setAccessibleName(
      vtrpon::uiText("program.transport.accessible"));
  transportPanel->setAttribute(Qt::WA_StyledBackground, true);
  transportPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  auto *transportButtons = new QHBoxLayout(transportPanel);
  transportButtons->setContentsMargins(vtrpon::scalePx(10),
                                       vtrpon::scalePx(12),
                                       vtrpon::scalePx(10),
                                       vtrpon::scalePx(12));
  transportButtons->setSpacing(vtrpon::scalePx(kPanelSpacing));
  offAirButton_ = addButton(transportButtons,
                            vtrpon::uiText("program.off_air"));
  playButton_ = addButton(transportButtons,
                          vtrpon::uiText("common.play").toUpper());
  pauseButton_ = addButton(transportButtons,
                           vtrpon::uiText("common.pause").toUpper());

  ftbPanel_ = new QWidget(actionPanel);
  ftbPanel_->setObjectName(QStringLiteral("programFtbActionPanel"));
  ftbPanel_->setAccessibleName(vtrpon::uiText("program.ftb.accessible"));
  ftbPanel_->setAttribute(Qt::WA_StyledBackground, true);
  ftbPanel_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  auto *ftbLayout = new QHBoxLayout(ftbPanel_);
  ftbLayout->setContentsMargins(vtrpon::scalePx(10),
                                vtrpon::scalePx(12),
                                vtrpon::scalePx(10),
                                vtrpon::scalePx(12));
  ftbButton_ = addButton(ftbLayout, QStringLiteral("FTB"));
  // VidDeck: FTB as wide as the fader strip above it.
  ftbPanel_->setFixedWidth(vtrpon::scalePx(kAudioStripWidth));

  actionLayout->addWidget(transportPanel, 1);
  actionLayout->addWidget(ftbPanel_);

  offAirButton_->setObjectName(QStringLiteral("offAirButton"));
  ftbButton_->setObjectName(QStringLiteral("ftbButton"));
  dskOnButton_->setObjectName(QStringLiteral("dskOnButton"));
  dskPlayButton_->setObjectName(QStringLiteral("dskPlayButton"));
  dskPauseButton_->setObjectName(QStringLiteral("dskPauseButton"));
  pauseButton_->setObjectName(QStringLiteral("programPauseButton"));
  playButton_->setObjectName(QStringLiteral("programPlayButton"));
  offAirButton_->setAccessibleName(vtrpon::uiText("program.off_air.accessible"));
  ftbButton_->setAccessibleName(vtrpon::uiText("program.ftb.accessible"));
  pauseButton_->setAccessibleName(vtrpon::uiText("program.pause.accessible"));
  playButton_->setAccessibleName(vtrpon::uiText("program.play.accessible"));
  playButton_->setToolTip(vtrpon::uiText("program.play.tooltip"));
  dskOnButton_->setAccessibleName(vtrpon::uiText("program.dsk.inactive_accessible"));
  dskPlayButton_->setAccessibleName(
      vtrpon::uiText("program.dsk.play.tooltip"));
  dskPauseButton_->setAccessibleName(
      vtrpon::uiText("program.dsk.pause.tooltip"));
  dskPlayButton_->setToolTip(vtrpon::uiText("program.dsk.play.tooltip"));
  dskPauseButton_->setToolTip(vtrpon::uiText("program.dsk.pause.tooltip"));
  dskOnButton_->setCheckable(true);
  dskOnButton_->setProperty("modeButton", true);
  for (QPushButton *button : {dskOnButton_, dskPlayButton_, dskPauseButton_}) {
    button->setFixedSize(vtrpon::scaleSize(kTransportButtonWidth,
                                           kTransportButtonHeight));
  }
  // VidDeck: OFF AIR / PLAY / PAUSE share the width left of the faders
  // (small gaps); FTB fills the strip under the faders.
  for (QPushButton *button : {offAirButton_, playButton_, pauseButton_, ftbButton_}) {
    button->setMinimumWidth(vtrpon::scalePx(60));
    button->setFixedHeight(vtrpon::scalePx(kTransportButtonHeight));
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }
  setTabOrder(dskOnButton_, dskPlayButton_);
  setTabOrder(dskPlayButton_, dskPauseButton_);
  setTabOrder(dskPauseButton_, offAirButton_);
  setTabOrder(offAirButton_, playButton_);
  setTabOrder(playButton_, pauseButton_);
  setTabOrder(pauseButton_, ftbButton_);

  seekBar_ = new RangeMarkerSlider(this);
  seekBar_->setObjectName(QStringLiteral("programSeekBar"));
  seekBar_->setAccessibleName(vtrpon::uiText("program.seek.accessible"));
  seekBar_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

  auto *remainingTimePanel = new HardwarePanelWidget(
      HardwarePanelWidget::Layout::SinglePlate, this);
  remainingTimePanel->setObjectName(
      QStringLiteral("programRemainingModule"));
  remainingTimePanel->setAccessibleName(
      vtrpon::uiText("program.remaining.panel_accessible"));
  remainingTimePanel->setSizePolicy(QSizePolicy::Expanding,
                                    QSizePolicy::Fixed);
  auto *remainingTimeLayout = new QVBoxLayout(remainingTimePanel);
  remainingTimeLayout->setContentsMargins(vtrpon::scalePx(10),
                                           vtrpon::scalePx(2),
                                           vtrpon::scalePx(10),
                                           vtrpon::scalePx(8));
  remainingTimeLayout->setSpacing(vtrpon::scalePx(2));
  auto *remainingTimeHeader = new QWidget(remainingTimePanel);
  remainingTimeHeader->setObjectName(
      QStringLiteral("programRemainingHeader"));
  remainingTimeHeader->setFixedHeight(vtrpon::scalePx(22));
  auto *remainingTimeHeaderLayout = new QHBoxLayout(remainingTimeHeader);
  remainingTimeHeaderLayout->setContentsMargins(0, 0, 0, 0);
  remainingTimeHeaderLayout->setSpacing(0);
  // VidDeck: switches between remaining time, elapsed time and the source
  // timecode (the left slot used to be an empty balance widget).
  timeModeButton_ = new QPushButton(remainingTimeHeader);
  timeModeButton_->setObjectName(QStringLiteral("programTimeModeButton"));
  timeModeButton_->setProperty("remainingModeButton", true);
  // Same size and look as the EDIT time mode button.
  timeModeButton_->setFixedSize(vtrpon::scaleSize(64, 22));
  timeModeButton_->setFocusPolicy(Qt::NoFocus);
  out1TimerTag_ = new QLabel(QStringLiteral("OUT 1"), remainingTimeHeader);
  out1TimerTag_->setObjectName(QStringLiteral("programOut1TimerTag"));
  out1TimerTag_->setStyleSheet(QStringLiteral("color:#2BD1BE;font-weight:bold;"));
  out1TimerTag_->hide();
  // VidDeck 1.28: heading on the left like the other sections (accent bar
  // + title), then OUT 1 in MULTI; the mode buttons on the right.
  auto *remainingTimeTitle = new QLabel(
      vtrpon::uiText("program.remaining.title"), remainingTimeHeader);
  remainingTimeTitle->setObjectName(
      QStringLiteral("programControlModuleTitle"));
  remainingTimeTitle->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  remainingTimeTitle->setFixedHeight(vtrpon::scalePx(16));
  remainingTimeHeaderLayout->addWidget(remainingTimeTitle, 0, Qt::AlignVCenter);
  remainingTimeHeaderLayout->addSpacing(vtrpon::scalePx(10));
  remainingTimeHeaderLayout->addWidget(out1TimerTag_, 0, Qt::AlignVCenter);
  remainingTimeHeaderLayout->addStretch(1);
  remainingTimeHeaderLayout->addWidget(timeModeButton_, 0, Qt::AlignVCenter);
  remainingTimeHeaderLayout->addSpacing(vtrpon::scalePx(6));
  remainingTimeTitle_ = remainingTimeTitle;
  totalModeButton_ = new QPushButton(
      vtrpon::uiText("program.remaining.total_mode"),
      remainingTimeHeader);
  totalModeButton_->setObjectName(
      QStringLiteral("programRemainingTotalModeButton"));
  totalModeButton_->setProperty("remainingModeButton", true);
  totalModeButton_->setCheckable(true);
  totalModeButton_->setFixedSize(vtrpon::scaleSize(48, 19));
  remainingTimeHeaderLayout->addWidget(totalModeButton_);
  remainingTimeLayout->addWidget(remainingTimeHeader);

  remainingTimeLabel_ = new QLabel(remainingTimePanel);
  remainingTimeLabel_->setObjectName(QStringLiteral("programRemainingTime"));
  remainingTimeLabel_->setAlignment(Qt::AlignCenter);
  remainingTimeLabel_->setFixedHeight(vtrpon::scalePx(44));
  remainingTimeLabel_->setSizePolicy(QSizePolicy::Expanding,
                                     QSizePolicy::Fixed);
  QFont remainingTimeFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
  remainingTimeFont.setPointSizeF(22.0 * vtrpon::uiScale());
  remainingTimeFont.setWeight(QFont::DemiBold);
  remainingTimeLabel_->setFont(remainingTimeFont);
  // VidDeck: single-frame steps on both sides of the time (pause first, like EDIT).
  auto *remainingTimeRow = new QHBoxLayout;
  remainingTimeRow->setContentsMargins(0, 0, 0, 0);
  remainingTimeRow->setSpacing(vtrpon::scalePx(4));
  frameBackButton_ = new QPushButton(QStringLiteral("-1F"), remainingTimePanel);
  frameForwardButton_ = new QPushButton(QStringLiteral("+1F"), remainingTimePanel);
  frameBackButton_->setObjectName(QStringLiteral("programFrameBackButton"));
  frameForwardButton_->setObjectName(QStringLiteral("programFrameForwardButton"));
  for (QPushButton *button : {frameBackButton_, frameForwardButton_}) {
    button->setFixedSize(vtrpon::scaleSize(40, 26));
    button->setEnabled(false);
    button->setAutoRepeat(true);
    button->setAutoRepeatDelay(400);
    button->setAutoRepeatInterval(80);
  }
  remainingTimeRow->addWidget(frameBackButton_, 0, Qt::AlignVCenter);
  remainingTimeRow->addWidget(remainingTimeLabel_, 1);
  remainingTimeRow->addWidget(frameForwardButton_, 0, Qt::AlignVCenter);
  remainingTimeLayout->addLayout(remainingTimeRow);
  connect(totalModeButton_, &QPushButton::toggled, this,
          [this] { updateRemainingPresentation(); });
  timeMode_ = static_cast<vtrpon::DeckTimeMode>(vtrpon::savedDeckTimeMode(
      "onAir", int(vtrpon::DeckTimeMode::Remaining)));
  connect(timeModeButton_, &QPushButton::clicked, this, [this] {
    timeMode_ = vtrpon::nextDeckTimeMode(timeMode_);
    vtrpon::saveDeckTimeMode("onAir", int(timeMode_));
    applyTimeModeTexts();
    updateRemainingPresentation();
    for (int deck = 0; deck < 2; ++deck) updateAuxTimer(deck);
  });
  applyTimeSettings();
  setRemainingTime(0);

  auto *endModePanel = new HardwarePanelWidget(
      HardwarePanelWidget::Layout::SinglePlate, this);
  endModePanel->setObjectName(QStringLiteral("programEndModeModule"));
  endModePanel->setAccessibleName(
      vtrpon::uiText("program.end_mode.panel_accessible"));
  endModePanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  auto *endModeLayout = new QVBoxLayout(endModePanel);
  endModeLayout->setContentsMargins(vtrpon::scalePx(10),
                                    vtrpon::scalePx(6),
                                    vtrpon::scalePx(10),
                                    vtrpon::scalePx(8));
  endModeLayout->setSpacing(vtrpon::scalePx(5));
  auto *endModeTitle = new QLabel(vtrpon::uiText("edit.end_mode.title"),
                                  endModePanel);
  endModeTitle->setObjectName(QStringLiteral("programControlModuleTitle"));
  endModeLayout->addLayout(programTitleRow(endModeTitle, endModePanel));

  endModeLabel_ = new QLabel(endModePanel);
  endModeLabel_->setObjectName(QStringLiteral("programEndModeValue"));
  endModeLabel_->setAlignment(Qt::AlignCenter);
  endModeLabel_->setMinimumHeight(vtrpon::scalePx(30));
  endModeLabel_->setWordWrap(true);
  endModeLabel_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  endModeLayout->addWidget(endModeLabel_);
  clearEndMode();

  playbackRatePanel_ = new HardwarePanelWidget(
      HardwarePanelWidget::Layout::SinglePlate, this);
  playbackRatePanel_->setObjectName(
      QStringLiteral("programPlaybackRateModule"));
  playbackRatePanel_->setSizePolicy(QSizePolicy::Expanding,
                                    QSizePolicy::Fixed);
  auto *playbackRateLayout = new QVBoxLayout(playbackRatePanel_);
  playbackRateLayout->setContentsMargins(vtrpon::scalePx(10),
                                         vtrpon::scalePx(6),
                                         vtrpon::scalePx(10),
                                         vtrpon::scalePx(8));
  playbackRateLayout->setSpacing(vtrpon::scalePx(5));
  playbackRateTitle_ = new QLabel(playbackRatePanel_);
  playbackRateTitle_->setObjectName(
      QStringLiteral("programControlModuleTitle"));
  playbackRateLayout->addLayout(programTitleRow(playbackRateTitle_, playbackRatePanel_));

  auto *playbackRateButtonsLayout = new QHBoxLayout;
  playbackRateButtonsLayout->setContentsMargins(0, 0, 0, 0);
  playbackRateButtonsLayout->setSpacing(
      vtrpon::scalePx(kPlaybackRateButtonSpacing));
  playbackRateButtonsLayout->setAlignment(Qt::AlignHCenter);
  for (std::size_t index = 0; index < kPlaybackRates.size(); ++index) {
    const double rate = kPlaybackRates[index];
    auto *button = new QPushButton(QString::number(rate), playbackRatePanel_);
    button->setObjectName(
        QString::fromLatin1(kPlaybackRateButtonNames[index]));
    button->setProperty("playbackRateButton", true);
    button->setProperty("modeButton", true);
    button->setProperty("playbackRate", rate);
    button->setCheckable(true);
    button->setAutoExclusive(true);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setFixedSize(vtrpon::scaleSize(kPlaybackRateButtonWidth,
                                           kCompactButtonHeight));
    playbackRateButtons_[index] = button;
    playbackRateButtonsLayout->addWidget(button, 1);
    connect(button, &QPushButton::clicked, this, [this, rate] {
      if (std::abs(playbackRate_ - rate) < 0.0001) {
        return;
      }
      emit playbackRateRequested(rate);
    });
  }
  playbackRateLayout->addLayout(playbackRateButtonsLayout);
  setPlaybackRate(1.0);
  setPlaybackRateControlsEnabled(false);

  auto *audioStrip = new HardwarePanelWidget(
      HardwarePanelWidget::Layout::DualPlate, this);
  audioStrip->setObjectName(QStringLiteral("programMasterAudioStrip"));
  audioStrip->setAccessibleName(vtrpon::uiText("program.audio.accessible"));
  audioStrip->setAttribute(Qt::WA_StyledBackground, true);
  audioStrip_ = audioStrip;
  audioStrip->setFixedWidth(vtrpon::scalePx(kAudioStripWidth));
  audioStrip->setMinimumHeight(vtrpon::scalePx(kFaderBankMinimumHeight));
  audioStrip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
  auto *audioStripLayout = new QGridLayout(audioStrip);
  audioStripLayout->setContentsMargins(vtrpon::scalePx(5),
                                       vtrpon::scalePx(3),
                                       vtrpon::scalePx(5),
                                       vtrpon::scalePx(4));
  audioStripLayout->setHorizontalSpacing(vtrpon::scalePx(4));
  audioStripLayout->setVerticalSpacing(vtrpon::scalePx(4));

  auto *itemLabel = new QLabel(vtrpon::uiText("program.item"), audioStrip);
  itemLabel->setObjectName(QStringLiteral("itemFaderLabel"));
  // VidDeck: same heading design as the other sections.
  audioStripLayout->addLayout(programTitleRow(itemLabel, audioStrip), 0, 0);

  auto *itemFaderMeterGroup = new QWidget(audioStrip);
  itemFaderMeterGroup->setObjectName(
      QStringLiteral("programItemFaderMeterGroup"));
  itemFaderMeterGroup->setSizePolicy(QSizePolicy::Expanding,
                                     QSizePolicy::Expanding);
  auto *itemFaderMeterLayout = new QHBoxLayout(itemFaderMeterGroup);
  itemFaderMeterLayout->setContentsMargins(0, 0, 0, 0);
  itemFaderMeterLayout->setSpacing(vtrpon::scalePx(8));
  itemFaderMeterLayout->setAlignment(Qt::AlignHCenter);

  itemFader_ = new AudioFaderWidget(AudioFaderWidget::Role::Item,
                                    itemFaderMeterGroup);
  itemFader_->setObjectName(QStringLiteral("programItemFader"));
  itemFader_->setExtendedTopRange(true);
  itemFaderMeterLayout->addWidget(itemFader_);
  auto *itemMeterContainer = new QWidget(itemFaderMeterGroup);
  itemMeterContainer->setObjectName(
      QStringLiteral("programItemMeterContainer"));
  itemMeterContainer->setFixedWidth(vtrpon::scalePx(kIndicatorWidth));
  itemMeterContainer->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
  auto *itemMeterStack = new QStackedLayout(itemMeterContainer);
  itemMeterStack->setContentsMargins(0, 0, 0, 0);
  itemMeterStack->setStackingMode(QStackedLayout::StackAll);
  itemMeter_ = new AudioMeterWidget(itemMeterContainer);
  itemMeter_->setObjectName(QStringLiteral("programItemAudioMeter"));
  itemMeter_->setAccessibleName(
      vtrpon::uiText("program.item_meter.accessible"));
  itemMeter_->setCompactStripMode(true);
  itemMeter_->setExtendedTopRange(true);
  itemMeterStack->addWidget(itemMeter_); // as wide as SIG under it
  auto *inputSignalOverlay = new QWidget(itemMeterContainer);
  inputSignalOverlay->setObjectName(QStringLiteral("transparentOverlay"));
  auto *inputLayout = new QVBoxLayout(inputSignalOverlay);
  inputLayout->setContentsMargins(0, 0, 0, vtrpon::scalePx(9));
  inputLayout->setSpacing(0);
  inputLayout->addStretch();
  inputSignalIndicator_ = new QLabel(QStringLiteral("SIG"), inputSignalOverlay);
  inputSignalIndicator_->setObjectName(
      QStringLiteral("programItemInputSignal"));
  inputSignalIndicator_->setAccessibleName(
      vtrpon::uiText("program.input_signal.accessible"));
  inputSignalIndicator_->setFixedSize(vtrpon::scaleSize(kIndicatorWidth, 22));
  inputSignalIndicator_->setAlignment(Qt::AlignCenter);
  inputLayout->addWidget(inputSignalIndicator_);
  itemMeterStack->addWidget(inputSignalOverlay);
  itemMeterStack->setCurrentWidget(inputSignalOverlay);
  itemFaderMeterLayout->addWidget(itemMeterContainer);
  audioStripLayout->addWidget(itemFaderMeterGroup, 1, 0);

  itemFadeInControl_ = createFadeControl(
      QStringLiteral("programItemFadeIn"), QStringLiteral("F/I"), audioStrip);
  itemFadeOutControl_ = createFadeControl(
      QStringLiteral("programItemFadeOut"), QStringLiteral("F/O"), audioStrip);
  audioStripLayout->addWidget(itemFadeInControl_.control, 2, 0,
                              Qt::AlignHCenter);
  audioStripLayout->addWidget(itemFadeOutControl_.control, 3, 0,
                              Qt::AlignHCenter);

  auto *separator = new QFrame(audioStrip);
  separator->setObjectName(QStringLiteral("faderSeparator"));
  separator->setFrameShape(QFrame::VLine);
  separator->setFrameShadow(QFrame::Plain);
  audioStripLayout->addWidget(separator, 0, 1, 6, 1);

  auto *masterLabel = new QLabel(vtrpon::uiText("program.master"), audioStrip);
  masterLabel->setObjectName(QStringLiteral("masterFaderLabel"));
  audioStripLayout->addLayout(programTitleRow(masterLabel, audioStrip), 0, 2);

  auto *masterFaderMeterGroup = new QWidget(audioStrip);
  masterFaderMeterGroup->setObjectName(
      QStringLiteral("programMasterFaderMeterGroup"));
  masterFaderMeterGroup->setSizePolicy(QSizePolicy::Expanding,
                                       QSizePolicy::Expanding);
  auto *masterFaderMeterLayout = new QHBoxLayout(masterFaderMeterGroup);
  masterFaderMeterLayout->setContentsMargins(0, 0, 0, 0);
  masterFaderMeterLayout->setSpacing(vtrpon::scalePx(8));
  masterFaderMeterLayout->setAlignment(Qt::AlignHCenter);

  masterFader_ = new AudioFaderWidget(masterFaderMeterGroup);
  masterFader_->setObjectName(QStringLiteral("programMasterFader"));
  masterFader_->setExtendedTopRange(true);
  masterFaderMeterLayout->addWidget(masterFader_);

  auto *masterMeterContainer = new QWidget(masterFaderMeterGroup);
  masterMeterContainer->setObjectName(
      QStringLiteral("programMasterMeterContainer"));
  masterMeterContainer->setFixedWidth(vtrpon::scalePx(kIndicatorWidth));
  masterMeterContainer->setSizePolicy(QSizePolicy::Fixed,
                                      QSizePolicy::Expanding);
  auto *masterMeterStack = new QStackedLayout(masterMeterContainer);
  masterMeterStack->setContentsMargins(0, 0, 0, 0);
  masterMeterStack->setStackingMode(QStackedLayout::StackAll);
  masterMeter_ = new AudioMeterWidget(masterMeterContainer);
  masterMeter_->setObjectName(QStringLiteral("programAudioMeter"));
  masterMeter_->setAccessibleName(
      vtrpon::uiText("program.master_meter.accessible"));
  masterMeter_->setCompactStripMode(true);
  masterMeter_->setExtendedTopRange(true);
  masterMeterStack->addWidget(masterMeter_); // as wide as LIM under it
  auto *muteOverlay = new QWidget(masterMeterContainer);
  muteOverlay->setObjectName(QStringLiteral("transparentOverlay"));
  auto *muteLayout = new QVBoxLayout(muteOverlay);
  muteLayout->setContentsMargins(0, 0, 0, vtrpon::scalePx(9));
  muteLayout->setSpacing(0);
  muteLayout->addStretch();
  // VidDeck: LIM (audio clip limit) sits under the master meter, like SIG
  // under the ITEM meter; MUTE moved to its own row above FTB.
  limitButton_ = new QPushButton(QStringLiteral("LIM"), muteOverlay);
  limitButton_->setObjectName(QStringLiteral("programMasterLimitButton"));
  limitButton_->setCheckable(true);
  limitButton_->setChecked(true);
  limitButton_->setFixedSize(vtrpon::scaleSize(kIndicatorWidth, 22));
  limitButton_->setContextMenuPolicy(Qt::CustomContextMenu);
  muteLayout->addWidget(limitButton_);
  muteButton_ = new QPushButton(vtrpon::uiText("program.mute"), audioStrip);
  muteButton_->setObjectName(QStringLiteral("programMasterMute"));
  muteButton_->setAccessibleName(vtrpon::uiText("program.mute.accessible"));
  muteButton_->setToolTip(vtrpon::uiText("program.mute.tooltip"));
  muteButton_->setCheckable(true);
  muteButton_->setFixedSize(vtrpon::scaleSize(kTransportButtonWidth, kTransportButtonHeight));
  muteButton_->setStyleSheet(QStringLiteral("QPushButton { font-size: 9pt; }"));
  itemMuteButton_ = new QPushButton(vtrpon::uiText("program.mute"), audioStrip);
  itemMuteButton_->setObjectName(QStringLiteral("programItemMute"));
  itemMuteButton_->setAccessibleName(vtrpon::uiText("program.item_mute.accessible"));
  itemMuteButton_->setToolTip(vtrpon::uiText("program.item_mute.tooltip"));
  itemMuteButton_->setCheckable(true);
  itemMuteButton_->setFixedSize(vtrpon::scaleSize(kTransportButtonWidth, kTransportButtonHeight));
  itemMuteButton_->setStyleSheet(QStringLiteral("QPushButton { font-size: 9pt; }"));
  connect(itemMuteButton_, &QPushButton::toggled, this, [this](bool muted) {
    itemMuteButton_->setProperty("effectivelyMuted", muted);
    itemMuteButton_->setProperty("explicitlyMuted", muted);
    repolish(itemMuteButton_);
    emit itemMuteChanged(muted);
  });
  masterMeterStack->addWidget(muteOverlay);
  masterMeterStack->setCurrentWidget(muteOverlay);
  masterFaderMeterLayout->addWidget(masterMeterContainer);
  audioStripLayout->addWidget(masterFaderMeterGroup, 1, 2);

  masterFadeInControl_ = createFadeControl(
      QStringLiteral("programMasterFadeIn"), QStringLiteral("F/I"), audioStrip);
  masterFadeOutControl_ = createFadeControl(
      QStringLiteral("programMasterFadeOut"), QStringLiteral("F/O"), audioStrip);
  // Keep the 24 px duration controls and row pitch; smaller action buttons
  // leave more clearance above and below their hit areas.
  for (QPushButton *button : {itemFadeInControl_.button, itemFadeOutControl_.button,
                             masterFadeInControl_.button, masterFadeOutControl_.button}) {
    button->setFixedHeight(vtrpon::scalePx(kFaderButtonHeight));
  }
  audioStripLayout->addWidget(masterFadeInControl_.control, 2, 2,
                              Qt::AlignHCenter);
  audioStripLayout->addWidget(masterFadeOutControl_.control, 3, 2,
                              Qt::AlignHCenter);
  auto *masterDelayControl = vtrpon::createAudioDelayControl(audioStrip,
      QStringLiteral("programMasterDelaySpin"), "audio.delay.master");
  masterDelaySpin_ = masterDelayControl->spinBox();
  connect(limitButton_, &QPushButton::toggled, this, [this](bool on) {
    updateLimitPresentation();
    emit masterClipLimitChanged(on, limitCeilingDb_);
  });
  connect(limitButton_, &QPushButton::customContextMenuRequested, this, [this](const QPoint &pos) {
    QMenu menu(this);
    for (double ceiling : {0.0, -0.5, -1.0, -2.0, -3.0, -6.0}) {
      QAction *action = menu.addAction(vtrpon::uiText("program.limit.ceiling").arg(ceiling, 0, 'f', 1));
      action->setCheckable(true);
      action->setChecked(qFuzzyCompare(ceiling + 100.0, limitCeilingDb_ + 100.0));
      connect(action, &QAction::triggered, this, [this, ceiling] {
        limitCeilingDb_ = ceiling;
        updateLimitPresentation();
        emit masterClipLimitChanged(limitButton_->isChecked(), limitCeilingDb_);
      });
    }
    menu.exec(limitButton_->mapToGlobal(pos));
  });
  // VidDeck: DELAY row like F/I / F/O; MUTE (FTB size) right above FTB.
  audioStripLayout->addWidget(masterDelayControl, 4, 2, Qt::AlignHCenter);
  audioStripLayout->addWidget(muteButton_, 5, 2, Qt::AlignHCenter);
  connect(masterDelaySpin_, &QSpinBox::valueChanged, this, &ProgramPanel::masterDelayChanged);
  auto *itemDelayControl = vtrpon::createAudioDelayControl(audioStrip,
      QStringLiteral("programItemDelaySpin"), "audio.delay.item");
  itemDelaySpin_ = itemDelayControl->spinBox();
  itemDelaySpin_->setEnabled(false);
  audioStripLayout->addWidget(itemDelayControl, 4, 0, Qt::AlignHCenter);
  audioStripLayout->addWidget(itemMuteButton_, 5, 0, Qt::AlignHCenter);
  connect(itemDelaySpin_, &QSpinBox::valueChanged, this, &ProgramPanel::itemDelayChanged);
  audioStripLayout->setColumnStretch(0, 1);
  audioStripLayout->setColumnStretch(2, 1);
  audioStripLayout->setRowStretch(1, 1);
  // VidDeck 1.24: the CLIP column (and the separator) hide in the
  // multi-output view.
  {
    const std::function<void(QLayout *)> collect = [this, &collect](QLayout *layout) {
      for (int i = 0; i < layout->count(); ++i) {
        QLayoutItem *item = layout->itemAt(i);
        if (QWidget *widget = item->widget()) itemColumnWidgets_.append(widget);
        else if (QLayout *child = item->layout()) collect(child);
      }
    };
    for (int i = 0; i < audioStripLayout->count(); ++i) {
      int row = 0, column = 0, rowSpan = 0, columnSpan = 0;
      audioStripLayout->getItemPosition(i, &row, &column, &rowSpan, &columnSpan);
      if (column > 1) continue;
      QLayoutItem *item = audioStripLayout->itemAt(i);
      if (QWidget *widget = item->widget()) itemColumnWidgets_.append(widget);
      else if (QLayout *child = item->layout()) collect(child);
    }
  }

  auto *faderBank = new QHBoxLayout;
  faderBank->setContentsMargins(0, 0, 0, 0);
  faderBank->setSpacing(vtrpon::scalePx(12));
  auto *playoutStatus = new QVBoxLayout;
  playoutStatus->setContentsMargins(0, 0, 0, 0);
  playoutStatus->setSpacing(vtrpon::scalePx(kPanelSpacing));
  playoutStatus->addWidget(remainingTimePanel);
  // VidDeck 1.24: OUT2 / OUT3 counters under the OUT1 REMAIN TIMER.
  for (int deck = 0; deck < 2; ++deck) {
    const QColor color = deck == 0 ? QColor(QStringLiteral("#E8A93A")) : QColor(QStringLiteral("#9B7BFF"));
    auto *panel = new HardwarePanelWidget(HardwarePanelWidget::Layout::SinglePlate, this);
    panel->setObjectName(QStringLiteral("programAuxTimer%1").arg(deck + 2));
    panel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *box = new QVBoxLayout(panel);
    box->setContentsMargins(vtrpon::scalePx(10), vtrpon::scalePx(4), vtrpon::scalePx(10), vtrpon::scalePx(6));
    box->setSpacing(vtrpon::scalePx(2));
    auto *head = new QHBoxLayout;
    head->setSpacing(vtrpon::scalePx(8));
    auto *tag = new QLabel(QStringLiteral("OUT %1").arg(deck + 2), panel);
    tag->setObjectName(QStringLiteral("programAuxTimerTag"));
    tag->setStyleSheet(QStringLiteral("color:%1;font-weight:bold;").arg(color.name()));
    auto *clip = new QLabel(panel);
    clip->setObjectName(QStringLiteral("programAuxTimerClip"));
    clip->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    head->addWidget(tag);
    head->addWidget(clip, 1);
    box->addLayout(head);
    auto *row = new QHBoxLayout;
    row->setSpacing(vtrpon::scalePx(4));
    auto *back = new QPushButton(QStringLiteral("-1F"), panel);
    auto *forward = new QPushButton(QStringLiteral("+1F"), panel);
    for (QPushButton *button : {back, forward}) {
      button->setFixedSize(vtrpon::scaleSize(40, 22));
      button->setFocusPolicy(Qt::NoFocus);
      button->setAutoRepeat(true);
      button->setAutoRepeatDelay(400);
      button->setAutoRepeatInterval(80);
    }
    connect(back, &QPushButton::clicked, this, [this, deck] { emit auxFrameStepRequested(deck, -1); });
    connect(forward, &QPushButton::clicked, this, [this, deck] { emit auxFrameStepRequested(deck, 1); });
    auto *value = new QLabel(QStringLiteral("--:--:--.--"), panel);
    value->setObjectName(QStringLiteral("programAuxTimerValue"));
    value->setAlignment(Qt::AlignCenter);
    value->setFont(remainingTimeFont);
    value->setFixedHeight(vtrpon::scalePx(34));
    row->addWidget(back, 0, Qt::AlignVCenter);
    row->addWidget(value, 1);
    row->addWidget(forward, 0, Qt::AlignVCenter);
    box->addLayout(row);
    auto *bar = new QWidget(panel);
    bar->setFixedHeight(vtrpon::scalePx(4));
    bar->setProperty("progress", 0.0);
    bar->setProperty("barColor", color);
    bar->installEventFilter(this);
    box->addWidget(bar);
    panel->hide();
    auxTimerPanels_[size_t(deck)] = panel;
    auxTimerClips_[size_t(deck)] = clip;
    auxTimerValues_[size_t(deck)] = value;
    auxTimerBars_[size_t(deck)] = bar;
    playoutStatus->addWidget(panel);
  }
  playoutStatus->addWidget(endModePanel);
  playoutStatus->addWidget(playbackRatePanel_);
  // VidDeck: DSK retired; the MAL (setLibraryWidget) takes this space.
  libraryHost_ = new QVBoxLayout;
  libraryHost_->setContentsMargins(0, 0, 0, 0);
  libraryHost_->addStretch(1); // replaced by the MAL
  playoutStatus->addLayout(libraryHost_, 1);
  effectsPanel->hide();
  faderBank->addLayout(playoutStatus, 1);
  auto *audioColumn = new QVBoxLayout;
  audioColumn->setContentsMargins(0, 0, 0, 0);
  audioColumn->setSpacing(vtrpon::scalePx(kPanelSpacing));
  audioColumn->addWidget(audioStrip, 1);
  audioStrip_->setMinimumHeight(vtrpon::scalePx(kFaderBankMinimumHeight));
  itemFader_->setMinimumHeight(vtrpon::scalePx(250));
  masterFader_->setMinimumHeight(vtrpon::scalePx(250));
  faderBank->addLayout(audioColumn);

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(vtrpon::scalePx(kPanelMargin),
                             vtrpon::scalePx(kPanelMargin),
                             vtrpon::scalePx(kPanelMargin),
                             vtrpon::scalePx(kPanelMargin));
  layout->setSpacing(vtrpon::scalePx(kPanelSpacing));
  layout->addLayout(sectionHeader);
  layout->addWidget(quadHost_);
  layout->addWidget(fileLabel_);
  layout->addWidget(seekBar_);
  layout->addLayout(faderBank, 1);
  layout->addWidget(actionPanel);
  layout->activate();

  manualFadeAnimation_ = new QVariantAnimation(this);
  manualFadeAnimation_->setObjectName(
      QStringLiteral("programManualFadeAnimation"));
  manualFadeAnimation_->setEasingCurve(QEasingCurve::Linear);
  connect(manualFadeAnimation_, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &value) {
            AudioFaderWidget *fader = nullptr;
            if (manualFadeTarget_ == ManualFadeTarget::Item) {
              fader = itemFader_;
            } else if (manualFadeTarget_ == ManualFadeTarget::Master) {
              fader = masterFader_;
            }
            if (fader) {
              fader->setLinearGain(value.toDouble());
            }
          });
  connect(manualFadeAnimation_, &QVariantAnimation::finished, this, [this] {
    if (activeFadeButton_) {
      setButtonActive(activeFadeButton_, false);
    }
    activeFadeButton_ = nullptr;
    manualFadeTarget_ = ManualFadeTarget::None;
  });

  connect(offAirButton_, &QPushButton::clicked, this,
          &ProgramPanel::offAirRequested);
  connect(playButton_, &QPushButton::clicked, this,
          &ProgramPanel::playRequested);
  connect(pauseButton_, &QPushButton::clicked, this,
          &ProgramPanel::pauseRequested);
  connect(frameBackButton_, &QPushButton::clicked, this,
          [this] { emit frameStepRequested(-1); });
  connect(frameForwardButton_, &QPushButton::clicked, this,
          [this] { emit frameStepRequested(1); });
  connect(ftbButton_, &QPushButton::clicked, this, &ProgramPanel::ftbRequested);
  connect(dskOnButton_, &QPushButton::clicked, this,
          &ProgramPanel::dskToggleRequested);
  connect(dskPlayButton_, &QPushButton::clicked, this,
          &ProgramPanel::dskPlayRequested);
  connect(dskPauseButton_, &QPushButton::clicked, this,
          &ProgramPanel::dskPauseRequested);
  connect(seekBar_, &QSlider::sliderMoved, this,
          [this] { emit seekRequested(seekBar_->timelinePosition()); });
  connect(seekBar_, &QSlider::sliderReleased, this,
          [this] { emit seekRequested(seekBar_->timelinePosition()); });
  connect(itemFader_, &QSlider::valueChanged, this,
          [this] { emit itemVolumeChanged(itemFader_->linearGain()); });
  connect(masterFader_, &QSlider::valueChanged, this,
          [this] { emit masterVolumeChanged(masterFader_->linearGain()); });
  operations_ = operations ? operations : new ControllerOperations(this);
  using A = ControllerOperations::Action;
  // Availability is Controller state, independent of whether this window is
  // shown. The same guards apply to buttons, shortcuts and external inputs.
  operations_->setGuard<>(A::OffAir, this, [this] {
    return hasOnAirMedia_;
  });
  operations_->setGuard<>(A::ToggleFtb, this, [this] {
    return ftbControlsEnabled_;
  });
  operations_->setGuard<>(A::ToggleDsk, this, [this] {
    return dskOn_ || dskCueState_ == DskCueState::Loading
        || dskSelectionAvailable_;
  });
  for (const auto action : {A::ProgramPlay, A::ProgramPause,
                            A::ProgramTogglePlayback}) {
    operations_->setGuard<>(action, this, [this] {
      return hasOnAirMedia_;
    });
  }
  const auto cacheFadeDuration = [this](FadeControlWidgets &control) {
    connect(control.durationSpinBox, &QDoubleSpinBox::valueChanged, this,
            [&control](double value) { control.durationSeconds = value; });
  };
  const auto bindVolume = [this](A set, A adjust, A reset, AudioFaderWidget *fader) {
    operations_->setGuard<int>(set, this, [fader](int value) {
      return fader->isEnabled() && value >= fader->minimum()
          && value <= fader->maximum();
    });
    operations_->setGuard<int>(adjust, this,
                              [fader](int) { return fader->isEnabled(); });
    operations_->setGuard<>(reset, this,
                           [fader] { return fader->isEnabled(); });
    const auto applyValue = [this, fader](int value) {
      handleUserFaderOperation(fader);
      fader->setValue(value);
      return true;
    };
    operations_->bind<int>(set, this, applyValue);
    operations_->bind<int>(adjust, this, [fader, applyValue](int delta) {
      const auto value = std::clamp(qint64(fader->value()) + delta,
                                   qint64(fader->minimum()), qint64(fader->maximum()));
      return applyValue(int(value));
    });
    operations_->bind<>(reset, this, [applyValue] { return applyValue(0); });
    fader->setUserValueHandler([this, set](int value) { (void)operations_->execute(set, value); });
  };
  bindVolume(A::SetItemVolume, A::AdjustItemVolume, A::ResetItemVolume, itemFader_);
  bindVolume(A::SetMasterVolume, A::AdjustMasterVolume, A::ResetMasterVolume, masterFader_);
  const auto bindFade = [this, &cacheFadeDuration](A action, AudioFaderWidget *fader,
                             FadeControlWidgets &control, bool fadeIn,
                             ManualFadeTarget target) {
    auto *button = control.button;
    cacheFadeDuration(control);
    operations_->bind<>(action, this, [this, fader, button, &control, fadeIn, target] {
      const double gain = fadeIn ? (target == ManualFadeTarget::Item ? itemNominalGain_ : 1.0) : 0.0;
      startManualFade(fader, button, control.durationSeconds, gain, target);
      return true;
    });
    connect(button, &QPushButton::clicked, this,
            [this, action] { (void)operations_->execute(action); });
  };
  bindFade(A::ItemFadeIn, itemFader_, itemFadeInControl_, true, ManualFadeTarget::Item);
  bindFade(A::ItemFadeOut, itemFader_, itemFadeOutControl_, false, ManualFadeTarget::Item);
  bindFade(A::MasterFadeIn, masterFader_, masterFadeInControl_, true, ManualFadeTarget::Master);
  bindFade(A::MasterFadeOut, masterFader_, masterFadeOutControl_, false, ManualFadeTarget::Master);
  operations_->setGuard<bool>(A::MasterMute, this,
      [this](bool) { return muteButton_->isEnabled(); });
  operations_->bind<bool>(A::MasterMute, this, [this](bool muted) {
    muteButton_->setChecked(muted);
    emit masterMuteChanged(muted);
    return true;
  });
  connect(muteButton_, &QPushButton::clicked, this,
          [this](bool muted) { (void)operations_->execute(A::MasterMute, muted); });
  // VidDeck 1.15: CLIP MUTE from Stream Deck / MIDI toggles the same button.
  operations_->setGuard<>(A::ToggleItemMute, this,
      [this] { return itemMuteButton_->isEnabled() && !itemMuteButton_->isHidden(); });
  operations_->bind<>(A::ToggleItemMute, this, [this] {
    itemMuteButton_->toggle();
    return true;
  });

  itemFader_->installEventFilter(this);
  masterFader_->installEventFilter(this);
  setTabOrder(seekBar_, totalModeButton_);
  setTabOrder(totalModeButton_, playbackRateButtons_.front());
  for (std::size_t index = 1; index < playbackRateButtons_.size(); ++index) {
    setTabOrder(playbackRateButtons_[index - 1],
                playbackRateButtons_[index]);
  }
  setTabOrder(playbackRateButtons_.back(), itemFader_);
  setTabOrder(itemFader_, masterFader_);
  setTabOrder(masterFader_, muteButton_);
  setTabOrder(muteButton_, itemMuteButton_);
  setTabOrder(muteButton_, itemFadeInControl_.button);
  setTabOrder(itemFadeInControl_.button,
              itemFadeInControl_.durationSpinBox);
  setTabOrder(itemFadeInControl_.durationSpinBox,
              itemFadeInControl_.increaseButton);
  setTabOrder(itemFadeInControl_.increaseButton,
              itemFadeInControl_.decreaseButton);
  setTabOrder(itemFadeInControl_.decreaseButton,
              masterFadeInControl_.button);
  setTabOrder(masterFadeInControl_.button,
              masterFadeInControl_.durationSpinBox);
  setTabOrder(masterFadeInControl_.durationSpinBox,
              masterFadeInControl_.increaseButton);
  setTabOrder(masterFadeInControl_.increaseButton,
              masterFadeInControl_.decreaseButton);
  setTabOrder(masterFadeInControl_.decreaseButton,
              itemFadeOutControl_.button);
  setTabOrder(itemFadeOutControl_.button,
              itemFadeOutControl_.durationSpinBox);
  setTabOrder(itemFadeOutControl_.durationSpinBox,
              itemFadeOutControl_.increaseButton);
  setTabOrder(itemFadeOutControl_.increaseButton,
              itemFadeOutControl_.decreaseButton);
  setTabOrder(itemFadeOutControl_.decreaseButton,
              masterFadeOutControl_.button);
  setTabOrder(masterFadeOutControl_.button,
              masterFadeOutControl_.durationSpinBox);
  setTabOrder(masterFadeOutControl_.durationSpinBox,
              masterFadeOutControl_.increaseButton);
  setTabOrder(masterFadeOutControl_.increaseButton,
              masterFadeOutControl_.decreaseButton);
  setTabOrder(masterFadeOutControl_.decreaseButton, dskOnButton_);

  setPlaybackState(false, false);
  setFtbButtonActive(false);
  updateDskControls();
  setMuteAppearance(false, masterFaderAtSilence());
  setInputSignalAppearance(false, false);
  resetAudioPresentation();
  retranslateUi();
  vtrpon::preserveFocusOnButtonClick(this);
}

QWidget *ProgramPanel::monitorWindow() const { return monitorWindow_; }

void ProgramPanel::changeEvent(QEvent *event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::LanguageChange) {
    retranslateUi();
  }
}

void ProgramPanel::paintEvent(QPaintEvent *event) {
  QWidget::paintEvent(event);
  if (!monitorWindow_ || fileName_.isEmpty()) {
    return;
  }
  QWidget *monitor = multiView_ && quadHost_ ? quadHost_ : monitorWindow_;
  const QRectF frameRect(monitor->mapTo(this, QPoint(0, 0)), monitor->size());
  QPainter painter(this);
  vtrpon::drawMonitorNeonOutline(painter, frameRect,
                                QColor(QStringLiteral("#ed555c")));
}

bool ProgramPanel::eventFilter(QObject *watched, QEvent *event) {
  if (event->type() == QEvent::Paint) {
    for (QWidget *bar : auxTimerBars_) {
      if (watched != bar) continue;
      QPainter painter(bar);
      painter.setRenderHint(QPainter::Antialiasing, true);
      painter.setPen(Qt::NoPen);
      painter.setBrush(QColor(QStringLiteral("#2A3440")));
      const qreal r = bar->height() / 2.0;
      painter.drawRoundedRect(QRectF(bar->rect()), r, r);
      const double progress = std::clamp(bar->property("progress").toDouble(), 0.0, 1.0);
      if (progress > 0.0) {
        painter.setBrush(bar->property("barColor").value<QColor>());
        painter.drawRoundedRect(QRectF(0, 0, bar->width() * progress, bar->height()), r, r);
      }
      return true;
    }
  }
  AudioFaderWidget *fader = nullptr;
  if (watched == itemFader_) {
    fader = itemFader_;
  } else if (watched == masterFader_) {
    fader = masterFader_;
  }
  if (!fader) {
    return QWidget::eventFilter(watched, event);
  }

  bool userOperation = false;
  if (event->type() == QEvent::MouseButtonPress
      || event->type() == QEvent::MouseButtonDblClick) {
    const auto *mouseEvent = static_cast<QMouseEvent *>(event);
    userOperation = mouseEvent->button() == Qt::LeftButton;
  }
  if (userOperation) {
    handleUserFaderOperation(fader);
  }
  return QWidget::eventFilter(watched, event);
}

void ProgramPanel::setPlayerBackground(const QColor &color) {
  playerBackgroundColor_ = color.isValid() ? QColor(color.rgb()) : QColor(Qt::black);
  updateBackgroundPresentation();
}

void ProgramPanel::updateBackgroundPresentation() {
  backgroundColorButton_->setIcon(backgroundSwatch(playerBackgroundColor_));
  const QString description = vtrpon::uiText("settings.category.player_background")
      + QStringLiteral(" (%1)").arg(playerBackgroundColor_.name().toUpper());
  backgroundColorButton_->setAccessibleName(description);
  backgroundColorButton_->setToolTip(description);
  for (auto *action : backgroundColorActions_) {
    const QSignalBlocker blocker(action);
    action->setChecked(action->data().value<QColor>() == playerBackgroundColor_);
  }
  otherBackgroundColorAction_->setIcon(backgroundSwatch(playerBackgroundColor_));
}

void ProgramPanel::setItemDelayFrames(int frames) {
  const QSignalBlocker blocker(itemDelaySpin_);
  itemDelaySpin_->setValue(frames);
}

void ProgramPanel::setMasterClipLimit(bool enabled, double ceilingDb) {
  limitCeilingDb_ = std::clamp(ceilingDb, -12.0, 0.0);
  const QSignalBlocker blocker(limitButton_);
  limitButton_->setChecked(enabled);
  updateLimitPresentation();
}

void ProgramPanel::setMasterClipLimiting(bool limiting) {
  if (limitButton_->property("limiting").toBool() == limiting) return;
  limitButton_->setProperty("limiting", limiting);
  updateLimitPresentation();
}

void ProgramPanel::updateLimitPresentation() {
  if (!limitButton_) return;
  const bool on = limitButton_->isChecked();
  const bool limiting = on && limitButton_->property("limiting").toBool();
  // Off: grey. On: green text. Limiting right now: amber.
  limitButton_->setStyleSheet(limiting
      ? QStringLiteral("QPushButton { background: #B8741A; color: white; font-weight: bold; font-size: 10px; padding: 0 0 1px 0; border: none; }")
      : on ? QStringLiteral("QPushButton { background: #1F4D33; color: #3DDC84; font-weight: bold; font-size: 10px; padding: 0 0 1px 0; border: none; }")
           : QStringLiteral("QPushButton { background: #2C3038; color: #9AA0A6; font-weight: bold; font-size: 10px; padding: 0 0 1px 0; border: none; }"));
  limitButton_->setToolTip(vtrpon::uiText(on ? "program.limit.tooltip_on" : "program.limit.tooltip_off")
                               .arg(limitCeilingDb_, 0, 'f', 1));
  limitButton_->setAccessibleName(limitButton_->toolTip());
}

void ProgramPanel::retranslateUi() {
  updateLimitPresentation();
  vtrpon::retranslateAudioDelayControl(itemDelaySpin_, "audio.delay.item");
  vtrpon::retranslateAudioDelayControl(masterDelaySpin_, "audio.delay.master");
  backgroundColorTitleAction_->setText(vtrpon::uiText("settings.background.color"));
  const char *colorIds[] = {"settings.background.black", "settings.background.green",
      "settings.background.blue", "settings.background.white"};
  for (int i = 0; i < 4; ++i)
    backgroundColorActions_[i]->setText(vtrpon::uiText(colorIds[i]));
  otherBackgroundColorAction_->setText(vtrpon::uiText("settings.background.other"));
  backgroundColorMenu_->setTitle(vtrpon::uiText("settings.category.player_background"));
  updateBackgroundPresentation();
  findChild<QLabel *>(QStringLiteral("programSectionTitle"))
      ->setText(vtrpon::uiText("program.section"));
  findChild<QWidget *>(QStringLiteral("programActionPanel"))
      ->setAccessibleName(vtrpon::uiText("program.actions.accessible"));
  findChild<QWidget *>(QStringLiteral("programEffectsActionPanel"))
      ->setAccessibleName(vtrpon::uiText("program.effects.accessible"));
  findChild<QWidget *>(QStringLiteral("programTransportActionPanel"))
      ->setAccessibleName(vtrpon::uiText("program.transport.accessible"));
  findChild<QWidget *>(QStringLiteral("programFtbActionPanel"))
      ->setAccessibleName(vtrpon::uiText("program.ftb.accessible"));
  itemMeter_->setAccessibleName(vtrpon::uiText("program.item_meter.accessible"));
  masterMeter_->setAccessibleName(vtrpon::uiText("program.master_meter.accessible"));
  offAirButton_->setText(vtrpon::uiText("program.off_air"));
  ftbButton_->setText(QStringLiteral("FTB"));
  dskOnButton_->setText(QStringLiteral("DSK"));
  dskPlayButton_->setText(vtrpon::uiText("common.play").toUpper());
  dskPauseButton_->setText(vtrpon::uiText("common.pause").toUpper());
  dskPlayButton_->setAccessibleName(
      vtrpon::uiText("program.dsk.play.tooltip"));
  dskPauseButton_->setAccessibleName(
      vtrpon::uiText("program.dsk.pause.tooltip"));
  dskPlayButton_->setToolTip(vtrpon::uiText("program.dsk.play.tooltip"));
  dskPauseButton_->setToolTip(vtrpon::uiText("program.dsk.pause.tooltip"));
  pauseButton_->setText(vtrpon::uiText("common.pause").toUpper());
  playButton_->setText(vtrpon::uiText("common.play").toUpper());
  offAirButton_->setAccessibleName(vtrpon::uiText("program.off_air.accessible"));
  ftbButton_->setAccessibleName(vtrpon::uiText("program.ftb.accessible"));
  pauseButton_->setAccessibleName(vtrpon::uiText("program.pause.accessible"));
  playButton_->setAccessibleName(vtrpon::uiText("program.play.accessible"));
  seekBar_->setAccessibleName(vtrpon::uiText("program.seek.accessible"));
  totalModeButton_->setText(
      vtrpon::uiText("program.remaining.total_mode"));
  totalModeButton_->setAccessibleName(
      vtrpon::uiText("program.remaining.total_mode.accessible"));
  totalModeButton_->setToolTip(
      vtrpon::uiText("program.remaining.total_mode.tooltip"));
  QWidget *remainingModule =
      findChild<QWidget *>(QStringLiteral("programRemainingModule"));
  remainingModule->setAccessibleName(
      vtrpon::uiText("program.remaining.panel_accessible"));
  remainingModule->findChild<QLabel *>(
      QStringLiteral("programControlModuleTitle"))
      ->setText(vtrpon::uiText("program.remaining.title"));
  applyTimeModeTexts();
  QWidget *endModeModule =
      findChild<QWidget *>(QStringLiteral("programEndModeModule"));
  endModeModule->setAccessibleName(
      vtrpon::uiText("program.end_mode.panel_accessible"));
  endModeModule->findChild<QLabel *>(
      QStringLiteral("programControlModuleTitle"))
      ->setText(vtrpon::uiText("edit.end_mode.title"));
  playbackRatePanel_->setAccessibleName(
      vtrpon::uiText("program.playback_rate.panel_accessible"));
  playbackRateTitle_->setText(
      vtrpon::uiText("program.playback_rate.title"));
  for (QPushButton *button : playbackRateButtons_) {
    const QString rate = button->text();
    const QString accessibleName =
        vtrpon::uiText("program.playback_rate.button.accessible").arg(rate);
    button->setAccessibleName(accessibleName);
    button->setToolTip(accessibleName);
  }
  findChild<QWidget *>(QStringLiteral("programMasterAudioStrip"))
      ->setAccessibleName(vtrpon::uiText("program.audio.accessible"));
  inputSignalIndicator_->setText(QStringLiteral("SIG"));
  inputSignalIndicator_->setAccessibleName(
      vtrpon::uiText("program.input_signal.accessible"));
  muteButton_->setText(vtrpon::uiText("program.mute"));
  itemMuteButton_->setText(vtrpon::uiText("program.mute"));
  itemMuteButton_->setAccessibleName(vtrpon::uiText("program.item_mute.accessible"));
  itemMuteButton_->setToolTip(vtrpon::uiText("program.item_mute.tooltip"));
  muteButton_->setAccessibleName(vtrpon::uiText("program.mute.accessible"));
  muteButton_->setToolTip(vtrpon::uiText("program.mute.tooltip"));
  findChild<QLabel *>(QStringLiteral("itemFaderLabel"))
      ->setText(vtrpon::uiText("program.item"));
  findChild<QLabel *>(QStringLiteral("masterFaderLabel"))
      ->setText(vtrpon::uiText("program.master"));
  retranslateFadeControl(itemFadeInControl_,
                         vtrpon::uiText("program.item"),
                         vtrpon::uiText("edit.fade_in"));
  retranslateFadeControl(itemFadeOutControl_,
                         vtrpon::uiText("program.item"),
                         vtrpon::uiText("edit.fade_out"));
  retranslateFadeControl(masterFadeInControl_,
                         vtrpon::uiText("program.master"),
                         vtrpon::uiText("edit.fade_in"));
  retranslateFadeControl(masterFadeOutControl_,
                         vtrpon::uiText("program.master"),
                         vtrpon::uiText("edit.fade_out"));
  if (playPauseShortcut_.isEmpty()) {
    playButton_->setToolTip(vtrpon::uiText("program.play.tooltip"));
  } else {
    setPlayPauseShortcutLabel(playPauseShortcut_);
  }
  updateFilePresentation();
  updateRemainingPresentation();
  updateEndModePresentation();
  updateDskControls();
  setInputSignalAppearance(inputSignalActive_, inputSignalClipped_);
}

void ProgramPanel::setPlayPauseShortcutLabel(const QString &shortcut) {
  playPauseShortcut_ = shortcut;
  pauseButton_->setToolTip(
      vtrpon::uiText("program.pause.shortcut_tooltip").arg(shortcut));
  playButton_->setToolTip(
      vtrpon::uiText("program.play.shortcut_tooltip").arg(shortcut));
}

void ProgramPanel::setFile(const QString &fileName,
                           const QString &absolutePath) {
  fileName_ = fileName;
  fileAbsolutePath_ = absolutePath;
  programFault_ = false;
  programFaultDetail_.clear();
  sourceTimecode_ = {};
  vtrpon::requestSourceTimecode(
      absolutePath, this, [this, absolutePath](const vtrpon::SourceTimecodeInfo &info) {
        if (fileAbsolutePath_ != absolutePath) return;
        sourceTimecode_ = info;
        updateRemainingPresentation();
      });
  updateFilePresentation();
  updateRemainingPresentation();
}

void ProgramPanel::clearFile() {
  fileName_.clear();
  fileAbsolutePath_.clear();
  programFault_ = false;
  programFaultDetail_.clear();
  updateFilePresentation();
}

void ProgramPanel::setProgramFault(const QString &detail) {
  programFault_ = true;
  programFaultDetail_ = detail;
  updateFilePresentation();
}

void ProgramPanel::clearProgramFault() {
  programFault_ = false;
  programFaultDetail_.clear();
  updateFilePresentation();
}

void ProgramPanel::updateFilePresentation() {
  update();
  if (programFault_) {
    fileLabel_->setText(fileName_.isEmpty()
                            ? vtrpon::uiText("program.error.label")
                            : vtrpon::uiText("program.error.file_label")
                                  .arg(fileName_));
    fileLabel_->setToolTip(programFaultDetail_);
    fileLabel_->setAccessibleName(
        vtrpon::uiText("program.error.accessible").arg(programFaultDetail_));
  } else if (fileName_.isEmpty()) {
    fileLabel_->setText(vtrpon::uiText("program.file.none"));
    fileLabel_->setToolTip(QString());
    fileLabel_->setAccessibleName(
        vtrpon::uiText("program.file.none_accessible"));
  } else {
    fileLabel_->setText(fileName_);
    fileLabel_->setToolTip(fileAbsolutePath_);
    fileLabel_->setAccessibleName(
        vtrpon::uiText("program.file.current_accessible").arg(fileName_));
  }
  fileLabel_->setProperty("fault", programFault_);
  repolish(fileLabel_);
}

void ProgramPanel::setTimelineDuration(qint64 durationMs) {
  seekBar_->setTimelineDuration(durationMs);
}

void ProgramPanel::setTimelinePosition(qint64 positionMs) {
  seekBar_->setTimelinePosition(positionMs);
  timelinePositionMs_ = positionMs;
  if (timeMode_ != vtrpon::DeckTimeMode::Remaining || showTimeRange_)
    updateRemainingPresentation();
  else if (previewCounterKinds_ & vtrpon::PreviewCounterTimecode)
    emitPreviewCounters();  // VidDeck 1.36.12: the timecode on the ON AIR preview
}

void ProgramPanel::setShowTimeRange(std::optional<PlaylistShowTimeRange> range) {
  if (showTimeRange_ == range) return;
  showTimeRange_ = range;
  updateRemainingPresentation();
}

void ProgramPanel::applyTimeModeTexts() {
  if (!timeModeButton_) return;
  const bool remaining = timeMode_ == vtrpon::DeckTimeMode::Remaining;
  timeModeButton_->setText(vtrpon::uiText(
      remaining ? "deck.time.mode.remaining"
      : timeMode_ == vtrpon::DeckTimeMode::Elapsed ? "deck.time.mode.elapsed"
                                                   : "deck.time.mode.source_tc"));
  timeModeButton_->setToolTip(vtrpon::uiText("deck.time.mode.tooltip"));
  if (remainingTimeTitle_) {
    remainingTimeTitle_->setText(vtrpon::uiText(
        remaining ? "program.remaining.title"
        : timeMode_ == vtrpon::DeckTimeMode::Elapsed ? "program.time.title.elapsed"
                                                     : "program.time.title.source_tc"));
  }
  // The Total switch only applies to the remaining time.
  totalModeButton_->setEnabled(remaining);
  if (frameBackButton_) {
    frameBackButton_->setToolTip(vtrpon::uiText("deck.frame_back.tooltip"));
    frameBackButton_->setAccessibleName(vtrpon::uiText("deck.frame_back.tooltip"));
    frameForwardButton_->setToolTip(vtrpon::uiText("deck.frame_forward.tooltip"));
    frameForwardButton_->setAccessibleName(vtrpon::uiText("deck.frame_forward.tooltip"));
  }
}

qint64 ProgramPanel::timelinePosition() const {
  return seekBar_->timelinePosition();
}

bool ProgramPanel::isTimelineSliderDown() const {
  return seekBar_->isSliderDown();
}

void ProgramPanel::setRangeMarkers(qint64 inPointMs,
                                   std::optional<qint64> outPointMs) {
  seekBar_->setRangeMarkers(inPointMs, outPointMs);
}

void ProgramPanel::clearRangeMarkers() { seekBar_->clearRangeMarkers(); }

void ProgramPanel::setRemainingTime(qint64 remainingMs) {
  remainingMs_ = remainingMs;
  updateRemainingPresentation();
}

void ProgramPanel::updateRemainingPresentation() {
  updateRemainingLabel();
  emitPreviewCounters();
}

ProgramPanel::RemainingDisplay ProgramPanel::remainingDisplay(bool totalMode) const {
  RemainingDisplay result;
  const std::optional<PlaylistShowTimeRange> showTime =
      hasOnAirMedia_ && !fileAbsolutePath_.isEmpty() ? showTimeRange_ : std::nullopt;
  if (showTime && !totalMode) {
    const auto count = vtrpon::showTimeCount(timelinePositionMs_, showTime->startMs,
                                             showTime->endMs, true);
    const qint64 wallClockMs = static_cast<qint64>(
        std::ceil(static_cast<double>(count.valueMs) / playbackRate_));
    result.value = (count.beforeStart ? QStringLiteral("-")
                    : count.pastEnd ? QStringLiteral("+") : QString()) +
                   formatRemainingTime(wallClockMs);
    result.alert = count.pastEnd || (!count.beforeStart && wallClockMs > 0 &&
                                     wallClockMs <= kRemainingAlertThresholdMs);
    return result;
  }
  const qint64 wallClockRemainingMs = totalMode && totalRemainingMs_
      ? (std::max)(*totalRemainingMs_, qint64{0})
      : static_cast<qint64>(std::ceil(
            static_cast<double>((std::max)(remainingMs_, qint64{0})) /
            playbackRate_));
  result.infinite = totalMode && totalRemainingInfinite_;
  result.value = result.infinite ? QString(QChar(0x221e))
                                 : formatRemainingTime(wallClockRemainingMs);
  result.alert = !result.infinite && wallClockRemainingMs > 0 &&
                 wallClockRemainingMs <= kRemainingAlertThresholdMs;
  return result;
}

void ProgramPanel::updateRemainingLabel() {
  const auto setAlert = [this](bool alert) {
    if (remainingTimeLabel_->property("endingSoon").toBool() != alert) {
      remainingTimeLabel_->setProperty("endingSoon", alert);
      repolish(remainingTimeLabel_);
    }
  };
  // VidDeck 1.17 ShowTime: minus before Start; after End the count goes on
  // in red (playback still ends at OUT).
  const std::optional<PlaylistShowTimeRange> showTime =
      hasOnAirMedia_ && !fileAbsolutePath_.isEmpty() ? showTimeRange_ : std::nullopt;
  if (timeMode_ != vtrpon::DeckTimeMode::Remaining &&
      hasOnAirMedia_ && !fileAbsolutePath_.isEmpty()) {
    QString value;
    bool pastEnd = false;
    if (showTime && timeMode_ == vtrpon::DeckTimeMode::Elapsed) {
      const auto count = vtrpon::showTimeCount(timelinePositionMs_, showTime->startMs,
                                               showTime->endMs, false);
      value = (count.beforeStart ? QStringLiteral("-") : QString()) +
              vtrpon::formatSourceTimecode(count.valueMs, sourceTimecode_, false);
      pastEnd = count.pastEnd;
    } else {
      value = vtrpon::formatSourceTimecode(
          timelinePositionMs_, sourceTimecode_,
          timeMode_ == vtrpon::DeckTimeMode::SourceTimecode);
      pastEnd = showTime && timelinePositionMs_ > showTime->endMs;
    }
    if (remainingTimeLabel_->text() != value) remainingTimeLabel_->setText(value);
    setAlert(pastEnd);
    return;
  }
  const bool totalMode = totalModeEnabled() &&
                         (totalRemainingMs_ || totalRemainingInfinite_);
  const RemainingDisplay display = remainingDisplay(totalMode);
  if (remainingTimeLabel_->text() != display.value)
    remainingTimeLabel_->setText(display.value);
  // Same as before: ShowTime (without Total) reads as the remaining time.
  const bool totalName = totalMode && !(showTime && !totalMode);
  const QString accessibleName = vtrpon::uiText(
      totalName ? "program.remaining.total_accessible"
                : "program.remaining.accessible").arg(display.value);
  if (remainingTimeLabel_->accessibleName() != accessibleName)
    remainingTimeLabel_->setAccessibleName(accessibleName);
  setAlert(display.alert);
}

void ProgramPanel::setPreviewCounterKinds(int kinds) {
  if (previewCounterKinds_ == kinds) return;
  previewCounterKinds_ = kinds;
  lastPreviewCounters_.clear();
  emit previewCountersChanged();
  emitPreviewCounters();
}

bool ProgramPanel::totalRemainingNeeded() const {
  return totalModeEnabled() || (previewCounterKinds_ & vtrpon::PreviewCounterTotal);
}

QList<vtrpon::PreviewCounterItem> ProgramPanel::previewCounters() const {
  QList<vtrpon::PreviewCounterItem> items;
  const bool media = hasOnAirMedia_ && !fileAbsolutePath_.isEmpty();
  if (previewCounterKinds_ & vtrpon::PreviewCounterTimecode) {
    vtrpon::PreviewCounterItem item{QStringLiteral("TC"), QStringLiteral("--:--:--:--")};
    if (media) {
      item.text = vtrpon::formatSourceTimecode(timelinePositionMs_, sourceTimecode_, true);
      item.alert = showTimeRange_ && timelinePositionMs_ > showTimeRange_->endMs;
    }
    items.append(item);
  }
  if (previewCounterKinds_ & vtrpon::PreviewCounterRemaining) {
    const RemainingDisplay display = remainingDisplay(false);
    items.append({vtrpon::uiText("preview.counter.remain"), display.value, display.alert});
  }
  if (previewCounterKinds_ & vtrpon::PreviewCounterTotal) {
    vtrpon::PreviewCounterItem item{vtrpon::uiText("preview.counter.total"),
                                    QStringLiteral("--:--:--.--")};
    if (totalRemainingMs_ || totalRemainingInfinite_) {
      const RemainingDisplay display = remainingDisplay(true);
      item.text = display.value;
      item.alert = display.alert;
    }
    items.append(item);
  }
  if (previewCounterKinds_ & vtrpon::PreviewCounterTimer) {
    QString caption = remainingTimeTitle_ ? remainingTimeTitle_->text() : QString();
    if (timeMode_ == vtrpon::DeckTimeMode::Remaining && totalModeEnabled() &&
        (totalRemainingMs_ || totalRemainingInfinite_))
      caption += QStringLiteral(" (") + vtrpon::uiText("preview.counter.total") +
                 QStringLiteral(")");
    items.append({caption, remainingTimeLabel_->text(),
                  remainingTimeLabel_->property("endingSoon").toBool()});
  }
  return items;
}

void ProgramPanel::emitPreviewCounters() {
  if (previewCounterKinds_ == 0) return;
  QList<vtrpon::PreviewCounterItem> items = previewCounters();
  if (items == lastPreviewCounters_) return;
  lastPreviewCounters_ = std::move(items);
  emit previewCountersChanged();
}

void ProgramPanel::setTotalRemainingTime(qint64 remainingMs) {
  const qint64 boundedRemainingMs = (std::max)(remainingMs, qint64{0});
  if (totalRemainingMs_ == boundedRemainingMs &&
      !totalRemainingInfinite_) {
    return;
  }
  totalRemainingMs_ = boundedRemainingMs;
  totalRemainingInfinite_ = false;
  updateRemainingPresentation();
}

void ProgramPanel::setTotalRemainingInfinite() {
  if (!totalRemainingMs_ && totalRemainingInfinite_) {
    return;
  }
  totalRemainingMs_.reset();
  totalRemainingInfinite_ = true;
  updateRemainingPresentation();
}

void ProgramPanel::clearTotalRemainingTime() {
  if (!totalRemainingMs_ && !totalRemainingInfinite_) {
    return;
  }
  totalRemainingMs_.reset();
  totalRemainingInfinite_ = false;
  updateRemainingPresentation();
}

void ProgramPanel::applyTimeSettings() {
  totalModeButton_->setChecked(vtrpon::savedRemainingTotal());
}

bool ProgramPanel::totalModeEnabled() const {
  return totalModeButton_ && totalModeButton_->isChecked();
}

void ProgramPanel::setEndMode(const PlaylistItemSettings &settings,
                              int currentPlayCount) {
  endModeSettings_ = settings;
  currentPlayCount_ = (std::max)(currentPlayCount, 0);
  updateEndModePresentation();
}

void ProgramPanel::clearEndMode() {
  endModeSettings_.reset();
  currentPlayCount_ = 0;
  updateEndModePresentation();
}

void ProgramPanel::setOffAirButtonVisible(bool visible) {
  offAirButton_->setVisible(visible);
}

void ProgramPanel::setFtbControlsVisible(bool visible) {
  ftbControlsEnabled_ = visible;
  if (ftbPanel_) {
    ftbPanel_->setVisible(visible);
  }
}

void ProgramPanel::setPlaybackRateControlsVisible(bool visible) {
  if (playbackRatePanel_) {
    playbackRatePanel_->setVisible(visible);
  }
}

void ProgramPanel::setPlaybackRateControlsEnabled(bool enabled) {
  for (QPushButton *button : playbackRateButtons_) {
    button->setEnabled(enabled);
  }
}

void ProgramPanel::setPlaybackRate(double rate) {
  if (!std::isfinite(rate) || rate <= 0.0) {
    return;
  }
  playbackRate_ = rate;
  for (QPushButton *button : playbackRateButtons_) {
    const bool selected =
        std::abs(button->property("playbackRate").toDouble() - rate) < 0.0001;
    button->setChecked(selected);
  }
  updateRemainingPresentation();
}

void ProgramPanel::updateEndModePresentation() {
  const QString value = endModeSettings_
      ? vtrpon::formatPlaylistItemEndMode(*endModeSettings_,
                                         currentPlayCount_).toUpper()
      : QString(QChar(0x2014));
  if (endModeLabel_->text() != value) {
    endModeLabel_->setText(value);
  }
  const QString accessibleName =
      vtrpon::uiText("program.end_mode.accessible").arg(value);
  if (endModeLabel_->accessibleName() != accessibleName) {
    endModeLabel_->setAccessibleName(accessibleName);
  }
}

void ProgramPanel::setItemFaderValue(int value) {
  if (manualFadeTarget_ == ManualFadeTarget::Item) {
    cancelManualFade();
  }
  itemAudioAutomationOverridden_ = false;
  itemFader_->setValue(value);
  itemNominalGain_ = itemFader_->linearGain();
}

void ProgramPanel::setItemFadeProgress(qreal progress) {
  if (itemAudioAutomationOverridden_) {
    return;
  }
  const qreal clampedProgress = std::clamp(progress, qreal{0.0}, qreal{1.0});
  itemFader_->setLinearGain(itemNominalGain_ * clampedProgress);
}

double ProgramPanel::itemGain() const {
  // VidDeck: ITEM MUTE silences the ON AIR item without moving its fader.
  return itemMuteButton_ && itemMuteButton_->isChecked() ? 0.0 : itemFader_->linearGain();
}
int ProgramPanel::itemDelayFrames() const { return itemDelaySpin_->value(); }

double ProgramPanel::masterGain() const { return masterFader_->linearGain(); }

bool ProgramPanel::onAirPlaying() const {
  return hasOnAirMedia_ && playButton_->property("active").toBool();
}
bool ProgramPanel::ftbActive() const { return ftbButton_->property("active").toBool(); }
bool ProgramPanel::itemMuted() const { return itemMuteButton_ && itemMuteButton_->isChecked(); }
int ProgramPanel::itemFaderValue() const { return itemFader_->value(); }
int ProgramPanel::masterFaderValue() const { return masterFader_->value(); }

bool ProgramPanel::masterFaderAtSilence() const {
  return masterFader_->value() == masterFader_->minimum();
}

void ProgramPanel::setPlaybackState(bool hasOnAirMedia, bool playing) {
  itemDelaySpin_->setEnabled(hasOnAirMedia);
  if (hasOnAirMedia_ != hasOnAirMedia ||
      playButton_->property("active").toBool() != (hasOnAirMedia && playing))
    qInfo() << "STATE PROGRAM playback hasMedia=" << hasOnAirMedia
            << "playing=" << playing;
  hasOnAirMedia_ = hasOnAirMedia;
  offAirButton_->setEnabled(hasOnAirMedia_);
  pauseButton_->setEnabled(hasOnAirMedia_);
  playButton_->setEnabled(hasOnAirMedia_);
  frameBackButton_->setEnabled(hasOnAirMedia_);
  frameForwardButton_->setEnabled(hasOnAirMedia_);
  updateRemainingPresentation();
  setButtonActive(offAirButton_, false);
  setButtonActive(pauseButton_, hasOnAirMedia && !playing);
  setButtonActive(playButton_, hasOnAirMedia && playing);
}

void ProgramPanel::triggerShortcutAction(ControllerOperations::Action action,
                                         const char *inputSource) {
  using A = ControllerOperations::Action;
  switch (action) {
  case A::ToggleFtb:
  case A::ToggleDsk:
  case A::OffAir:
  case A::MasterFadeIn:
  case A::MasterFadeOut:
  case A::ItemFadeIn:
  case A::ItemFadeOut:
    break;
  default: return;
  }
  (void)operations_->executeFrom(inputSource, action);
}

void ProgramPanel::setFtbButtonActive(bool active) {
  if (ftbButton_->property("active").toBool() != active)
    qInfo() << "STATE FTB active=" << active;
  setButtonActive(ftbButton_, active);
}

void ProgramPanel::setLibraryWidget(QWidget *widget) {
  if (!libraryHost_ || !widget) return;
  while (QLayoutItem *item = libraryHost_->takeAt(0)) delete item; // the placeholder stretch
  libraryHost_->addWidget(widget, 1);
  libraryWidget_ = widget;
  widget->setVisible(!multiView_);
}

void ProgramPanel::setDskSelectionAvailable(bool available) {
  dskSelectionAvailable_ = available;
  updateDskControls();
}

void ProgramPanel::setDskCueState(DskCueState state, const QString &fileName,
                                  const QString &detail) {
  dskCueState_ = state;
  dskFileName_ = fileName;
  dskDetail_ = detail;
  updateDskControls();
}

void ProgramPanel::setDskOn(bool on) {
  dskOn_ = on;
  if (!on) {
    dskPlaying_ = false;
  }
  updateDskControls();
}

void ProgramPanel::setDskPlaybackState(bool playing, bool enabled) {
  dskPlaying_ = playing;
  dskTransportEnabled_ = enabled;
  updateDskControls();
}

void ProgramPanel::setDskPendingOn(bool pending) {
  dskPendingOn_ = pending;
  updateDskControls();
}

void ProgramPanel::updateDskControls() {
  const bool loading = dskCueState_ == DskCueState::Loading;
  dskOnButton_->setEnabled(dskOn_ || loading || dskSelectionAvailable_);
  dskOnButton_->setChecked(dskOn_);
  dskOnButton_->setText(QStringLiteral("DSK"));
  dskPlayButton_->setVisible(dskOn_);
  dskPauseButton_->setVisible(dskOn_);
  dskPlayButton_->setEnabled(dskOn_ && dskTransportEnabled_);
  dskPauseButton_->setEnabled(dskOn_ && dskTransportEnabled_);
  setButtonActive(dskPlayButton_, dskOn_ && dskPlaying_);
  setButtonActive(dskPauseButton_, dskOn_ && !dskPlaying_);
  if (dskOn_) {
    dskOnButton_->setToolTip(vtrpon::uiText("program.dsk.off_tooltip"));
    dskOnButton_->setAccessibleName(
        vtrpon::uiText("program.dsk.on_accessible"));
    return;
  }
  if (loading) {
    if (dskPendingOn_) {
      dskOnButton_->setToolTip(
          vtrpon::uiText("program.dsk.queued_tooltip")
              .arg(dskFileName_));
      dskOnButton_->setAccessibleName(
          vtrpon::uiText("program.dsk.queued_accessible"));
    } else {
      dskOnButton_->setToolTip(
          vtrpon::uiText("program.dsk.preparing_tooltip")
              .arg(dskFileName_));
      dskOnButton_->setAccessibleName(
          vtrpon::uiText("program.dsk.preparing_accessible"));
    }
    return;
  }
  if (dskCueState_ == DskCueState::Error && !dskDetail_.isEmpty()) {
    dskOnButton_->setToolTip(
        vtrpon::uiText("program.dsk.error_tooltip").arg(dskDetail_));
    dskOnButton_->setAccessibleName(
        dskSelectionAvailable_
            ? vtrpon::uiText("program.dsk.retry_accessible")
                  .arg(dskDetail_)
            : vtrpon::uiText("program.dsk.select_accessible")
                  .arg(dskDetail_));
    return;
  }
  dskOnButton_->setToolTip(
      dskSelectionAvailable_
          ? vtrpon::uiText("program.dsk.send_tooltip")
          : vtrpon::uiText("program.dsk.select_tooltip"));
  dskOnButton_->setAccessibleName(
      dskSelectionAvailable_
          ? vtrpon::uiText("program.dsk.inactive_ready_accessible")
          : vtrpon::uiText("program.dsk.inactive_accessible"));
}

void ProgramPanel::setMuteAppearance(bool explicitlyMuted,
                                     bool effectivelyMuted) {
  muteButton_->setChecked(explicitlyMuted);
  muteButton_->setProperty("effectivelyMuted", effectivelyMuted);
  muteButton_->setProperty("explicitlyMuted", explicitlyMuted);
  repolish(muteButton_);
}

void ProgramPanel::setInputSignalAppearance(bool active, bool clipped) {
  inputSignalActive_ = active;
  inputSignalClipped_ = clipped;
  inputSignalIndicator_->setProperty("signalActive", active);
  inputSignalIndicator_->setProperty("signalClipped", clipped);
  repolish(inputSignalIndicator_);
  inputSignalIndicator_->setAccessibleDescription(
      clipped  ? vtrpon::uiText("audio.input.clipping")
      : active ? vtrpon::uiText("audio.input.detected")
               : vtrpon::uiText("audio.input.none"));
}

bool ProgramPanel::setItemMeter(double leftPeakDb, double rightPeakDb,
                                bool clipped, double leftRmsDb, double rightRmsDb) {
  return itemMeter_->setPeakLevelsDbfs(leftPeakDb, rightPeakDb, clipped,
                                       leftRmsDb, rightRmsDb);
}

bool ProgramPanel::setMasterMeter(double leftPeakDb, double rightPeakDb,
                                  bool clipped, double leftRmsDb, double rightRmsDb) {
  return masterMeter_->setPeakLevelsDbfs(leftPeakDb, rightPeakDb, clipped,
                                         leftRmsDb, rightRmsDb);
}

void ProgramPanel::setMomentaryLoudness(double itemLufs, double masterLufs) {
  itemMeter_->setMomentaryLoudness(itemLufs);
  masterMeter_->setMomentaryLoudness(masterLufs);
}

void ProgramPanel::resetAudioPresentation() {
  itemMeter_->resetToSilence();
  masterMeter_->resetToSilence();
  setInputSignalAppearance(false, false);
}

void ProgramPanel::setAudioChannelMode(bool multichannel) {
  if (channelMixerButton_)
    channelMixerButton_->setText(multichannel ? QStringLiteral("16CH") : QStringLiteral("2CH"));
}

void ProgramPanel::setVideoOutputMode(bool multi) {
  videoOutputMulti_ = multi;
  if (!videoOutputButton_ || !multiOutputButton_) return;
  // Audio Only projects: one "AUDIO" button, no MULTI. VidDeck 1.28: no
  // MULTI | SINGLE switch unless multi output is configured.
  multiOutputButton_->setVisible(videoOutputAvailable_ && videoOutputSwitchVisible_);
  videoOutputButton_->setVisible(!videoOutputAvailable_ || videoOutputSwitchVisible_);
  videoOutputButton_->setText(videoOutputAvailable_ ? QStringLiteral("SINGLE") : QStringLiteral("AUDIO"));
  videoOutputButton_->setChecked(!videoOutputAvailable_ || !multi);
  multiOutputButton_->setChecked(videoOutputAvailable_ && multi);
}

void ProgramPanel::setVideoOutputModeSwitchVisible(bool visible) {
  videoOutputSwitchVisible_ = visible;
  setVideoOutputMode(videoOutputMulti_);
}

void ProgramPanel::setVideoOutputAvailable(bool available) {
  videoOutputAvailable_ = available;
  if (!videoOutputButton_) return;
  videoOutputButton_->setEnabled(available);
  if (!available) videoOutputButton_->setToolTip(vtrpon::uiText("project.audio_only_note"));
  else videoOutputButton_->setToolTip(vtrpon::uiText("video_output.single_tooltip"));
  setVideoOutputMode(videoOutputMulti_);
}

void ProgramPanel::layoutQuadMonitor() {
  const QSize full = vtrpon::scaleSize(kProgramSurfaceWidth, kProgramSurfaceHeight);
  if (!multiView_) {
    monitorWindow_->setFixedSize(full);
    monitorWindow_->move(0, 0);
    for (QWidget *view : auxMonitors_) view->hide();
    quadLegend_->hide();
    return;
  }
  // VidDeck 1.34.2: no gap between the quadrants (every pixel is picture).
  const int gap = 0;
  const QSize half(full.width() / 2, full.height() / 2);
  monitorWindow_->setFixedSize(half);
  monitorWindow_->move(0, 0);
  auxMonitors_[0]->setGeometry(QRect(QPoint(half.width() + gap, 0), half));
  auxMonitors_[1]->setGeometry(QRect(QPoint(0, half.height() + gap), half));
  for (QWidget *view : auxMonitors_) view->show();
  quadLegend_->setGeometry(QRect(QPoint(half.width() + gap, half.height() + gap), half));
  quadLegend_->show();
  quadLegend_->raise();
}

void ProgramPanel::setOut1OnAir(bool onAir) {
  out1OnAir_ = onAir;
}

void ProgramPanel::setMultiView(bool on) {
  if (multiView_ == on) return;
  multiView_ = on;
  layoutQuadMonitor();
  // Hidden in the multi-output view: playback speed, Filler Content (with
  // its TAKE) and the CLIP fader column.
  if (playbackRatePanel_) playbackRatePanel_->setVisible(!on);
  if (libraryWidget_) libraryWidget_->setVisible(!on);
  for (QWidget *widget : itemColumnWidgets_) widget->setVisible(!on);
  if (audioStrip_) {
    const int width = on ? vtrpon::scalePx(kAudioStripWidth / 2 + 6) : vtrpon::scalePx(kAudioStripWidth);
    audioStrip_->setFixedWidth(width);
    if (ftbPanel_) ftbPanel_->setFixedWidth(width);
  }
  for (QWidget *panel : auxTimerPanels_) if (panel) panel->setVisible(on);
  if (out1TimerTag_) out1TimerTag_->setVisible(on);
  for (int deck = 0; deck < 2; ++deck) updateAuxTimer(deck);
  update();
}

void ProgramPanel::setAuxPreview(int deck, const QImage &frame, bool onAir) {
  if (deck < 0 || deck > 1 || !multiView_) return;
  static_cast<AuxMonitorView *>(auxMonitors_[size_t(deck)])->setFrame(frame, onAir);
}

void ProgramPanel::setAuxFtbCoverage(double coverage) {
  for (QWidget *view : auxMonitors_)
    if (view) static_cast<AuxMonitorView *>(view)->setCoverage(std::clamp(coverage, 0.0, 1.0));
}

void ProgramPanel::setAuxTimer(int deck, const AuxTimerState &state) {
  if (deck < 0 || deck > 1) return;
  if (auxTimers_[size_t(deck)] == state) return;
  auxTimers_[size_t(deck)] = state;
  updateAuxTimer(deck);
}

void ProgramPanel::updateAuxTimer(int deck) {
  QLabel *value = auxTimerValues_[size_t(deck)];
  if (!value) return;
  const AuxTimerState &state = auxTimers_[size_t(deck)];
  // VidDeck 1.33.0: no file name over the OUT 2 / OUT 3 views (the counters
  // below show it).
  // VidDeck 1.32.0: the source timecode of the file, like OUT 1.
  if (auxTimecodePaths_[size_t(deck)] != state.filePath) {
    auxTimecodePaths_[size_t(deck)] = state.filePath;
    auxTimecodes_[size_t(deck)] = {};
    const QString path = state.filePath;
    vtrpon::requestSourceTimecode(path, this, [this, deck, path](const vtrpon::SourceTimecodeInfo &info) {
      if (auxTimecodePaths_[size_t(deck)] != path) return;
      auxTimecodes_[size_t(deck)] = info;
      updateAuxTimer(deck);
    });
  }
  QString clip = !state.enabled ? vtrpon::uiText("multi_output.timer.off")
                 : state.fault ? vtrpon::uiText("program.error.file_label").arg(state.clip)
                 : state.present ? state.clip : vtrpon::uiText("multi_output.timer.black");
  if (state.solo) clip = QStringLiteral("SOLO  ") + clip;
  QLabel *clipLabel = auxTimerClips_[size_t(deck)];
  clipLabel->setText(clip);
  clipLabel->setToolTip(state.fault ? state.faultDetail : QString());
  if (clipLabel->property("fault").toBool() != state.fault) {
    clipLabel->setProperty("fault", state.fault);
    repolish(clipLabel);
  }
  QString text = QStringLiteral("--:--:--.--");
  double progress = 0.0;
  bool alert = false;
  const vtrpon::SourceTimecodeInfo &timecode = auxTimecodes_[size_t(deck)];
  if (state.present && timeMode_ == vtrpon::DeckTimeMode::SourceTimecode && state.mediaPositionMs >= 0) {
    // Same as OUT 1: the file's timecode at the shown frame.
    text = vtrpon::formatSourceTimecode(state.mediaPositionMs, timecode, true);
    alert = state.showTime && state.positionMs >= 0 && state.mediaPositionMs > state.showTime->endMs;
    if (state.durationMs > 0 && state.positionMs >= 0)
      progress = double(std::clamp<qint64>(state.positionMs, 0, state.durationMs)) / double(state.durationMs);
  } else if (state.present && state.durationMs > 0 && state.positionMs < 0) {
    // VidDeck 1.25: before the clip starts in its row (ShowTime style).
    text = QStringLiteral("-") + (timeMode_ == vtrpon::DeckTimeMode::Remaining
        ? formatRemainingTime(-state.positionMs)
        : vtrpon::formatSourceTimecode(-state.positionMs, vtrpon::SourceTimecodeInfo{}, false));
  } else if (state.present && state.durationMs > 0 && state.positionMs >= 0) {
    const qint64 position = std::clamp<qint64>(state.positionMs, 0, state.durationMs);
    progress = double(position) / double(state.durationMs);
    const bool remaining = timeMode_ == vtrpon::DeckTimeMode::Remaining;
    if (state.showTime && state.mediaPositionMs >= 0) {
      // VidDeck 1.32.0: ShowTime like OUT 1: minus before Start, plus (red)
      // after End.
      const auto count = vtrpon::showTimeCount(state.mediaPositionMs, state.showTime->startMs,
                                               state.showTime->endMs, remaining);
      text = (count.beforeStart ? QStringLiteral("-")
              : count.pastEnd && remaining ? QStringLiteral("+") : QString())
             + (remaining ? formatRemainingTime(count.valueMs)
                          : vtrpon::formatSourceTimecode(count.valueMs, timecode, false));
      alert = count.pastEnd || (remaining && !count.beforeStart && count.valueMs > 0
                                && count.valueMs <= kRemainingAlertThresholdMs);
    } else if (remaining) {
      const qint64 left = state.durationMs - position;
      text = formatRemainingTime(left);
      // Red in the last 5 seconds, like OUT 1.
      alert = left > 0 && left <= kRemainingAlertThresholdMs;
    } else {
      text = vtrpon::formatSourceTimecode(position, timecode, false);
    }
  }
  if (value->text() != text) value->setText(text);
  const QString accessible = vtrpon::uiText("program.remaining.accessible").arg(text);
  if (value->accessibleName() != accessible) value->setAccessibleName(accessible);
  if (value->property("endingSoon").toBool() != alert) {
    value->setProperty("endingSoon", alert);
    repolish(value);
  }
  value->setEnabled(state.present);
  for (QPushButton *step : auxTimerPanels_[size_t(deck)]->findChildren<QPushButton *>())
    step->setEnabled(state.present);
  QWidget *bar = auxTimerBars_[size_t(deck)];
  bar->setProperty("progress", progress);
  bar->update();
}
