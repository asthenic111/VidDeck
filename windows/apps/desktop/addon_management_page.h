#pragma once

#include <QWidget>
#include <array>

class QLabel;
class QPushButton;
class QShowEvent;
namespace vtrpon::addons { struct Package; }
namespace vtrpon { class AddonRuntimeStatusWidget; }

class AddonManagementPage final : public QWidget {
  Q_OBJECT
public:
  explicit AddonManagementPage(QWidget *parent = nullptr);
  void reload();
  void retranslate();

signals:
  void restartRequested();

private slots:
  void promptRestart();

protected:
  void changeEvent(QEvent *event) override;
  void showEvent(QShowEvent *event) override;

private:
  struct Row {
    QString id;
    QLabel *title = nullptr;
    QLabel *description = nullptr;
    QLabel *status = nullptr;
    vtrpon::AddonRuntimeStatusWidget *runtime = nullptr;
    QPushButton *install = nullptr;
    QPushButton *uninstall = nullptr;
    // VidDeck: the package included with this installation (addon-packages).
    QString availableVersion;
    QString bundledPath;
    QString sha256;
  };
  void scanBundled();
  void installBundled(int index);
  bool reviewAndQueue(const QString &path, const QString &expectedId,
                      const QString &expectedVersion, const QString &expectedSha256,
                      QString *error);
  bool confirmAgreement(const vtrpon::addons::Package &package);
  void setMessage(const QString &text);

  std::array<Row, 1> rows_{}; // VidDeck 1.29: NDI only (ATEM, DeckLink removed)
  QLabel *title_ = nullptr;
  QLabel *description_ = nullptr;
  QLabel *catalogStatus_ = nullptr;
  QLabel *message_ = nullptr;
  QPushButton *refreshButton_ = nullptr;
  QPushButton *localButton_ = nullptr;
  bool busy_ = false;
  bool catalogBusy_ = false;
  bool catalogRequested_ = false;
};
