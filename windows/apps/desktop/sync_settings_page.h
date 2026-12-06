#pragma once

// Settings > Redundancy (primary / secondary PC). Changes take effect with
// Apply, which restarts the sync link; the feature stays off until enabled.

#include "sync_settings.h"

#include <QWidget>
#include <functional>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

class SyncSettingsPage final : public QWidget {
  Q_OBJECT
public:
  explicit SyncSettingsPage(QWidget *parent = nullptr);
  void reload();
  // Live status line from the running coordinator (optional).
  void setStatusProvider(std::function<QString()> provider);

signals:
  void settingsApplied();

protected:
  void changeEvent(QEvent *event) override;

private:
  void retranslate();
  void apply();
  void updateEnabledState();
  void updateFingerprint();

  QLabel *title_ = nullptr;
  QLabel *description_ = nullptr;
  QFormLayout *form_ = nullptr;
  QCheckBox *enabled_ = nullptr;
  QComboBox *role_ = nullptr;
  QLineEdit *peerHost_ = nullptr;
  QSpinBox *port_ = nullptr;
  QLineEdit *passphrase_ = nullptr;
  QPushButton *setPassphrase_ = nullptr;
  QLabel *fingerprint_ = nullptr;
  QLineEdit *syncRoot_ = nullptr;
  QPushButton *browseRoot_ = nullptr;
  QCheckBox *autoSwitcher_ = nullptr;
  QSpinBox *primaryInput_ = nullptr;
  QSpinBox *secondaryInput_ = nullptr;
  QSpinBox *rate_ = nullptr;
  QCheckBox *duringOnAir_ = nullptr;
  QPushButton *apply_ = nullptr;
  QLabel *status_ = nullptr;
  QLabel *liveStatus_ = nullptr;
  QList<QLabel *> fieldLabels_;
  std::function<QString()> statusProvider_;
};
