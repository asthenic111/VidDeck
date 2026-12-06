#include "audio_fader_widget.h"
#include "audio_fader_scale.h"

#include "controller_scaling.h"
#include "skins/controller_skin.h"
#include "language_text.h"

#include <QEvent>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QFontMetrics>
#include <QPainter>
#include <QPaintEvent>
#include <QSizePolicy>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kSilenceValue = vtrpon::audioFaderScale::silence;
constexpr int kUnityValue = 0;
constexpr int kMaximumValue = vtrpon::audioFaderScale::maximum;
constexpr int kTenthsPerDb = 10;
constexpr int kUnityDetentEnterPx = 2;
constexpr int kUnityDetentExitPx = 4;

QString valueText(int value)
{
    if (value == kSilenceValue) {
        return QString(QChar(0x2212)) + QChar(0x221e);
    }

    const double db = static_cast<double>(value) / kTenthsPerDb;
    return QStringLiteral("%1%2")
        .arg(value >= 0 ? QStringLiteral("+") : QString())
        .arg(db, 0, 'f', 2);
}

} // namespace

AudioFaderWidget::AudioFaderWidget(QWidget *parent)
    : AudioFaderWidget(Role::Master, parent)
{
}

AudioFaderWidget::AudioFaderWidget(Role role, QWidget *parent)
    : QSlider(Qt::Vertical, parent)
    , role_(role)
{
    setRange(kSilenceValue, kMaximumValue);
    setValue(kUnityValue);
    setSingleStep(10);
    setPageStep(50);
    setTracking(true);
    setFixedWidth(vtrpon::scalePx(61));
    setMinimumHeight(vtrpon::scalePx(250));
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    setFocusPolicy(Qt::StrongFocus);
    QObject::connect(this, &QSlider::valueChanged, this, [this] {
        updateValueDescription();
    });
    connect(this, &QSlider::actionTriggered, this, [this](int) {
        requestUserValue(sliderPosition());
        // The action is about to commit sliderPosition. If rejected, restore
        // it to the unchanged value instead of letting QSlider bypass guards.
        setSliderPosition(value());
    });
    retranslateUi();
}

void AudioFaderWidget::setUserValueHandler(std::function<void(int)> handler)
{
    userValueHandler_ = std::move(handler);
}

void AudioFaderWidget::requestUserValue(int requestedValue)
{
    if (userValueHandler_) userValueHandler_(requestedValue);
    else setValue(requestedValue);
}

void AudioFaderWidget::keyPressEvent(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Up:
    case Qt::Key_Down:
        event->accept();
        return;
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
        // Reserved for Controller shortcuts, never volume changes.
        event->ignore();
        return;
    default:
        QSlider::keyPressEvent(event);
        return;
    }
}

void AudioFaderWidget::wheelEvent(QWheelEvent *event)
{
    event->accept();
}

void AudioFaderWidget::changeEvent(QEvent *event)
{
    QSlider::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        retranslateUi();
    }
}

void AudioFaderWidget::retranslateUi()
{
    const char *nameId = role_ == Role::NominalItem
        ? "audio_fader.nominal_name"
        : role_ == Role::Item ? "audio_fader.item_name"
                              : "audio_fader.master_name";
    setAccessibleName(vtrpon::uiText(nameId));
    updateValueDescription();
}

double AudioFaderWidget::linearGain() const
{
    if (value() == kSilenceValue) {
        return 0.0;
    }
    return std::pow(10.0, static_cast<double>(value()) / (20.0 * kTenthsPerDb));
}

void AudioFaderWidget::setLinearGain(double gain)
{
    int displayValue = kSilenceValue;
    if (std::isfinite(gain) && gain > 0.0) {
        displayValue = static_cast<int>(std::lround(
            20.0 * kTenthsPerDb * std::log10(gain)));
    }

    setValue(std::clamp(displayValue, minimum(), maximum()));
}

void AudioFaderWidget::setExtendedTopRange(bool extended)
{
    if (extendedTopRange_ == extended) {
        return;
    }
    extendedTopRange_ = extended;
    update();
}

void AudioFaderWidget::paintEvent(QPaintEvent *)
{
    paintFlat();
}

// VidDeck Flat: a thin rail with a pointer handle, quiet scale and a flat
// value box, in the spirit of software mixers. The grab area (faderCapRect)
// is unchanged, so dragging behaves exactly as before.
void AudioFaderWidget::paintFlat()
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool masterFader = role_ == Role::Master;
    const bool blueCap = property("blueFaderCap").toBool();
    const QColor accent = blueCap ? QColor(QStringLiteral("#5AA9E6"))
        : masterFader ? QColor(QStringLiteral("#E0A43A"))
                      : QColor(QStringLiteral("#2BD1BE"));

    const QRect track = trackRect();
    const int x = track.center().x();
    // Rail: dim above the fader position, accent-tinted below it.
    const int handleY = yForValue(value());
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(QStringLiteral("#2C3038")));
    painter.drawRoundedRect(QRectF(x - vtrpon::scalePx(1.5), track.top(),
                                   vtrpon::scalePx(3), track.height()),
                            vtrpon::scalePx(1.5), vtrpon::scalePx(1.5));
    QColor filled = accent;
    filled.setAlpha(110);
    painter.setBrush(filled);
    painter.drawRoundedRect(QRectF(x - vtrpon::scalePx(1.5), handleY,
                                   vtrpon::scalePx(3), track.bottom() - handleY + 1),
                            vtrpon::scalePx(1.5), vtrpon::scalePx(1.5));

    struct ScaleMark { int value; const char *label; bool unity; };
    const ScaleMark marks[] = {
        {60, "+6", false}, {0, "0", true}, {-60, "-6", false},
        {-120, "-12", false}, {-200, "-20", false}, {-300, "-30", false},
        {-400, "-40", false}, {kSilenceValue, nullptr, false},
    };
    QFont scaleFont = painter.font();
    scaleFont.setPixelSize(vtrpon::scalePx(11)); // VidDeck: larger figures
    painter.setFont(scaleFont);
    const int scaleLabelWidth = QFontMetrics(scaleFont).horizontalAdvance(QString(QChar(0x2212)) + QStringLiteral("40"));
    for (const ScaleMark &mark : marks) {
        const int y = yForValue(mark.value);
        painter.setPen(QPen(QColor(mark.unity ? QStringLiteral("#C4C6D0")
                                              : QStringLiteral("#5F636D")),
                            vtrpon::uiScale()));
        // VidDeck: ticks and figures a little further right of the knob.
        // Figures end at the widget's right edge; ticks sit before them.
        const int labelLeft = width() - scaleLabelWidth - vtrpon::scalePx(1);
        painter.drawLine(QPointF(labelLeft - vtrpon::scalePx(mark.unity ? 9 : 6), y),
                         QPointF(labelLeft - vtrpon::scalePx(3), y));
        painter.setPen(QColor(mark.unity ? QStringLiteral("#E3E2E8")
                                         : QStringLiteral("#8E9099")));
        // Right-aligned to the two-digit labels (-12, -40) so the digits
        // line up in a column.
        const QRect labelRect(labelLeft, y - vtrpon::scalePx(9),
                              scaleLabelWidth, vtrpon::scalePx(18));
        if (mark.value == kSilenceValue) {
            // The infinity sign is drawn small by the font; enlarge it to
            // the height of the digits.
            QFont infinityFont = scaleFont;
            infinityFont.setPixelSize(qRound(scaleFont.pixelSize() * 1.5));
            painter.setFont(infinityFont);
            painter.drawText(labelRect, Qt::AlignRight | Qt::AlignVCenter,
                             QString(QChar(0x221e)));
            painter.setFont(scaleFont);
        } else {
            // A real minus sign (U+2212) is as wide and high as "+" and the
            // digits, unlike the short hyphen.
            QString label = QString::fromLatin1(mark.label);
            label.replace(QLatin1Char('-'), QChar(0x2212));
            painter.drawText(labelRect, Qt::AlignRight | Qt::AlignVCenter, label);
        }
    }

    // VidDeck: a plain rectangle knob centred on the rail.
    const qreal half = vtrpon::scalePx(9);
    painter.setPen(Qt::NoPen);
    painter.setBrush(accent);
    painter.drawRect(QRectF(x - half, handleY - vtrpon::scalePx(5),
                            2 * half, vtrpon::scalePx(10)));
    if (hasFocus()) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(QStringLiteral("#2BD1BE")), vtrpon::scalePx(1)));
        painter.drawRoundedRect(QRectF(x - half - vtrpon::scalePx(4),
                                       handleY - vtrpon::scalePx(9),
                                       2 * half + vtrpon::scalePx(7),
                                       vtrpon::scalePx(18)),
                                vtrpon::scalePx(3), vtrpon::scalePx(3));
    }

    // Value box.
    const int readoutWidth = vtrpon::scalePx(44);
    const QRect readout(track.center().x() - readoutWidth / 2,
                        height() - vtrpon::scalePx(31),
                        readoutWidth, vtrpon::scalePx(22));
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(QStringLiteral("#0E1013")));
    painter.drawRoundedRect(readout, vtrpon::scalePx(2), vtrpon::scalePx(2));
    QFont readoutFont = painter.font();
    readoutFont.setPixelSize(vtrpon::scalePx(10));
    readoutFont.setBold(true);
    painter.setFont(readoutFont);
    painter.setPen(value() == kUnityValue ? QColor(QStringLiteral("#E3E2E8"))
                                          : accent.lighter(115));
    painter.drawText(readout, Qt::AlignCenter, valueText(value()));
}

void AudioFaderWidget::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QSlider::mousePressEvent(event);
        return;
    }

    setFocus(Qt::MouseFocusReason);
    const QRect cap = faderCapRect();
    dragging_ = true;
    unityDetentLatched_ = value() == kUnityValue;
    dragOffsetY_ = cap.contains(event->position().toPoint())
        ? event->position().toPoint().y() - cap.center().y()
        : 0;
    if (!cap.contains(event->position().toPoint())) {
        setValueFromY(event->position().toPoint().y());
    }
    event->accept();
}

void AudioFaderWidget::mouseMoveEvent(QMouseEvent *event)
{
    if (!dragging_) {
        QSlider::mouseMoveEvent(event);
        return;
    }
    setValueFromY(event->position().toPoint().y() - dragOffsetY_);
    event->accept();
}

void AudioFaderWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && dragging_) {
        dragging_ = false;
        unityDetentLatched_ = false;
        event->accept();
        return;
    }
    QSlider::mouseReleaseEvent(event);
}

void AudioFaderWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        dragging_ = false;
        unityDetentLatched_ = true;
        requestUserValue(kUnityValue);
        event->accept();
        return;
    }
    QSlider::mouseDoubleClickEvent(event);
}

QRect AudioFaderWidget::trackRect() const
{
    const int trackWidth = vtrpon::scalePx(5);
    const int trackTop = vtrpon::scalePx(extendedTopRange_ ? 22 : 43);
    const int trackBottom = (std::max)(
        trackTop + 1, height() - vtrpon::scalePx(55));
    const int trackCenterX = vtrpon::scalePx(22);
    return QRect(trackCenterX - trackWidth / 2, trackTop,
                 trackWidth, trackBottom - trackTop + 1);
}

QRect AudioFaderWidget::faderCapRect() const
{
    const int capWidth = vtrpon::scalePx(20);
    const int capHeight = vtrpon::scalePx(34);
    const int centerX = trackRect().center().x();
    return QRect(centerX - capWidth / 2,
                 yForValue(value()) - capHeight / 2,
                 capWidth, capHeight);
}

int AudioFaderWidget::yForValue(int sliderValue) const
{
    const QRect track = trackRect();
    const int travel = (std::max)(1, track.height() - 1);
    const double travelFromBottom = vtrpon::audioFaderScale::positionForValue(sliderValue);
    return track.bottom() - static_cast<int>(std::lround(
        std::clamp(travelFromBottom, 0.0, 1.0) * travel));
}

void AudioFaderWidget::setValueFromY(int y)
{
    const QRect track = trackRect();
    const int travel = (std::max)(1, track.height() - 1);
    const int boundedY = std::clamp(y, track.top(), track.bottom());
    const int unityY = yForValue(kUnityValue);
    const int unityDistance = std::abs(boundedY - unityY);
    if (unityDetentLatched_) {
        if (unityDistance <= vtrpon::scalePx(kUnityDetentExitPx)) {
            requestUserValue(kUnityValue);
            return;
        }
        unityDetentLatched_ = false;
    }
    if (unityDistance <= vtrpon::scalePx(kUnityDetentEnterPx)) {
        unityDetentLatched_ = true;
        requestUserValue(kUnityValue);
        return;
    }

    const double travelFromBottom = std::clamp(
        static_cast<double>(track.bottom() - boundedY) / travel, 0.0, 1.0);
    const int sliderValue = vtrpon::audioFaderScale::valueForPosition(travelFromBottom);
    requestUserValue(std::clamp(sliderValue, minimum(), maximum()));
}

void AudioFaderWidget::updateValueDescription()
{
    if (role_ == Role::NominalItem) {
        setAccessibleDescription(vtrpon::uiText("audio_fader.nominal_description")
                                     .arg(valueText(value())));
        setToolTip(vtrpon::uiText("audio_fader.nominal_tooltip")
                       .arg(valueText(value())));
    } else if (role_ == Role::Item) {
        setAccessibleDescription(vtrpon::uiText("audio_fader.item_description")
                                     .arg(valueText(value())));
        setToolTip(vtrpon::uiText("audio_fader.item_tooltip")
                       .arg(valueText(value())));
    } else {
        setAccessibleDescription(vtrpon::uiText("audio_fader.master_description")
                                     .arg(valueText(value())));
        setToolTip(vtrpon::uiText("audio_fader.master_tooltip")
                       .arg(valueText(value())));
    }
    update();
}
