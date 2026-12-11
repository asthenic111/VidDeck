#pragma once

#include <QObject>
#include <QString>

namespace vtrpon {

// VidDeck: level display units for meters and level readouts. Internally all
// meter levels are dBFS (sample peak); the other dB units are derived from the
// alignment reference. LUFS/LKFS is a loudness measurement (ITU-R BS.1770),
// not a conversion, and is fed separately.
// VidDeck 1.36.11: Vu = VU meter ballistics (IEC 60268-17: about 300 ms to
// 99 %, ~1 % overshoot) on the RMS level; 0 VU = the alignment level. Added
// last so saved settings keep their numbers.
enum class LevelUnit : int { Dbfs = 0, Dbu, Dbv, Dbm, DbSpl, Lufs, Vu };

// Alignment: which digital level equals the analogue reference.
//   Smpte20: -20 dBFS = +4 dBu (SMPTE RP 155, ARIB TR-B32 / Japan), -24 LKFS
//   Ebu18:   -18 dBFS =  0 dBu (EBU R68), -23 LUFS (EBU R128)
enum class LevelAlignment : int { Smpte20 = 0, Ebu18 };

struct LevelDisplaySettings {
  LevelUnit unit = LevelUnit::Dbfs;
  LevelAlignment alignment = LevelAlignment::Smpte20;
  // Sound pressure produced by the alignment level (SMPTE RP 200: 85 dB SPL).
  double splAtAlignment = 85.0;

  double alignmentDbfs() const;
  double alignmentDbu() const;
  double loudnessTarget() const;
  // Highest normal programme peak; meters turn red above it.
  double permittedMaximumDbfs() const;
  // dBFS (sample peak) to the selected dB unit. Not valid for Lufs.
  double fromDbfs(double dbfs) const;
  QString unitLabel() const;
};

LevelDisplaySettings savedLevelDisplaySettings();
bool saveLevelDisplaySettings(const LevelDisplaySettings &settings);
QString levelUnitName(LevelUnit unit, LevelAlignment alignment);

// Emits changed() after saveLevelDisplaySettings() so meters repaint.
class LevelDisplayNotifier final : public QObject {
  Q_OBJECT
public:
  static LevelDisplayNotifier *instance();
  const LevelDisplaySettings &settings() const { return settings_; }
  void reload();

signals:
  void changed();

private:
  LevelDisplayNotifier();
  LevelDisplaySettings settings_;
};

} // namespace vtrpon
