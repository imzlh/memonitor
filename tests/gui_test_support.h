#pragma once

#include "gui_smoke_test.h"

#include "main_window.h"
#include "memory_history_chart.h"
#include "memory_pie_chart.h"
#include "process_details_dialog.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVirtualObject>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFormLayout>
#include <QFontMetrics>
#include <QFocusEvent>
#include <QHash>
#include <QHideEvent>
#include <QIcon>
#include <QImage>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPersistentModelIndex>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QProcess>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QSpinBox>
#include <QSplitter>
#include <QSystemTrayIcon>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimeZone>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QComboBox>
#include <QTemporaryDir>
#include <QWidget>
#include <QtTest/QTest>

#include <algorithm>
#include <array>
#include <csignal>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <sys/resource.h>
#include <utility>
#include <unistd.h>

namespace {

constexpr int kProcessPidRole = Qt::UserRole + 11;
constexpr int kProcessStartTimeRole = Qt::UserRole + 12;
constexpr int kProcessFilterMatchRole = Qt::UserRole + 13;
constexpr int kProcessIdentityRole = Qt::UserRole + 14;
constexpr std::uint64_t kKiB = 1024;
constexpr std::uint64_t kMiB = kKiB * kKiB;
constexpr std::uint64_t kGiB = kKiB * kKiB * kKiB;

inline memonitor::MemorySnapshot syntheticSnapshot(int processCount)
{
    memonitor::MemorySnapshot snapshot;
    snapshot.timestamp = QDateTime::fromSecsSinceEpoch(1700000000, QTimeZone::utc());
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    snapshot.memoryTotalBytes = 16 * kGiB;
    snapshot.memoryUsedBytes = 4 * kGiB;
    snapshot.memoryAvailableBytes = 12 * kGiB;
    snapshot.swapTotalBytes = 32 * kGiB;
    snapshot.swapUsedBytes = 8 * kGiB;
    snapshot.swapFreeBytes = 24 * kGiB;
    snapshot.memoryInfoReadable = true;
    snapshot.memoryInfoComplete = true;
    snapshot.swapInfoComplete = true;
    snapshot.memoryDisksReadable = true;
    snapshot.memoryDiskTmpPathReadable = true;
    snapshot.processes.reserve(processCount);
    for (int processIndex = 0; processIndex < processCount; ++processIndex) {
        memonitor::ProcessMemory process;
        process.pid = 1000000 + processIndex;
        process.ppid = processIndex == 0 ? -1
            : processIndex % 16 == 0 ? 1000000
                                    : 1000000 + (processIndex / 16) * 16;
        process.uid = static_cast<std::uint64_t>(::getuid());
        process.userName = QStringLiteral("gui-fixture-user");
        process.name = QStringLiteral("memonitor-gui-fixture-worker");
        process.executable = QStringLiteral("/nonexistent/memonitor-gui-fixture-worker");
        process.command = QStringLiteral("memonitor-gui-fixture-worker --pid %1").arg(process.pid);
        process.pssBytes = std::uint64_t{512} * kKiB
            + static_cast<std::uint64_t>(processIndex) * std::uint64_t{128};
        process.rssBytes = process.pssBytes;
        process.swapPssBytes = std::uint64_t{64} * kKiB;
        process.swapBytes = process.swapPssBytes;
        process.startTimeTicks = std::uint64_t{100000} + static_cast<std::uint64_t>(processIndex);
        process.pssExact = true;
        process.swapPssExact = true;
        snapshot.processes.push_back(process);
    }
    return snapshot;
}

inline memonitor::WindowInfo syntheticWindow(qint64 pid)
{
    memonitor::WindowInfo window;
    window.pid = pid;
    window.title = QStringLiteral("Regression document — Window title only");
    window.appId = QStringLiteral("memonitor-gui-fixture");
    return window;
}

inline QTreeWidgetItem* findProcess(QTreeWidget* tree, qint64 pid)
{
    for (QTreeWidgetItemIterator iterator(tree); *iterator != nullptr; ++iterator) {
        if ((*iterator)->data(0, kProcessPidRole).toLongLong() == pid) {
            return *iterator;
        }
    }
    return nullptr;
}

} // namespace
