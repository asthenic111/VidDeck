#pragma once

// VidDeck 1.15: Settings > CONTROL & INTEGRATION > Stream Deck.
// The key grid shows the real rendered key images, so it doubles as a
// virtual Stream Deck when no device is connected.

#include "streamdeck_protocol.h"

#include <QJsonObject>
#include <QList>
#include <QPointer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSpinBox;
class QTimer;
class QToolButton;

namespace vtrpon {
class StreamDeckController;

class StreamDeckSettingsPage final : public QWidget {
  Q_OBJECT
public:
  explicit StreamDeckSettingsPage(QWidget *parent = nullptr);
  void setController(StreamDeckController *controller);
  void reload();
  streamDeck::ModelKind currentModel() const;
  int currentPage() const;
  QJsonObject pendingConfiguration() const { return config_; }

signals:
  void saved();

protected:
  void changeEvent(QEvent *event) override;
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;

private:
  void retranslate();
  void updateStatus();
  void rebuildModel();
  void rebuildPages();
  void refreshPreview();
  void selectKey(int key);
  void updateActionCombo();
  void setPending();
  void save();
  QJsonObject currentLayout() const;
  void setCurrentLayout(const QJsonObject &layout);

  QPointer<StreamDeckController> controller_;
  QJsonObject config_;
  int selectedKey_ = 0;
  bool updating_ = false;
  bool elgatoRunning_ = false;
  QTimer *previewTimer_;
  QLabel *title_, *description_, *status_, *warning_, *brightnessLabel_, *modelLabel_,
      *pageLabel_, *keyLabel_, *dialsLabel_, *help_, *saveStatus_, *screenPreview_;
  QCheckBox *enabled_;
  QSpinBox *brightness_;
  QComboBox *model_, *page_, *action_;
  QPushButton *addPage_, *removePage_, *reset_, *save_;
  QWidget *gridHost_, *dialsHost_;
  QGridLayout *grid_;
  QList<QToolButton *> keys_;
  QList<QComboBox *> dials_;
  QList<QLabel *> dialLabels_;
};
} // namespace vtrpon
