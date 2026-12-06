#pragma once

#include "playlist_model.h"

#include <QByteArray>
#include <QString>

#include <optional>
#include <atomic>

namespace PlaylistDocumentIo {

inline constexpr qsizetype kMaximumJsonBytes = 16 * 1024 * 1024;
inline constexpr qsizetype kMaximumPlaylists = 128;
inline constexpr qsizetype kMaximumItems = 10000;
inline constexpr qsizetype kMaximumStringLength = 4096;
inline constexpr qsizetype kMaximumTotalStringLength = 8 * 1024 * 1024;

// VidDeck 1.23.0: per-project options stored in the project file next to
// the playlists (optional root keys). They are not part of
// PlaylistModelSnapshot, so undo, sync merges, the previous session and
// playlist import/export never carry or change them.
struct ProjectOptions {
  // Chosen when the project is created; no external video output.
  bool audioOnly = false;
  bool operator==(const ProjectOptions &) const = default;
};

struct PreparedRestore {
  PlaylistModelSnapshot snapshot;
  QSet<quint64> offlineItems;
  ProjectOptions options;
};
// Worker-side read, validation and referenced-file checks.
std::optional<PreparedRestore> readForRestore(const QString &filePath, QString *errorDetail = nullptr,
                                               const std::atomic_bool *cancel = nullptr);

QByteArray toJson(const PlaylistModelSnapshot &snapshot,
                  const ProjectOptions &options = {});
// `options` (optional) receives the project options of the document.
std::optional<PlaylistModelSnapshot> fromJson(
    const QByteArray &json, QString *errorDetail = nullptr,
    const std::atomic_bool *cancel = nullptr, ProjectOptions *options = nullptr);
bool writeFile(const QString &filePath, const PlaylistModelSnapshot &snapshot,
               QString *errorDetail = nullptr, const ProjectOptions &options = {});
std::optional<PlaylistModelSnapshot> readFile(
    const QString &filePath, QString *errorDetail = nullptr,
    const std::atomic_bool *cancel = nullptr, ProjectOptions *options = nullptr);

} // namespace PlaylistDocumentIo
