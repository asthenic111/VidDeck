#include "ndi_notice.h"
#include "about_window.h"
#include "language_text.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace vtrpon {

namespace {
constexpr char kWebsiteUrl[] = "https://apps.fhs.co.jp/viddeck/";
}

AboutWindow::AboutWindow(QWidget *parent) : QDialog(parent) {
  setObjectName(QStringLiteral("aboutWindow"));
  setAttribute(Qt::WA_StyledBackground);
  setWindowModality(Qt::NonModal);
  setWindowFlag(Qt::WindowContextHelpButtonHint, false);
  setMinimumWidth(640);
  resize(760, 560);

  auto *outer = new QVBoxLayout(this);
  // VidDeck 1.22.1: the fork, trademark and LGPL notices are long; never let
  // the window become shorter than its wrapped text needs.
  outer->setSizeConstraint(QLayout::SetMinAndMaxSize);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);

  auto *body = new QWidget(this);
  auto *bodyLayout = new QVBoxLayout(body);
  bodyLayout->setContentsMargins(16, 16, 16, 18);
  auto *hero = new QWidget(body);
  hero->setObjectName(QStringLiteral("aboutHero"));
  hero->setAttribute(Qt::WA_StyledBackground);
  auto *heroLayout = new QHBoxLayout(hero);
  heroLayout->setContentsMargins(26, 20, 26, 20);
  heroLayout->setSpacing(32);

  auto *icon = new QLabel(hero);
  icon->setObjectName(QStringLiteral("aboutIcon"));
  icon->setFixedSize(180, 180);
  icon->setAlignment(Qt::AlignCenter);
  icon->setPixmap(qApp->windowIcon().pixmap(180, 180));
  heroLayout->addWidget(icon);

  auto *details = new QVBoxLayout;
  details->setSpacing(14);
  details->addStretch();
  auto *title = new QLabel(QStringLiteral("VidDeck"), hero);
  title->setObjectName(QStringLiteral("aboutProductName"));
  QFont titleFont = title->font();
  titleFont.setPointSize(34);
  titleFont.setWeight(QFont::Bold);
  title->setFont(titleFont);
  details->addWidget(title);

  version_ = new QLabel(hero);
  version_->setObjectName(QStringLiteral("aboutVersion"));
  version_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  details->addWidget(version_);
  details->addStretch();
  heroLayout->addLayout(details, 1);
  bodyLayout->addWidget(hero);
  outer->addWidget(body, 1);

  auto *footer = new QWidget(this);
  footer->setObjectName(QStringLiteral("aboutFooter"));
  footer->setAttribute(Qt::WA_StyledBackground);
  auto *footerLayout = new QVBoxLayout(footer);
  footerLayout->setContentsMargins(32, 13, 32, 16);
  footerLayout->setSpacing(5);
  auto *links = new QHBoxLayout;
  links->setSpacing(28);
  links->addStretch();
  const auto addLink = [footer, links](const char *name) {
    auto *button = new QPushButton(footer);
    button->setObjectName(QString::fromLatin1(name));
    button->setProperty("aboutLink", true);
    button->setCursor(Qt::PointingHandCursor);
    button->setMinimumHeight(36);
    links->addWidget(button);
    return button;
  };
  // VidDeck 1.35.8: the download page, where new versions are published.
  website_ = addLink("aboutWebsiteLink");
  license_ = addLink("aboutLicenseLink");
  notices_ = addLink("aboutNoticesLink");
  links->addStretch();
  footerLayout->addLayout(links);

  auto *copyright = new QLabel(QStringLiteral("VidDeck © 2026 TOSHIYA INOUE\n"
                     "A fork of VTR-PON 3.0.0-beta.3 © 2026 Tetsu Suzuki, "
                     "developed by TOSHIYA INOUE. "
                     "Not an official Pondashi release."),
      footer);
  copyright->setObjectName(QStringLiteral("aboutCopyright"));
  copyright->setAlignment(Qt::AlignCenter);
  copyright->setWordWrap(true);
  footerLayout->addWidget(copyright);

  auto *trademarks = new QLabel(
      vtrpon::ndiTrademarkStatement() +
          QStringLiteral(
                         " Stream Deck and Elgato are trademarks of Corsair Memory, Inc."
                         " Roland is a trademark of Roland Corporation."
                         " VidDeck is not endorsed by these companies."
                         " Uses Qt (LGPLv3, © The Qt Company Ltd.), GStreamer and FFmpeg (LGPL);"
                         " see License and Notices."),
      footer);
  trademarks->setObjectName(QStringLiteral("aboutTrademarks"));
  trademarks->setAlignment(Qt::AlignCenter);
  trademarks->setWordWrap(true);
  footerLayout->addWidget(trademarks);

  status_ = new QLabel(footer);
  status_->setObjectName(QStringLiteral("aboutStatus"));
  status_->setAlignment(Qt::AlignCenter);
  status_->setWordWrap(true);
  status_->hide();
  footerLayout->addWidget(status_);
  outer->addWidget(footer);

  connect(website_, &QPushButton::clicked, this, [this] {
    if (QDesktopServices::openUrl(QUrl(QString::fromLatin1(kWebsiteUrl)))) {
      status_->hide();
      return;
    }
    status_->setText(uiText("about.open_failed").arg(QString::fromLatin1(kWebsiteUrl)));
    status_->show();
  });
  connect(license_, &QPushButton::clicked, this, [this] {
    openLocalDocument(QStringLiteral("README.html"));
  });
  connect(notices_, &QPushButton::clicked, this, [this] {
    openLocalDocument(QStringLiteral("THIRD-PARTY-NOTICES.md"));
  });
  retranslate();
}

void AboutWindow::retranslate() {
  setWindowTitle(uiText("menu.help.about"));
  version_->setText(uiText("about.version").arg(QCoreApplication::applicationVersion()));
  website_->setText(uiText("about.website"));
  website_->setToolTip(QString::fromLatin1(kWebsiteUrl));
  license_->setText(uiText("about.license"));
  notices_->setText(uiText("about.notices"));
}

void AboutWindow::openLocalDocument(const QString &name) {
  // VidDeck 1.23.1: the Japanese documents are the originals; an English UI
  // opens the English translation (NAME.en.EXT) when it is installed.
  const QDir licenses(QDir(QCoreApplication::applicationDirPath())
                          .filePath(QStringLiteral("LICENSE")));
  QString path = licenses.filePath(name);
  if (uiText("runtime.language") != QStringLiteral("ja")) {
    const QFileInfo original(name);
    const QString english = licenses.filePath(
        original.completeBaseName() + QStringLiteral(".en.") + original.suffix());
    if (QFileInfo::exists(english)) path = english;
  }
  if (QFileInfo::exists(path) &&
      QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
    status_->hide();
    return;
  }
  status_->setText(uiText("about.open_failed").arg(path));
  status_->show();
}

} // namespace vtrpon
