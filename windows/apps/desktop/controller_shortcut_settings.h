#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequence>
#include <QSettings>
#include <QMap>
#include <QStringList>

namespace vtrpon::shortcutSettings {
  enum class Action {
    AddFile,
    Exit,
    TakeOnAir,
    ToggleOnAirPlayback,
    LoadEdit,
    CopyItemState,
    PasteItemState,
    DocumentNext,
    DocumentPrevious,
    ToggleFtb,
    ToggleDsk,
    OffAir,
    MasterFadeIn,
    MasterFadeOut,
    ItemFadeIn,
    ItemFadeOut,
    BgmFadeIn,
    BgmFadeOut,
    // Rows 18-35 are the existing item/playlist digit bindings.
    PlaylistPlayOnce = 36,
    PlaylistRepeatAll,
    PlaylistShuffle,
    PlaylistBgmMode,
    PlaylistStandardMode,
    PlaylistClear,
    PlaylistUndo,
    EditToggleStartMode, EditEndStop, EditEndPause, EditEndRepeat, EditEndNext,
    EditToggleFadeOut, EditReset, EditSetIn, EditSetOut,
    NextOutputDisplay,
    PreviewCapture, ProgramCapture, TogglePfl, PlaylistDelete,
    OperatorTimerStart, OperatorTimerPause, OperatorTimerReset, OperatorTimerSettings,
    OpenNominalEq, OpenItemEq, OpenMasterEq,
    EditFrameBack, EditFrameForward, OnAirFrameBack, OnAirFrameForward,
    DuplicateSelectedItem,
    // VidDeck: Premiere Pro style keys (Tab = next row, J/K/L, I/O, Home/End).
    SelectNextItemTab, SelectPreviousItemTab,
    EditScanBackward, EditPause, EditPlay,
    EditJumpIn, EditJumpOut, EditJumpStart, EditJumpEnd,
    EditStep5Back, EditStep5Forward
  };


struct Definition { QString id; QList<QKeySequence> keys; };
// Controller-wide fixed keys are outside the user-editable bindings, but are
// also operations that external controllers can assign.
struct FixedDefinition { QString id; QKeySequence key; };
inline const QList<FixedDefinition> &fixedDefinitions() {
  static const QList<FixedDefinition> result{
    {QStringLiteral("SelectPreviousItem"), QKeySequence(Qt::Key_Up)},
    {QStringLiteral("SelectNextItem"), QKeySequence(Qt::Key_Down)},
    // VidDeck 1.35.4: no keyboard key (Delete removed clips by accident);
    // assignable to Stream Deck and MIDI.
    {QStringLiteral("RemoveSelectedItem"), QKeySequence()},
    {QStringLiteral("OpenSettings"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S)},
    {QStringLiteral("IncreaseItemVolume"), QKeySequence(Qt::CTRL | Qt::Key_Up)},
    {QStringLiteral("DecreaseItemVolume"), QKeySequence(Qt::CTRL | Qt::Key_Down)},
    {QStringLiteral("IncreaseMasterVolume"), QKeySequence(Qt::SHIFT | Qt::Key_Up)},
    {QStringLiteral("DecreaseMasterVolume"), QKeySequence(Qt::SHIFT | Qt::Key_Down)},
    // VidDeck 1.15: no keyboard key; assignable to Stream Deck and MIDI.
    {QStringLiteral("ToggleItemMute"), QKeySequence()}
  };
  return result;
}
inline const QList<Definition> &definitions() {
  static const QList<Definition> result = [] {
    QList<Definition> rows{
      {QStringLiteral("AddFile"), {QKeySequence(Qt::CTRL | Qt::Key_I)}},
      {QStringLiteral("Exit"), {QKeySequence(Qt::CTRL | Qt::Key_Q)}},
      {QStringLiteral("TakeOnAir"), {QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)}},
      {QStringLiteral("ToggleOnAirPlayback"), {QKeySequence(Qt::Key_Space)}},
      {QStringLiteral("LoadEdit"), {QKeySequence(Qt::Key_E)}},
      {QStringLiteral("CopyItemState"), {QKeySequence(QKeySequence::Copy)}},
      {QStringLiteral("PasteItemState"), {QKeySequence(QKeySequence::Paste)}},
      // VidDeck 1.14.4: PDF / PowerPoint page navigation retired.
      {QStringLiteral("DocumentNext"), {}},
      {QStringLiteral("DocumentPrevious"), {}},
      {QStringLiteral("ToggleFtb"), {QKeySequence(Qt::SHIFT | Qt::Key_F)}},
      {QStringLiteral("ToggleDsk"), {}}, // VidDeck: DSK retired (MAL instead)
      {QStringLiteral("OffAir"), {QKeySequence(Qt::Key_Escape)}},
      {QStringLiteral("MasterFadeIn"), {QKeySequence(Qt::CTRL | Qt::Key_Comma)}},
      {QStringLiteral("MasterFadeOut"), {QKeySequence(Qt::CTRL | Qt::Key_Period)}},
      {QStringLiteral("ItemFadeIn"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Comma)}},
      {QStringLiteral("ItemFadeOut"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Period)}},
      {QStringLiteral("BgmFadeIn"), {}},
      {QStringLiteral("BgmFadeOut"), {}},
    };
    for (int digit = 1; digit <= 9; ++digit) {
      rows.append({QStringLiteral("SelectItem%1").arg(digit), {QKeySequence(Qt::Key_0 + digit)}});
      rows.append({QStringLiteral("ActivatePlaylist%1").arg(digit), {QKeySequence(Qt::CTRL | (Qt::Key_0 + digit))}});
    }
    rows.append({QStringLiteral("PlaylistPlayOnce"), {QKeySequence(Qt::CTRL | Qt::Key_L)}});
    rows.append({QStringLiteral("PlaylistRepeatAll"), {QKeySequence(Qt::CTRL | Qt::Key_R)}});
    rows.append({QStringLiteral("PlaylistShuffle"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_X)}});
    rows.append({QStringLiteral("PlaylistBgmMode"), {}}); // VidDeck 1.28: retired
    rows.append({QStringLiteral("PlaylistStandardMode"), {}}); // VidDeck 1.28: retired
    rows.append({QStringLiteral("PlaylistClear"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D)}});
    rows.append({QStringLiteral("PlaylistUndo"), {QKeySequence(Qt::CTRL | Qt::Key_Z)}});
    rows.append({QStringLiteral("EditToggleStartMode"), {QKeySequence(Qt::ALT | Qt::Key_S)}});
    rows.append({QStringLiteral("EditEndStop"), {QKeySequence(Qt::ALT | Qt::Key_O)}});
    rows.append({QStringLiteral("EditEndPause"), {QKeySequence(Qt::ALT | Qt::Key_P)}});
    rows.append({QStringLiteral("EditEndRepeat"), {QKeySequence(Qt::ALT | Qt::Key_R)}});
    rows.append({QStringLiteral("EditEndNext"), {QKeySequence(Qt::ALT | Qt::Key_N)}});
    rows.append({QStringLiteral("EditToggleFadeOut"), {QKeySequence(Qt::SHIFT | Qt::ALT | Qt::Key_F)}});
    rows.append({QStringLiteral("EditReset"), {QKeySequence(Qt::ALT | Qt::Key_C)}});
    rows.append({QStringLiteral("EditSetIn"), {QKeySequence(Qt::Key_I)}});
    rows.append({QStringLiteral("EditSetOut"), {QKeySequence(Qt::Key_O)}});
    rows.append({QStringLiteral("NextOutputDisplay"), {QKeySequence(Qt::ALT | Qt::Key_W)}});
    rows.append({QStringLiteral("PreviewCapture"), {}}); // VidDeck 1.28: retired
    rows.append({QStringLiteral("ProgramCapture"), {}}); // VidDeck 1.28: retired
    rows.append({QStringLiteral("TogglePfl"), {QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_P)}});
    // VidDeck 1.35.4: no default key (Ctrl+Shift+Delete removed a whole
    // playlist by accident); the Playlist menu item stays.
    rows.append({QStringLiteral("PlaylistDelete"), {}});
    rows.append({QStringLiteral("OperatorTimerStart"), {}}); // VidDeck 1.28: retired
    rows.append({QStringLiteral("OperatorTimerPause"), {}}); // VidDeck 1.28: retired
    rows.append({QStringLiteral("OperatorTimerReset"), {}}); // VidDeck 1.28: retired
    rows.append({QStringLiteral("OperatorTimerSettings"), {}}); // VidDeck 1.28: retired
    rows.append({QStringLiteral("OpenNominalEq"), {}}); // VidDeck: EDIT EQ removed
    rows.append({QStringLiteral("OpenItemEq"), {}}); // VidDeck: EQ removed
    rows.append({QStringLiteral("OpenMasterEq"), {}}); // VidDeck: master EQ removed
    rows.append({QStringLiteral("EditFrameBack"), {QKeySequence(Qt::Key_Left)}});
    rows.append({QStringLiteral("EditFrameForward"), {QKeySequence(Qt::Key_Right)}});
    rows.append({QStringLiteral("OnAirFrameBack"), {QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Left)}});
    rows.append({QStringLiteral("OnAirFrameForward"), {QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Right)}});
    rows.append({QStringLiteral("DuplicateSelectedItem"), {QKeySequence(Qt::CTRL | Qt::Key_D)}});
    rows.append({QStringLiteral("SelectNextItemTab"), {QKeySequence(Qt::Key_Tab)}});
    rows.append({QStringLiteral("SelectPreviousItemTab"), {QKeySequence(Qt::SHIFT | Qt::Key_Backtab)}});
    rows.append({QStringLiteral("EditScanBackward"), {QKeySequence(Qt::Key_J)}});
    rows.append({QStringLiteral("EditPause"), {QKeySequence(Qt::Key_K)}});
    rows.append({QStringLiteral("EditPlay"), {QKeySequence(Qt::Key_L)}});
    rows.append({QStringLiteral("EditJumpIn"), {QKeySequence(Qt::SHIFT | Qt::Key_I)}});
    rows.append({QStringLiteral("EditJumpOut"), {QKeySequence(Qt::SHIFT | Qt::Key_O)}});
    rows.append({QStringLiteral("EditJumpStart"), {QKeySequence(Qt::Key_Home)}});
    rows.append({QStringLiteral("EditJumpEnd"), {QKeySequence(Qt::Key_End)}});
    rows.append({QStringLiteral("EditStep5Back"), {QKeySequence(Qt::SHIFT | Qt::Key_Left)}});
    rows.append({QStringLiteral("EditStep5Forward"), {QKeySequence(Qt::SHIFT | Qt::Key_Right)}});
    return rows;
  }();
  return result;
}
// VidDeck: retired actions keep their index (saved settings, MIDI) but are
// neither listed nor bound to a key.
inline bool retiredAction(Action action) {
  return action == Action::ToggleDsk || action == Action::DocumentNext
      || action == Action::DocumentPrevious || action == Action::OpenNominalEq
      || action == Action::OpenItemEq || action == Action::OpenMasterEq
      // VidDeck 1.28: BGM, still capture and the return timer were removed.
      || action == Action::BgmFadeIn || action == Action::BgmFadeOut
      || action == Action::PlaylistBgmMode || action == Action::PlaylistStandardMode
      || action == Action::PreviewCapture || action == Action::ProgramCapture
      || action == Action::OperatorTimerStart || action == Action::OperatorTimerPause
      || action == Action::OperatorTimerReset || action == Action::OperatorTimerSettings;
}
// VidDeck 1.28: ids of removed operations; saved MIDI bindings and Stream
// Deck keys that use them are dropped.
inline const QStringList &retiredIds() {
  static const QStringList ids{
      QStringLiteral("BgmFadeIn"), QStringLiteral("BgmFadeOut"),
      QStringLiteral("PlaylistBgmMode"), QStringLiteral("PlaylistStandardMode"),
      QStringLiteral("PreviewCapture"), QStringLiteral("ProgramCapture"),
      QStringLiteral("OperatorTimerStart"), QStringLiteral("OperatorTimerPause"),
      QStringLiteral("OperatorTimerReset"), QStringLiteral("OperatorTimerSettings"),
      QStringLiteral("SetBgmVolume"), QStringLiteral("BgmVolume")};
  return ids;
}
// Keep stable action indices for runtime bindings; order the settings list by UI proximity.
inline const QList<int> &displayOrder() {
  static const QList<int> result = [] {
    QList<int> rows;
    const auto append = [&rows](Action action) { rows.append(static_cast<int>(action)); };
    for (int index = 0; index <= static_cast<int>(Action::NextOutputDisplay); ++index) {
      if (retiredAction(static_cast<Action>(index))) continue; // VidDeck: DSK retired
      rows.append(index);
      switch (static_cast<Action>(index)) {
      case Action::EditSetOut:
        append(Action::EditJumpIn); append(Action::EditJumpOut);
        append(Action::EditJumpStart); append(Action::EditJumpEnd);
        append(Action::EditScanBackward); append(Action::EditPause); append(Action::EditPlay);
        append(Action::EditFrameBack); append(Action::EditFrameForward);
        append(Action::EditStep5Back); append(Action::EditStep5Forward); break;
      case Action::TakeOnAir:
        append(Action::SelectNextItemTab); append(Action::SelectPreviousItemTab); break;
      case Action::ToggleOnAirPlayback:
        append(Action::OnAirFrameBack); append(Action::OnAirFrameForward); break;
      case Action::PasteItemState: append(Action::DuplicateSelectedItem); break;
      case Action::LoadEdit:
        append(Action::TogglePfl); break;
      case Action::MasterFadeOut: break;
      case Action::ItemFadeOut: break;
      case Action::PlaylistClear: append(Action::PlaylistDelete); break;
      default: break;
      }
    }
    return rows;
  }();
  return result;
}
inline QString key() { return QStringLiteral("shortcuts/bindings"); }
inline QJsonObject defaults() {
  QJsonObject result;
  for (const auto &row : definitions()) {
    QJsonArray keys;
    for (const auto &sequence : row.keys) keys.append(sequence.toString(QKeySequence::PortableText));
    result.insert(row.id, keys);
  }
  return result;
}
// Empty arrays disable actions; missing entries retain their default bindings.
inline QJsonObject resolved(const QJsonObject &overrides) {
  auto result = defaults();
  for (auto it = overrides.begin(); it != overrides.end(); ++it) result.insert(it.key(), it.value());
  // VidDeck 1.35.4: settings saved before carry the old default key of
  // "Delete Playlist"; drop it (a key the user chose otherwise stays).
  {
    const QString oldDefault =
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Delete).toString(QKeySequence::PortableText);
    QJsonArray keys;
    for (const auto &value : result.value(QStringLiteral("PlaylistDelete")).toArray())
      if (value.toString() != oldDefault) keys.append(value);
    result.insert(QStringLiteral("PlaylistDelete"), keys);
  }
  // Preserve older custom bindings when a newly introduced default uses their key.
  for (int index = static_cast<int>(Action::PlaylistPlayOnce); index < definitions().size(); ++index) {
    const auto &id = definitions().at(index).id;
    if (overrides.contains(id)) continue;
    QJsonArray available;
    for (const auto &candidate : result.value(id).toArray()) {
      bool occupied = false;
      for (auto it = overrides.begin(); it != overrides.end(); ++it) {
        if (it.value().toArray().contains(candidate)) { occupied = true; break; }
      }
      if (!occupied) available.append(candidate);
    }
    result.insert(id, available);
  }
  return result;
}
inline QString validationError(const QJsonObject &overrides) {
  const auto base = defaults();
  for (auto it = overrides.begin(); it != overrides.end(); ++it)
    if (!base.contains(it.key())) return it.key();
  const auto values = resolved(overrides);
  QMap<QString, QString> used;
  for (const auto &reserved : {"Ctrl+Alt+S", "Ctrl+Up", "Ctrl+Down", "Shift+Up", "Shift+Down"})
    used.insert(QString::fromLatin1(reserved), QStringLiteral("reserved"));
  for (auto it = values.begin(); it != values.end(); ++it) {
    if (!it.value().isArray() || it.value().toArray().size() > 2) return it.key();
    for (const auto &entry : it.value().toArray()) {
      if (!entry.isString() || entry.toString().isEmpty()) return it.key();
      const auto sequence = QKeySequence::fromString(entry.toString(), QKeySequence::PortableText);
      if (sequence.count() != 1 || sequence[0].key() == Qt::Key_unknown ||
          sequence[0].key() == 0 || sequence.toString(QKeySequence::PortableText) != entry.toString()) return it.key();
      const auto text = sequence.toString(QKeySequence::PortableText);
      if (used.contains(text)) return it.key() + QStringLiteral(" / ") + used.value(text) + QStringLiteral(" : ") + text;
      used.insert(text, it.key());
    }
  }
  return {};
}
inline QJsonObject load(const QSettings &settings) {
  const auto value = QJsonObject::fromVariantMap(settings.value(key()).toMap());
  return validationError(value).isEmpty() ? resolved(value) : defaults();
}
inline QList<QKeySequence> sequences(const QJsonObject &values, int index) {
  QList<QKeySequence> result;
  for (const auto &value : values.value(definitions().at(index).id).toArray())
    result.append(QKeySequence::fromString(value.toString(), QKeySequence::PortableText));
  return result;
}
}
