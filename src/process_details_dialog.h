#pragma once

#include "memory_sampler.h"
#include "window_tracker.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QTextEdit;

namespace memonitor {

class ProcessDetailsDialog final : public QDialog {
public:
    ProcessDetailsDialog(const ProcessMemory& process, bool applicationOwner, QWidget* parent = nullptr);

    [[nodiscard]] bool matchesProcess(const ProcessMemory& process) const;
    void markAsApplicationOwner();
    void updateSnapshot(const MemorySnapshot& snapshot, const QVector<WindowInfo>& windows, bool paused);

protected:
    void changeEvent(QEvent* event) override;

private:
    void updateEmphasisFonts();
    [[nodiscard]] QString summary() const;

    ProcessMemory process_;
    QDateTime sampledAt_;
    QString windowTitles_;
    QLabel* statusLabel_ = nullptr;
    QTextEdit* nameLabel_ = nullptr;
    QLabel* ownerNote_ = nullptr;
    QLabel* memoryValue_ = nullptr;
    QLabel* swapValue_ = nullptr;
    QLabel* footprintValue_ = nullptr;
    QLabel* sampleQualityLabel_ = nullptr;
    QLabel* parentPidValue_ = nullptr;
    QTextEdit* userValue_ = nullptr;
    QLabel* rssValue_ = nullptr;
    QLineEdit* executableValue_ = nullptr;
    QPlainTextEdit* commandValue_ = nullptr;
    QPlainTextEdit* windowsValue_ = nullptr;
    bool available_ = false;
    bool pidReused_ = false;
};

} // namespace memonitor
