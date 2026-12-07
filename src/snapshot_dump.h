#pragma once

class QTextStream;

namespace memonitor {

struct MemorySnapshot;

[[nodiscard]] bool writeSnapshot(QTextStream& out, const MemorySnapshot& snapshot);

} // namespace memonitor
