#pragma once

#include <QLabel>
#include <QString>

namespace vtrpon {

// NDI SDK documentation, section 3 "Licensing": an application that uses NDI
// shows a link to https://ndi.video/ close to every place where NDI is used or
// selected, and the statement "NDI® is a registered trademark of Vizrt NDI AB"
// near the first use of the mark. The statement is kept in English as given.
inline QString ndiTrademarkStatement() {
  return QStringLiteral("NDI® is a registered trademark of Vizrt NDI AB.");
}

inline QLabel *createNdiNotice(QWidget *parent) {
  auto *label = new QLabel(parent);
  label->setObjectName(QStringLiteral("ndiTrademarkNotice"));
  label->setTextFormat(Qt::RichText);
  label->setTextInteractionFlags(Qt::TextBrowserInteraction);
  label->setOpenExternalLinks(true);
  label->setWordWrap(true);
  label->setText(ndiTrademarkStatement().toHtmlEscaped() +
                 QStringLiteral(" <a style=\"color:#6cb4ff\" href=\"https://ndi.video/\">"
                                "https://ndi.video/</a>"));
  return label;
}

} // namespace vtrpon
