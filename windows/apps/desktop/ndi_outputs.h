#pragma once
// VidDeck 1.39.0: NDI output destinations (sender names) are managed in
// one list (Settings > NDI). Each video source - ON AIR (OUT 1), Preview
// Output, OUT 2, OUT 3 - picks one of them, or none. One destination
// serves at most one source.
#include <QComboBox>
#include <QList>
#include <QObject>
#include <QString>

#include <array>

namespace vtrpon {

enum class NdiSource : int { OnAir = 0, Preview = 1, Out2 = 2, Out3 = 3 };
inline constexpr int kNdiSourceCount = 4;

struct NdiOutputEntry {
  QString id;    // stable (assignments refer to it)
  QString name;  // NDI source name
  bool operator==(const NdiOutputEntry &) const = default;
};

struct NdiOutputsConfig {
  QList<NdiOutputEntry> entries;
  std::array<QString, kNdiSourceCount> assigned;  // entry id per source, empty = none
  // VidDeck 1.39.4: "Enable NDI output" (Settings > NDI). Off: nothing is
  // sent over NDI; the list and the assignments are kept for later.
  bool enabled = true;
  bool operator==(const NdiOutputsConfig &) const = default;

  const NdiOutputEntry *entry(const QString &id) const;
  // The NDI name the source sends as, or empty when it sends nothing.
  QString assignedName(NdiSource source) const;
  // assignedName() while NDI output is enabled, else empty.
  QString sendingName(NdiSource source) const;
  // Gives the entry to the source; another source using it lets go.
  void assign(NdiSource source, const QString &id);
  QString addEntry(const QString &name);  // returns the new id
  void removeEntry(const QString &id);     // its source lets go too
};

// The first read builds the list from the names of 1.38 and earlier (OUT 1
// NDI, Preview Output NDI, OUT 2 / OUT 3 NDI) and keeps what was on.
NdiOutputsConfig savedNdiOutputs();
void saveNdiOutputs(const NdiOutputsConfig &config);
// A unique name: `base`, or `base 2`, `base 3`... among the entries.
QString uniqueNdiOutputName(const NdiOutputsConfig &config, const QString &base);
// Settings import / reset write ON AIR's 1.38 keys; the list follows them.
void reconcileNdiOnAirWithSettings();

// Tells the outputs (and open settings pages) that the list or an
// assignment changed.
class NdiOutputsNotifier final : public QObject {
  Q_OBJECT
public:
  static NdiOutputsNotifier *instance();

signals:
  void changed();

private:
  NdiOutputsNotifier() = default;
};

// One source's NDI destination: "None" or an entry of the list. Choosing
// an entry another source uses moves it here. Every open combo follows a
// change made anywhere (Settings > NDI, Multi-Output, Preview Output).
class NdiDestinationCombo final : public QComboBox {
public:
  NdiDestinationCombo(NdiSource source, QWidget *parent = nullptr);
  void reload();

protected:
  // VidDeck 1.39.1: scrolling the page over the combo must not change an
  // output's destination; the wheel works only after clicking it.
  void wheelEvent(QWheelEvent *event) override;

private:
  NdiSource source_;
  bool loading_ = false;
};

QString ndiSourceLabel(NdiSource source);

} // namespace vtrpon
