#pragma once

// VidDeck 1.18.1: Japanese for the runtime messages that the playout,
// redundancy, switcher and output code build in English (they are also
// written to the log in English). Applied where such a message is shown to
// the operator: the notification bar and its details, and the switcher
// connection tooltip. Lines are translated one by one; unknown text stays
// as it is.

#include <QString>

namespace vtrpon {

QString localizeRuntimeText(const QString &text);

}  // namespace vtrpon
