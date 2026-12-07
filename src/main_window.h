#pragma once

#include "memory_sampler.h"
#include "window_tracker.h"

#include <QFutureWatcher>
#include <QByteArray>
#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QVector>

#include <chrono>
#include <functional>
#include <optional>

class QAction;
class QCloseEvent;
class QEvent;
class QFrame;
class QHideEvent;
class QLabel;
class QLineEdit;
class QPoint;
class QPushButton;
class QTableWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QProgressBar;
class QScrollArea;
class QShowEvent;
class QStackedWidget;
class QSystemTrayIcon;
class QTimer;
class QToolButton;
class QWidget;
class QShortcut;
class GuiSmokeTest;

namespace memonitor {

class MemoryPieChart;
class MemoryHistoryChart;
class ProcessDetailsDialog;

class MainWindow final : public QMainWindow {
public:
    explicit MainWindow(QWidget* parent = nullptr, bool enableWindowTracking = true);
    ~MainWindow() override;

private:
    friend class ::GuiSmokeTest;

    void buildUi();
    void setupTrayIcon();
    void restoreFromTray();
    void requestRefresh();
    void setSamplingPaused(bool paused);
    void updateSamplingControls();
    void updateStatusLabel();
    void applySnapshot(const MemorySnapshot& snapshot);
    void updateCards(const MemorySnapshot& snapshot);
    void updateMemoryNotice(const MemorySnapshot& snapshot);
    void showOverviewDetails(const QString& title, const QString& details);
    void updateProcessTree(const MemorySnapshot& snapshot);
    void updateZramTable(const MemorySnapshot& snapshot);
    void updateZramCards(const MemorySnapshot& snapshot);
    void updateZramPresentation();
    void scheduleZramPresentationUpdate();
    void scheduleProcessTreeUpdate();
    void applyProcessFilter();
    [[nodiscard]] const ProcessMemory* processForItem(const QTreeWidgetItem* item) const;
    void showProcessDetails(qint64 pid, std::uint64_t startTimeTicks, bool applicationOwner);
    void closeOutOfScopeProcessDetails(bool closeMissing = false);
    void updateProcessDetails();
    void updateTrackedWindows(QVector<WindowInfo> windows);
    void showProcessContextMenu(const QPoint& position);
    void terminateProcessItem(qint64 pid, std::uint64_t startTimeTicks, bool includeChildren, bool force,
                              const QString& applicationKey = QString());
    void checkAbnormalGrowthProtection(const MemorySnapshot& snapshot);
    void recordAbnormalProtectionAttempt(const ProcessMemory& process, std::uint64_t growthBytes,
                                        bool newProcess, bool terminated, const QString& failureDetails);
    void checkWarnings(const MemorySnapshot& snapshot);
    void showWarningNotification(const QString& title, const QString& message,
                                std::function<void(bool)> deliveryResult = {});
    void showSettings(bool focusProtection = false);
    void loadSettings();
    void saveSettings();
    void showAbout();
    void updateDynamicFonts();
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

    MemoryPieChart* memoryChart_ = nullptr;
    MemoryHistoryChart* historyChart_ = nullptr;
    QPushButton* refreshButton_ = nullptr;
    QPushButton* pauseButton_ = nullptr;
    QToolButton* protectionSettingsButton_ = nullptr;
    QLabel* samplingStateLabel_ = nullptr;
    QToolButton* protectionHistoryButton_ = nullptr;
    QToolButton* memoryNotice_ = nullptr;
    QLabel* physicalValue_ = nullptr;
    QLabel* physicalDetail_ = nullptr;
    QProgressBar* physicalProgress_ = nullptr;
    QLabel* swapValue_ = nullptr;
    QLabel* swapDetail_ = nullptr;
    QLabel* memoryDiskValue_ = nullptr;
    QLabel* memoryDiskDetail_ = nullptr;
    QLabel* pressureValue_ = nullptr;
    QLabel* pressureDetail_ = nullptr;
    QString overviewDetails_;
    QLabel* statusLabel_ = nullptr;
    QLabel* processScopeLabel_ = nullptr;
    QLabel* tableSummaryLabel_ = nullptr;
    QLabel* processAccountingLabel_ = nullptr;
    QLabel* processEmptyLabel_ = nullptr;
    QLabel* zramSummaryLabel_ = nullptr;
    QLineEdit* processFilter_ = nullptr;
    QTreeWidget* processTree_ = nullptr;
    QHash<QString, QTreeWidgetItem*> processItems_;
    QHash<QString, QPointer<ProcessDetailsDialog>> processDetails_;
    QHash<QString, bool> expansionBeforeSearch_;
    QString scrollAnchorBeforeSearch_;
    int scrollOffsetBeforeSearch_ = 0;
    int scrollPositionBeforeSearch_ = 0;
    QTableWidget* zramTable_ = nullptr;
    QStackedWidget* zramPresentation_ = nullptr;
    QWidget* zramCardsPage_ = nullptr;
    QWidget* zramCardsContainer_ = nullptr;
    QHash<QString, QWidget*> zramCardWidgets_;
    QHash<QString, QPushButton*> zramCardHeadings_;
    QHash<QString, QVector<QLabel*>> zramCardFields_;
    QLabel* zramCardsEmptyLabel_ = nullptr;
    bool zramPresentationSyncPending_ = false;
    WindowTracker* windowTracker_ = nullptr;
    QVector<WindowInfo> windows_;
    QSystemTrayIcon* trayIcon_ = nullptr;
    QAction* samplingTrayAction_ = nullptr;
    QTimer* refreshTimer_ = nullptr;
    QTimer* processTreeIdleTimer_ = nullptr;
    QFutureWatcher<MemorySnapshot>* refreshWatcher_ = nullptr;
    QSet<QString> warnedProcesses_;
    QHash<QString, std::uint64_t> pendingProcessWarningTokens_;
    std::optional<std::uint64_t> pendingAvailableWarningToken_;
    std::uint64_t warningNotificationSequence_ = 0;
    QStringList recentProtectionAttempts_;
    QString memoryNoticeDetails_;
    struct ProcessGrowthSample {
        std::uint64_t pssBytes = 0;
        std::uint64_t uid = 0;
        std::uint64_t startTimeTicks = 0;
        std::chrono::steady_clock::time_point collectionStartedAt{};
        std::uint64_t collectionBootTimeTicks = 0;
        std::uint64_t sampleSequence = 0;
        std::uint64_t pendingGrowthBytes = 0;
        std::chrono::steady_clock::time_point pendingSince{};
        std::uint64_t pendingSinceBootTimeTicks = 0;
        bool pendingFromNewProcess = false;
        bool terminationSent = false;
    };
    QHash<qint64, ProcessGrowthSample> processGrowthSamples_;
    std::uint64_t processGrowthSampleSequence_ = 0;
    std::chrono::steady_clock::time_point lastProcessGrowthStartedAt_{};
    std::uint64_t lastProcessGrowthBootTimeTicks_ = 0;
    std::function<MemorySnapshot()> protectionMemoryReader_ = []() { return MemorySampler::collectSystemMemory(); };
    std::function<std::optional<std::uint64_t>()> protectionBootTimeReader_;
    MemorySnapshot latestSnapshot_;
    int refreshIntervalMs_ = 1500;
    int defaultProcessScope_ = 0;
    int processWarningPercent_ = 30;
    int availableMemoryWarningMode_ = 0;
    int availableMemoryWarningPercent_ = 10;
    int availableMemoryWarningMiB_ = 1024;
    int abnormalGrowthPercent_ = 10;
    bool notificationsEnabled_ = true;
    bool abnormalProcessTerminationEnabled_ = false;
    bool availableMemoryWarningEnabled_ = false;
    bool availableMemoryWarningActive_ = false;
    bool closeToTray_ = true;
    bool hasSnapshot_ = false;
    bool refreshInFlight_ = false;
    bool samplingPaused_ = false;
    bool samplingControlStateKnown_ = false;
    bool samplingControlPaused_ = false;
    bool discardRefreshResult_ = false;
    bool pausedRefreshPending_ = false;
    bool processTreeUpdatePending_ = false;
    bool displayUpdatesDeferred_ = false;
    bool updatingProcessTree_ = false;
    bool searchActive_ = false;
    QByteArray savedWindowGeometry_;
    QByteArray savedSplitterState_;
};

} // namespace memonitor
