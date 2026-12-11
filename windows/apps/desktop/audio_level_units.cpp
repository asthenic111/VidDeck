#include "audio_level_units.h"

#include "controller_settings.h"

#include <algorithm>

namespace vtrpon {
namespace {

constexpr auto kUnitKey = "audio/meterUnit";
constexpr auto kAlignmentKey = "audio/meterAlignment";
constexpr auto kSplKey = "audio/meterSplAtAlignment";
// dBV = dBu - 20 log10(1 V / 0.7746 V)
constexpr double kDbuToDbv = 2.218;

} // namespace

double LevelDisplaySettings::alignmentDbfs() const {
  return alignment == LevelAlignment::Ebu18 ? -18.0 : -20.0;
}

double LevelDisplaySettings::alignmentDbu() const {
  return alignment == LevelAlignment::Ebu18 ? 0.0 : 4.0;
}

double LevelDisplaySettings::loudnessTarget() const {
  return alignment == LevelAlignment::Ebu18 ? -23.0 : -24.0;
}

double LevelDisplaySettings::permittedMaximumDbfs() const {
  // EBU R68 permitted maximum -9 dBFS; SMPTE/ARIB alignment +10 dB = -10 dBFS.
  return alignment == LevelAlignment::Ebu18 ? -9.0 : -10.0;
}

double LevelDisplaySettings::fromDbfs(double dbfs) const {
  const double relative = dbfs - alignmentDbfs();
  switch (unit) {
  case LevelUnit::Dbfs:
  case LevelUnit::Lufs:
    return dbfs;
  case LevelUnit::Dbu:
  case LevelUnit::Dbm:  // 600 ohm reference: same figure as dBu
    return relative + alignmentDbu();
  case LevelUnit::Dbv:
    return relative + alignmentDbu() - kDbuToDbv;
  case LevelUnit::DbSpl:
    return relative + splAtAlignment;
  case LevelUnit::Vu:
    return relative;  // 0 VU = the alignment level
  }
  return dbfs;
}

QString LevelDisplaySettings::unitLabel() const {
  return levelUnitName(unit, alignment);
}

QString levelUnitName(LevelUnit unit, LevelAlignment alignment) {
  switch (unit) {
  case LevelUnit::Dbfs: return QStringLiteral("dBFS");
  case LevelUnit::Dbu: return QStringLiteral("dBu");
  case LevelUnit::Dbv: return QStringLiteral("dBV");
  case LevelUnit::Dbm: return QStringLiteral("dBm");
  case LevelUnit::DbSpl: return QStringLiteral("dB SPL");
  case LevelUnit::Lufs:
    // Same measurement; ITU/ATSC/ARIB say LKFS, EBU says LUFS.
    return alignment == LevelAlignment::Ebu18 ? QStringLiteral("LUFS")
                                              : QStringLiteral("LKFS");
  case LevelUnit::Vu: return QStringLiteral("VU");
  }
  return QStringLiteral("dBFS");
}

LevelDisplaySettings savedLevelDisplaySettings() {
  const auto settings = makeControllerSettings();
  LevelDisplaySettings result;
  const int unit = settings.value(QString::fromLatin1(kUnitKey), 0).toInt();
  result.unit = static_cast<LevelUnit>(std::clamp(unit, 0, int(LevelUnit::Vu)));
  const int alignment = settings.value(QString::fromLatin1(kAlignmentKey), 0).toInt();
  result.alignment = static_cast<LevelAlignment>(std::clamp(alignment, 0, 1));
  result.splAtAlignment = std::clamp(
      settings.value(QString::fromLatin1(kSplKey), 85.0).toDouble(), 40.0, 130.0);
  return result;
}

bool saveLevelDisplaySettings(const LevelDisplaySettings &value) {
  auto settings = makeControllerSettings();
  settings.setValue(QString::fromLatin1(kUnitKey), int(value.unit));
  settings.setValue(QString::fromLatin1(kAlignmentKey), int(value.alignment));
  settings.setValue(QString::fromLatin1(kSplKey), value.splAtAlignment);
  settings.sync();
  const bool ok = settings.status() == QSettings::NoError;
  LevelDisplayNotifier::instance()->reload();
  return ok;
}

LevelDisplayNotifier::LevelDisplayNotifier()
    : settings_(savedLevelDisplaySettings()) {}

LevelDisplayNotifier *LevelDisplayNotifier::instance() {
  static auto *notifier = new LevelDisplayNotifier;
  return notifier;
}

void LevelDisplayNotifier::reload() {
  settings_ = savedLevelDisplaySettings();
  emit changed();
}

} // namespace vtrpon
