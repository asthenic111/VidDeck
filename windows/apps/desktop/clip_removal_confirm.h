#pragma once

// VidDeck 1.35.4: removing a clip from the right-click menu asks first
// (playlist, MULTI rows and Filler Content). The Delete key does not remove
// clips any more; MIDI / Stream Deck removal is not asked.

#include "language_text.h"
#include "playlist_model.h"

#include <QFileInfo>
#include <QMessageBox>
#include <QPushButton>
#include <QWidget>

namespace vtrpon {

inline QString clipRemovalName(const PlaylistModel *model, quint64 itemId) {
  if (!model) return {};
  const std::optional<PlaylistItemState> state = model->itemState(itemId);
  if (!state) return {};
  return state->displayName.isEmpty() ? QFileInfo(state->filePath).fileName() : state->displayName;
}

// fromFiller: the clip is in Filler Content rather than a playlist.
inline bool confirmClipRemoval(QWidget *parent, const QString &clipName, bool fromFiller = false) {
  QMessageBox box(QMessageBox::Warning, uiText("clip_remove.title"),
                  uiText(fromFiller ? "clip_remove.question_filler" : "clip_remove.question")
                      .arg(clipName),
                  QMessageBox::NoButton, parent);
  box.setObjectName(QStringLiteral("clipRemoveConfirmDialog"));
  box.setInformativeText(uiText("clip_remove.detail"));
  QPushButton *remove = box.addButton(uiText("clip_remove.remove"), QMessageBox::DestructiveRole);
  QPushButton *cancel = box.addButton(uiText("clip_remove.cancel"), QMessageBox::RejectRole);
  remove->setObjectName(QStringLiteral("clipRemoveConfirmButton"));
  // Enter / Space keep the clip: removing needs a deliberate click.
  box.setDefaultButton(cancel);
  box.setEscapeButton(cancel);
  box.exec();
  return box.clickedButton() == remove;
}

}  // namespace vtrpon
