#pragma once

#include "window_tracker.h"

#include <QByteArray>
#include <QString>

namespace memonitor {

inline constexpr qsizetype kMaximumWindowListJsonBytes = 1024 * 1024;

[[nodiscard]] bool parseWindowListJson(const QByteArray& json, QVector<WindowInfo>& windows, QString& error);

} // namespace memonitor
