#include "switcher_check_window.h"
#include "switcher_control.h"
#include "language_manager.h"
#include "language_text.h"
#include "background_io_queue.h"
#include <QComboBox>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>
#include <array>

namespace vtrpon {
namespace {
class SwitcherCheckWindow final : public QWidget {
public:
  SwitcherCheckWindow(SwitcherController *controller, UiLanguageManager *language, QWidget *parent)
      : QWidget(parent, Qt::Window), controller_(controller), fileIo_(new BackgroundIoQueue(this)) {
    setObjectName("switcherCheckWindow");
    QFont readableFont = font(); readableFont.setPointSizeF(qMax(12.0, readableFont.pointSizeF())); setFont(readableFont);
    setAttribute(Qt::WA_DeleteOnClose);
    auto *layout = new QVBoxLayout(this);
    model_ = new QLabel(this); model_->setWordWrap(true); layout->addWidget(model_);
    connection_ = new QLabel(this); connection_->setWordWrap(true);
    retry_ = new QPushButton(this); retry_->setObjectName("switcherCheckRetry"); retry_->setMinimumHeight(32);
    auto *connectionRow = new QHBoxLayout; connectionRow->addWidget(connection_, 1); connectionRow->addWidget(retry_); layout->addLayout(connectionRow);
    connect(retry_, &QPushButton::clicked, this, [this] { if (controller_) controller_->retryConnection(); });
    auto *scroll = new QScrollArea(this); scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame);
    auto *body = new QWidget(scroll); auto *content = new QVBoxLayout(body);
    help_ = new QLabel(body); help_->setWordWrap(true); help_->setTextFormat(Qt::PlainText); content->addWidget(help_);
    auto *form = new QFormLayout; form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    firmwareLabel_ = new QLabel(body); firmware_ = new QLineEdit(body); firmware_->setMaxLength(80);
    firmware_->setObjectName("switcherCheckFirmware"); firmwareLabel_->setBuddy(firmware_); form->addRow(firmwareLabel_, firmware_);
    for (int i = 0; i < 5; ++i) {
      labels_[i] = new QLabel(body);
      answers_[i] = new QComboBox(body); answers_[i]->setObjectName(QStringLiteral("switcherCheckResult%1").arg(i));
      for (const auto &id : {"not-tested", "worked", "failed", "unavailable"}) answers_[i]->addItem(QString(), QLatin1String(id));
      labels_[i]->setBuddy(answers_[i]); form->addRow(labels_[i], answers_[i]);
      connect(answers_[i], &QComboBox::currentIndexChanged, this, [this] { storeAnswers(); refresh(); });
    }
    content->addLayout(form);
    commentLabel_ = new QLabel(body); content->addWidget(commentLabel_);
    comment_ = new QPlainTextEdit(body); comment_->setObjectName("switcherCheckComment"); comment_->setMaximumHeight(100);
    comment_->setTabChangesFocus(true); commentLabel_->setBuddy(comment_); content->addWidget(comment_);
    previewLabel_ = new QLabel(body); content->addWidget(previewLabel_);
    preview_ = new QPlainTextEdit(body); preview_->setObjectName("switcherCheckPreview"); preview_->setReadOnly(true);
    preview_->setMinimumHeight(140); preview_->setTabChangesFocus(true); content->addWidget(preview_, 1);
    scroll->setWidget(body); layout->addWidget(scroll, 1);
    status_ = new QLabel(this); status_->setWordWrap(true); status_->setTextFormat(Qt::PlainText);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard); layout->addWidget(status_);
    auto *buttons = new QHBoxLayout;
    start_ = new QPushButton(this); start_->setObjectName("switcherCheckStart");
    stop_ = new QPushButton(this); stop_->setObjectName("switcherCheckStop");
    save_ = new QPushButton(this); save_->setObjectName("switcherCheckSave");
    folder_ = new QPushButton(this); folder_->setObjectName("switcherCheckReportFolder");
    close_ = new QPushButton(this);
    for (auto *b : {start_, stop_, close_}) { b->setMinimumHeight(32); buttons->addWidget(b); }
    auto *reportButtons = new QHBoxLayout;
    for (auto *b : {save_, folder_}) { b->setMinimumHeight(32); reportButtons->addWidget(b); }
    layout->addLayout(reportButtons);
    layout->addLayout(buttons);
    QWidget::setTabOrder(preview_, save_);
    QWidget::setTabOrder(save_, folder_);
    QWidget::setTabOrder(folder_, start_);
    QWidget::setTabOrder(start_, stop_);
    QWidget::setTabOrder(stop_, close_);
    connect(close_, &QPushButton::clicked, this, &QWidget::close);
    connect(start_, &QPushButton::clicked, this, [this] {
      if (!controller_ || !controller_->startCheck()) { status_->setText(uiText("switcher.check.enable_first")); return; }
      updating_ = true;
      firmware_->clear(); comment_->clear();
      for (auto *a : answers_) a->setCurrentIndex(0);
      updating_ = false; updateCapabilities(); storeAnswers(); status_->clear(); refresh();
    });
    connect(stop_, &QPushButton::clicked, this, [this] { if (controller_) controller_->stopCheck(); refresh(); });
    connect(save_, &QPushButton::clicked, this, [this] { saveReport(); });
    connect(folder_, &QPushButton::clicked, this, [this] {
      if (!lastReportPath_.isEmpty() && !QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(lastReportPath_).absolutePath())))
        status_->setText(uiText("switcher.check.folder_failed").arg(lastReportPath_));
    });
    connect(firmware_, &QLineEdit::textChanged, this, [this] { storeAnswers(); });
    connect(comment_, &QPlainTextEdit::textChanged, this, [this] {
      if (comment_->toPlainText().size() > 4096) {
        const auto cursor = comment_->textCursor();
        const QSignalBlocker blocker(comment_); comment_->setPlainText(comment_->toPlainText().left(4096)); comment_->setTextCursor(cursor);
      }
      storeAnswers();
    });
    connect(controller, &QObject::destroyed, this, &QWidget::close);
    timer_.setInterval(500); connect(&timer_, &QTimer::timeout, this, [this] { refresh(); }); timer_.start();
    if (language) connect(language, &UiLanguageManager::languageChanged, this, [this] { translate(); refresh(); });
    updating_ = true;
    const auto old = controller->checkSession().report();
    firmware_->setText(old["firmwareReportedByUser"].toString()); comment_->setPlainText(old["operatorComment"].toString());
    const auto results = old["operatorResults"].toObject();
    for (int i = 0; i < 5; ++i) answers_[i]->setCurrentIndex(qMax(0, answers_[i]->findData(results.value(QLatin1String(keys_[i])).toString())));
    updating_ = false;
    translate(); updateCapabilities(); refresh();
    const auto available = screen() ? screen()->availableGeometry().size() : QSize(1000, 800);
    resize(QSize(820, 760).boundedTo(available - QSize(40, 60))); setMinimumSize(440, 420);
  }
protected:
  void closeEvent(QCloseEvent *event) override {
    if (controller_) controller_->stopCheck();
    QWidget::closeEvent(event);
  }
private:
  void updateCapabilities() {
    if (!controller_) return;
    const auto report = controller_->checkSession().report();
    const auto model = report.isEmpty() ? controller_->settings().rolandModel : rolandSwitcherModel(report["model"].toString());
    const auto &p = rolandSwitcherProfile(model);
    const bool fade = report.isEmpty()
        ? rolandSupportsFade(model, rolandTransport(model, activeRolandSettings(controller_->settings())))
        : report["capabilities"].toObject()["fade"].toBool();
    updating_ = true;
    for (const auto i : {2, 3}) {
      const bool supported = i == 2 ? p.receive : fade;
      answers_[i]->setEnabled(supported);
      if (!supported) answers_[i]->setCurrentIndex(3);
    }
    updating_ = false;
  }
  void storeAnswers() {
    if (updating_ || !controller_ || !controller_->checkSession().exists()) return;
    QJsonObject results;
    for (int i = 0; i < 5; ++i) results.insert(QLatin1String(keys_[i]), answers_[i]->currentData().toString());
    controller_->checkSession().setAnswers(firmware_->text(), results, comment_->toPlainText());
  }
  void translate() {
    setWindowTitle(uiText("switcher.check.title")); help_->setText(uiText("switcher.check.instructions"));
    firmwareLabel_->setText(uiText("switcher.check.firmware"));
    for (int i = 0; i < 5; ++i) {
      labels_[i]->setText(uiText(labelKeys_[i])); answers_[i]->setAccessibleName(labels_[i]->text());
      for (int j = 0; j < 4; ++j) answers_[i]->setItemText(j, uiText(resultKeys_[j]));
    }
    commentLabel_->setText(uiText("switcher.check.comment")); comment_->setAccessibleName(commentLabel_->text());
    previewLabel_->setText(uiText("switcher.check.preview")); preview_->setAccessibleName(previewLabel_->text());
    start_->setText(uiText("switcher.check.start")); stop_->setText(uiText("switcher.check.stop"));
    save_->setText(uiText("switcher.check.save")); close_->setText(uiText("switcher.check.close"));
    folder_->setText(uiText("switcher.check.folder"));
    retry_->setText(uiText("switcher.check.retry"));
  }
  void refresh() {
    if (!controller_) return;
    const auto &session = controller_->checkSession(); const auto report = session.report();
    const auto model = report.isEmpty() ? controller_->settings().rolandModel : rolandSwitcherModel(report["model"].toString());
    const auto &p = rolandSwitcherProfile(model);
    const auto transport = rolandTransport(model, activeRolandSettings(controller_->settings()));
    const bool fade = report.isEmpty() ? rolandSupportsFade(model, transport)
        : report["capabilities"].toObject()["fade"].toBool();
    model_->setText(QString::fromLatin1(p.name) + " / " +
                    (report.isEmpty() ? rolandTransportName(transport) : report["transport"].toString()) + "\n" +
                    uiText(session.active() ? "switcher.check.recording" : "switcher.check.stopped"));
    connection_->setText(uiText(controller_->switcherReady() ? "settings.switcher.connection.ready" : "settings.switcher.connection.no_connection") +
                         " / " + controller_->switcherConnectionDetail());
    const auto settings = controller_->settings();
    start_->setEnabled(!session.active() && !saving_ && settings.rolandV8HdEnabled);
    retry_->setEnabled(settings.rolandV8HdEnabled);
    stop_->setEnabled(session.active()); save_->setEnabled(session.exists() && !saving_);
    folder_->setEnabled(!lastReportPath_.isEmpty());
    const bool editable = session.exists() && !saving_;
    firmware_->setEnabled(editable); comment_->setEnabled(editable);
    for (int i = 0; i < 5; ++i) answers_[i]->setEnabled(editable && (i != 2 || p.receive) && (i != 3 || fade));
    const auto text = report.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(report).toJson());
    if (preview_->toPlainText() != text) preview_->setPlainText(text);
  }
  void saveReport() {
    if (!controller_) return;
    storeAnswers(); const auto report = controller_->checkSession().report(); if (report.isEmpty()) return;
    const auto suggested = "viddeck-switcher-" + report["model"].toString() + "-" + QDateTime::currentDateTime().toString("yyyyMMdd-hhmmss") + ".json";
    const auto path = QFileDialog::getSaveFileName(this, uiText("switcher.check.save"), suggested, "JSON (*.json)");
    if (path.isEmpty()) return;
    const auto data = QJsonDocument(report).toJson(); auto error = std::make_shared<QString>();
    saving_ = true; refresh();
    fileIo_->enqueue([path, data, error] {
      QSaveFile file(path);
      if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) *error = file.errorString();
    }, [this, path, error](const QString &workerError) {
      saving_ = false; const auto detail = workerError.isEmpty() ? *error : workerError;
      if (detail.isEmpty()) lastReportPath_ = path;
      status_->setText(detail.isEmpty() ? uiText("switcher.check.saved").arg(path) : uiText("switcher.check.save_failed").arg(detail)); refresh();
    });
  }
  inline static const std::array<const char *, 5> keys_{"connection", "inputSend", "inputReceive", "fade", "reconnect"};
  inline static const std::array<const char *, 5> labelKeys_{"switcher.check.connection", "switcher.check.send", "switcher.check.receive", "switcher.check.fade", "switcher.check.reconnect"};
  inline static const std::array<const char *, 4> resultKeys_{"switcher.check.not_tested", "switcher.check.worked", "switcher.check.failed", "switcher.check.unavailable"};
  QPointer<SwitcherController> controller_;
  BackgroundIoQueue *fileIo_;
  QTimer timer_;
  QLabel *model_, *connection_, *help_, *firmwareLabel_, *commentLabel_, *previewLabel_, *status_;
  QLineEdit *firmware_;
  QPlainTextEdit *comment_, *preview_;
  std::array<QLabel *, 5> labels_{};
  std::array<QComboBox *, 5> answers_{};
  QPushButton *start_, *stop_, *save_, *folder_, *close_, *retry_;
  QString lastReportPath_;
  bool updating_ = false, saving_ = false;
};
}
void showSwitcherCheckWindow(SwitcherController *controller, UiLanguageManager *language, QWidget *parent) {
  if (!controller) return;
  auto *window = parent ? parent->findChild<QWidget *>("switcherCheckWindow") : nullptr;
  if (!window) window = new SwitcherCheckWindow(controller, language, parent);
  window->show(); window->raise(); window->activateWindow();
}
} // namespace vtrpon
