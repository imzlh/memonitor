#include "main_window.h"
#include "dialog_button_box.h"

#include "application_icon_resolver.h"
#include "memory_history_chart.h"
#include "memory_pie_chart.h"
#include "monitor_policy.h"
#include "process_details_dialog.h"
#include "window_chrome.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QBrush>
#include <QCloseEvent>
#include <QClipboard>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFile>
#include <QFormLayout>
#include <QFrame>
#include <QFont>
#include <QFontMetrics>
#include <QFuture>
#include <QHash>
#include <QHeaderView>
#include <QHideEvent>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QIcon>
#include <QItemSelectionModel>
#include <QKeySequence>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPalette>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QShortcut>
#include <QSettings>
#include <QShowEvent>
#include <QSet>
#include <QSizePolicy>
#include <QSpinBox>
#include <QStyle>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QSystemTrayIcon>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextDocument>
#include <QTextOption>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QVariant>
#include <QWidget>
#include <QWheelEvent>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <optional>
#include <tuple>
#include <utility>
#include <sys/types.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

namespace memonitor {
namespace {

constexpr int kProcessKindRole = Qt::UserRole + 10;
constexpr int kProcessPidRole = Qt::UserRole + 11;
constexpr int kProcessStartTimeRole = Qt::UserRole + 12;
constexpr int kProcessFilterMatchRole = Qt::UserRole + 13;
constexpr int kProcessIdentityRole = Qt::UserRole + 14;
constexpr int kApplicationOwnerPidRole = Qt::UserRole + 15;
constexpr int kMemoryShareRole = Qt::UserRole + 16;
constexpr int kHighMemoryRole = Qt::UserRole + 17;

enum class ProcessItemKind {
    Process,
    FilteredParent,
    Window,
    Application,
    ProcessGroup,
};

class ProcessFilterEdit final : public QLineEdit {
public:
    using QLineEdit::QLineEdit;

    void setActivateResultHandler(std::function<bool()> handler)
    {
        activateResultHandler_ = std::move(handler);
    }

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        const int key = event->key();
        const bool activatesResult = key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Down;
        const Qt::KeyboardModifiers modifiers = event->modifiers();
        const bool unmodified = modifiers == Qt::NoModifier
            || (key == Qt::Key_Enter && modifiers == Qt::KeypadModifier);
        if (activatesResult && unmodified
            && activateResultHandler_ && activateResultHandler_()) {
            event->accept();
            return;
        }
        QLineEdit::keyPressEvent(event);
    }

private:
    std::function<bool()> activateResultHandler_;
};

std::optional<std::uint64_t> currentBootTimeTicks()
{
    const long ticksPerSecond = ::sysconf(_SC_CLK_TCK);
    timespec bootTime{};
    if (ticksPerSecond <= 0 || ::clock_gettime(CLOCK_BOOTTIME, &bootTime) != 0 || bootTime.tv_sec < 0) {
        return std::nullopt;
    }
    constexpr std::uint64_t nanosecondsPerSecond = 1000000000U;
    const auto ticks = static_cast<std::uint64_t>(ticksPerSecond);
    const auto seconds = static_cast<std::uint64_t>(bootTime.tv_sec);
    if (ticks > nanosecondsPerSecond
        || seconds > (std::numeric_limits<std::uint64_t>::max() - ticks) / ticks) {
        return std::nullopt;
    }
    return seconds * ticks
        + static_cast<std::uint64_t>(bootTime.tv_nsec) * ticks / nanosecondsPerSecond;
}

std::optional<std::uint64_t> maximumBootTimeDeltaTicks(std::chrono::milliseconds maximumAge)
{
    const long ticksPerSecond = ::sysconf(_SC_CLK_TCK);
    if (ticksPerSecond <= 0 || maximumAge.count() < 0) {
        return std::nullopt;
    }
    const auto ticks = static_cast<std::uint64_t>(ticksPerSecond);
    const auto milliseconds = static_cast<std::uint64_t>(maximumAge.count());
    if (milliseconds > std::numeric_limits<std::uint64_t>::max() / ticks) {
        return std::nullopt;
    }
    const auto numerator = milliseconds * ticks;
    if (numerator > std::numeric_limits<std::uint64_t>::max() - 999U) {
        return std::nullopt;
    }
    return numerator / 1000U + (numerator % 1000U != 0 ? 1U : 0U);
}

bool withinBootTimeWindow(std::uint64_t started, std::uint64_t ended,
                          std::chrono::milliseconds maximumAge)
{
    const auto maximumDelta = maximumBootTimeDeltaTicks(maximumAge);
    return maximumDelta.has_value() && memonitor::withinBootTimeWindow(started, ended, *maximumDelta);
}

std::optional<std::uint64_t> bootTimeDeadline(std::uint64_t started,
                                              std::chrono::milliseconds maximumAge)
{
    const auto maximumDelta = maximumBootTimeDeltaTicks(maximumAge);
    if (started == 0 || !maximumDelta.has_value()
        || started > std::numeric_limits<std::uint64_t>::max() - *maximumDelta) {
        return std::nullopt;
    }
    return started + *maximumDelta;
}

bool sampleGapIsValid(std::chrono::steady_clock::time_point previous,
                      std::uint64_t previousBootTimeTicks,
                      std::chrono::steady_clock::time_point current,
                      std::uint64_t currentBootTimeTicks,
                      std::chrono::milliseconds maximumGap)
{
    if (previousBootTimeTicks != 0 && currentBootTimeTicks != 0) {
        return withinBootTimeWindow(previousBootTimeTicks, currentBootTimeTicks, maximumGap)
            && currentBootTimeTicks > previousBootTimeTicks;
    }
    return current > previous && withinProtectionWindow(previous, current, maximumGap);
}

bool isTreeItemVisible(const QTreeWidgetItem* item)
{
    if (item == nullptr || item->isHidden()) {
        return false;
    }
    for (const QTreeWidgetItem* parent = item->parent(); parent != nullptr; parent = parent->parent()) {
        if (parent->isHidden() || !parent->isExpanded()) {
            return false;
        }
    }
    return true;
}

QColor processWarningColor(const QPalette& palette)
{
    return palette.color(QPalette::Base).lightness() < 128
        ? QColor(255, 190, 190) : QColor(145, 30, 35);
}

QVariant numericData(std::uint64_t value)
{
    return QVariant::fromValue<qulonglong>(static_cast<qulonglong>(value));
}

int boundedSetting(const QSettings& settings, const QString& key, int fallback, int minimum, int maximum)
{
    bool valid = false;
    const qlonglong value = settings.value(key, fallback).toLongLong(&valid);
    return valid ? static_cast<int>(std::clamp(value, static_cast<qlonglong>(minimum),
                                             static_cast<qlonglong>(maximum))) : fallback;
}

QString formatBytes(std::uint64_t bytes)
{
    static const QStringList units{QStringLiteral("B"), QStringLiteral("KiB"), QStringLiteral("MiB"), QStringLiteral("GiB"), QStringLiteral("TiB")};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit + 1 < units.size()) {
        value /= 1024.0;
        ++unit;
    }
    const int decimals = unit == 0 ? 0 : (value >= 100.0 ? 0 : (value >= 10.0 ? 1 : 2));
    return QStringLiteral("%1 %2").arg(QString::number(value, 'f', decimals), units.at(unit));
}

QString formatPercent(std::uint64_t value, std::uint64_t total)
{
    if (total == 0) {
        return QStringLiteral("--");
    }
    const double percent = static_cast<double>(value) * 100.0 / static_cast<double>(total);
    return QStringLiteral("%1%").arg(QString::number(percent, 'f', percent >= 10.0 ? 1 : 2));
}

QString formatMemoryValue(std::uint64_t bytes, bool exact)
{
    return exact ? formatBytes(bytes) : QStringLiteral("≈ %1").arg(formatBytes(bytes));
}

QString processUserLabel(const ProcessMemory& process)
{
    if (process.uid == std::numeric_limits<std::uint64_t>::max()) {
        return QStringLiteral("UID 不可读");
    }
    if (!process.userName.isEmpty()) {
        return process.userName;
    }
    return QStringLiteral("UID %1").arg(process.uid);
}

bool searchFieldsContain(const QStringList& fields, const QString& filter)
{
    if (filter.contains(QLatin1Char('\n'))) {
        return fields.join(QLatin1Char('\n')).contains(filter, Qt::CaseInsensitive);
    }
    return std::any_of(fields.cbegin(), fields.cend(), [&filter](const QString& field) {
        return field.contains(filter, Qt::CaseInsensitive);
    });
}

QString tooltipText(const QString& text)
{
    const QString escaped = text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br/>"));
    return QStringLiteral("<qt>%1</qt>").arg(escaped);
}

QString processUserToolTip(const ProcessMemory& process)
{
    QString user = processUserLabel(process);
    if (process.uid != std::numeric_limits<std::uint64_t>::max() && !process.userName.isEmpty()) {
        user += QStringLiteral(" · UID %1").arg(process.uid);
    }
    return tooltipText(QStringLiteral("用户：%1\n命令行：%2").arg(user, process.command));
}

struct ProcessUserSummary {
    QHash<qulonglong, QString> namesByUid;
    int unreadableProcessCount = 0;

    void add(const ProcessMemory& process)
    {
        if (process.uid == std::numeric_limits<std::uint64_t>::max()) {
            ++unreadableProcessCount;
            return;
        }
        const qulonglong uid = static_cast<qulonglong>(process.uid);
        const auto existing = namesByUid.constFind(uid);
        if (!process.userName.isEmpty()
            && (existing == namesByUid.cend() || existing.value().isEmpty() || process.userName < existing.value())) {
            namesByUid.insert(uid, process.userName);
        } else if (existing == namesByUid.cend()) {
            namesByUid.insert(uid, QString());
        }
    }

    [[nodiscard]] QString displayLabel() const
    {
        if (namesByUid.isEmpty()) {
            return unreadableProcessCount == 0 ? QString() : QStringLiteral("UID 不可读");
        }
        if (unreadableProcessCount > 0) {
            return QStringLiteral("%1 个可读 UID，%2 个不可读")
                .arg(namesByUid.size()).arg(unreadableProcessCount);
        }
        if (namesByUid.size() > 1) {
            return QStringLiteral("多个用户（%1）").arg(namesByUid.size());
        }
        const auto user = namesByUid.constBegin();
        return user.value().isEmpty() ? QStringLiteral("UID %1").arg(user.key()) : user.value();
    }

    [[nodiscard]] QString toolTip() const
    {
        constexpr int maximumListedUsers = 20;
        QVector<qulonglong> userIds;
        userIds.reserve(namesByUid.size());
        for (auto iterator = namesByUid.cbegin(); iterator != namesByUid.cend(); ++iterator) {
            userIds.push_back(iterator.key());
        }
        std::sort(userIds.begin(), userIds.end());
        QStringList names;
        const qsizetype listedUsers = std::min<qsizetype>(maximumListedUsers, userIds.size());
        names.reserve(listedUsers);
        for (qsizetype index = 0; index < listedUsers; ++index) {
            const qulonglong uid = userIds.at(index);
            const QString name = namesByUid.value(uid);
            names.push_back(name.isEmpty() ? QStringLiteral("UID %1").arg(uid)
                                           : QStringLiteral("%1 · UID %2").arg(name, QString::number(uid)));
        }
        QString details = names.isEmpty() ? QString() : QStringLiteral("组内可读 UID：\n%1").arg(names.join(QLatin1Char('\n')));
        if (userIds.size() > listedUsers) {
            if (!details.isEmpty()) {
                details += QLatin1Char('\n');
            }
            details += QStringLiteral("另有 %1 个 UID；展开进程行查看完整成员。")
                           .arg(userIds.size() - listedUsers);
        }
        if (unreadableProcessCount > 0) {
            if (!details.isEmpty()) {
                details += QLatin1Char('\n');
            }
            details += QStringLiteral("%1 个进程的 UID 不可读").arg(unreadableProcessCount);
        }
        return tooltipText(details);
    }
};

template<typename Control>
class FocusedWheelControl final : public Control {
public:
    explicit FocusedWheelControl(QWidget* parent)
        : Control(parent)
    {
        this->setFocusPolicy(Qt::StrongFocus);
    }

protected:
    void wheelEvent(QWheelEvent* event) override
    {
        if (this->hasFocus()) {
            Control::wheelEvent(event);
        } else {
            event->ignore();
        }
    }
};

class NumericTableItem final : public QTableWidgetItem {
public:
    explicit NumericTableItem(const QString& text, std::uint64_t value)
        : QTableWidgetItem(text)
    {
        setData(Qt::UserRole, numericData(value));
        setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }

    bool operator<(const QTableWidgetItem& other) const override
    {
        return data(Qt::UserRole).toULongLong() < other.data(Qt::UserRole).toULongLong();
    }
};

class ZramTableWidget final : public QTableWidget {
public:
    explicit ZramTableWidget(QWidget* parent)
        : QTableWidget(0, 7, parent)
    {
    }

    QSize minimumSizeHint() const override
    {
        QSize minimum = QTableWidget::minimumSizeHint();
        const int rowHeight = std::max(verticalHeader()->minimumSectionSize(), sizeHintForRow(0));
        minimum.setHeight(std::max(120, horizontalHeader()->sizeHint().height() + rowHeight
                                          + horizontalScrollBar()->sizeHint().height() + 2 * frameWidth()));
        return minimum;
    }

    void updateMinimumColumnWidth()
    {
        int minimumWidth = fontMetrics().horizontalAdvance(QStringLiteral("999.9 MiB")) + 12;
        QFont headerFont = horizontalHeader()->font();
        headerFont.setBold(true);
        const QFontMetrics headerMetrics(headerFont);
        for (int column = 0; column < columnCount(); ++column) {
            if (const auto* item = horizontalHeaderItem(column); item != nullptr) {
                minimumWidth = std::max(minimumWidth, headerMetrics.horizontalAdvance(item->text()) + 12);
            }
        }
        horizontalHeader()->setMinimumSectionSize(minimumWidth);
    }

    int requiredContentWidth() const
    {
        int requiredWidth = 2 * frameWidth();
        for (int column = 0; column < columnCount(); ++column) {
            int columnWidth = std::max(horizontalHeader()->minimumSectionSize(),
                                       horizontalHeader()->sectionSizeHint(column));
            for (int row = 0; row < rowCount(); ++row) {
                if (const QTableWidgetItem* cell = item(row, column); cell != nullptr) {
                    columnWidth = std::max(columnWidth,
                        fontMetrics().horizontalAdvance(cell->text()) + 16);
                }
            }
            requiredWidth += columnWidth;
        }
        return requiredWidth;
    }

protected:
    void changeEvent(QEvent* event) override
    {
        QTableWidget::changeEvent(event);
        if (event->type() == QEvent::FontChange || event->type() == QEvent::ApplicationFontChange
            || event->type() == QEvent::StyleChange) {
            updateMinimumColumnWidth();
            updateGeometry();
        }
    }
};

class ProcessTreeItem final : public QTreeWidgetItem {
public:
    explicit ProcessTreeItem(QTreeWidget* parent)
        : QTreeWidgetItem(parent)
    {
    }

    explicit ProcessTreeItem(QTreeWidgetItem* parent)
        : QTreeWidgetItem(parent)
    {
    }

    void setProcessToolTips(const ProcessMemory* process)
    {
        const bool changed = process == nullptr ? tooltipProcess_.has_value()
            : !tooltipProcess_ || tooltipProcess_->name != process->name
                || tooltipProcess_->command != process->command || tooltipProcess_->pid != process->pid
                || tooltipProcess_->ppid != process->ppid || tooltipProcess_->uid != process->uid
                || tooltipProcess_->userName != process->userName || tooltipProcess_->pssExact != process->pssExact;
        if (!changed) {
            return;
        }
        if (process == nullptr) {
            tooltipProcess_.reset();
        } else {
            tooltipProcess_ = *process;
        }
        emitDataChanged();
    }

    QVariant data(int column, int role) const override
    {
        if (role == Qt::ToolTipRole && tooltipProcess_) {
            const ProcessMemory& process = *tooltipProcess_;
            if (column == 0) {
                return tooltipText(QStringLiteral("%1\nPID %2  ·  PPID %3\n%4%5")
                                       .arg(process.name, QString::number(process.pid), QString::number(process.ppid),
                                            process.command,
                                            process.pssExact ? QString() : QStringLiteral("\nPSS 为近似值，未用于告警")));
            }
            if (column == 5) {
                return processUserToolTip(process);
            }
        }
        return QTreeWidgetItem::data(column, role);
    }

    bool operator<(const QTreeWidgetItem& other) const override
    {
        const int column = treeWidget() == nullptr ? 0 : treeWidget()->sortColumn();
        if (column >= 1 && column <= 4) {
            const qulonglong value = data(column, Qt::UserRole).toULongLong();
            const qulonglong otherValue = other.data(column, Qt::UserRole).toULongLong();
            if (value != otherValue) {
                return value < otherValue;
            }
        }
        const int textOrder = text(column).localeAwareCompare(other.text(column));
        if (textOrder != 0) {
            return textOrder < 0;
        }
        return data(0, kProcessIdentityRole).toString()
            < other.data(0, kProcessIdentityRole).toString();
    }

private:
    std::optional<ProcessMemory> tooltipProcess_;
};

class OverviewScrollArea final : public QScrollArea {
public:
    explicit OverviewScrollArea(QWidget* parent)
        : QScrollArea(parent)
    {
        viewport()->installEventFilter(this);
    }

    void setOverview(QWidget* overview, MemoryPieChart* chart, QVBoxLayout* metricsLayout)
    {
        chart_ = chart;
        metricsLayout_ = metricsLayout;
        setWidget(overview);
        overview->installEventFilter(this);
        scheduleChartLayout();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if ((watched == viewport() && event->type() == QEvent::Resize)
            || (watched == widget() && event->type() == QEvent::LayoutRequest)) {
            scheduleChartLayout();
        }
        return QScrollArea::eventFilter(watched, event);
    }

private:
    void scheduleChartLayout()
    {
        if (layoutPending_) {
            return;
        }
        layoutPending_ = true;
        QTimer::singleShot(0, this, [this]() {
            layoutPending_ = false;
            if (chart_ == nullptr || widget() == nullptr || widget()->layout() == nullptr) {
                return;
            }
            QLayout* layout = widget()->layout();
            const QMargins margins = layout->contentsMargins();
            const auto visibleGaps = [](QLayout* itemLayout) {
                int visibleItems = 0;
                for (int index = 0; index < itemLayout->count(); ++index) {
                    if (!itemLayout->itemAt(index)->isEmpty()) {
                        ++visibleItems;
                    }
                }
                return std::max(0, visibleItems - 1);
            };
            const int sectionGaps = visibleGaps(layout);
            const int metricGaps = visibleGaps(metricsLayout_);
            constexpr int baseSectionSpacing = 16;
            constexpr int baseMetricSpacing = 16;
            constexpr int baseVerticalMargin = 8;
            const auto heightWithoutChart = [layout, sectionGaps, metricGaps, baseMetricSpacing,
                                             baseSectionSpacing, baseVerticalMargin, this](int contentWidth) {
                int otherHeight = 2 * baseVerticalMargin;
                for (int index = 0; index < layout->count(); ++index) {
                    QLayoutItem* item = layout->itemAt(index);
                    if (item->isEmpty()) {
                        continue;
                    }
                    if (item->widget() != chart_) {
                        const int preferredHeight = item->hasHeightForWidth()
                            ? item->heightForWidth(contentWidth) : item->sizeHint().height();
                        int itemHeight = std::max(item->minimumSize().height(), preferredHeight);
                        if (item->layout() == metricsLayout_) {
                            itemHeight -= metricGaps * (metricsLayout_->spacing() - baseMetricSpacing);
                        }
                        otherHeight += itemHeight;
                    }
                }
                return otherHeight + sectionGaps * baseSectionSpacing;
            };
            QSize available = maximumViewportSize();
            int contentWidth = std::max(1, available.width() - margins.left() - margins.right());
            int otherHeight = heightWithoutChart(contentWidth);
            const int spacingStepHeight = 4 + sectionGaps * 4 + metricGaps * 3;
            const int fullChartHeight = chart_->heightForWidth(contentWidth, -1);
            const int spacingRoom = available.height() - otherHeight - fullChartHeight;
            const int requestedSpacingSteps = spacingRoom >= 0
                ? spacingRoom / spacingStepHeight
                : -1 - ((-1 - spacingRoom) / spacingStepHeight);
            const int spacingSteps = std::clamp(requestedSpacingSteps, -2, 2);
            const int verticalMargin = baseVerticalMargin + spacingSteps * 2;
            if (margins.top() != verticalMargin || margins.bottom() != verticalMargin) {
                layout->setContentsMargins(margins.left(), verticalMargin, margins.right(), verticalMargin);
            }
            const int sectionSpacing = baseSectionSpacing + spacingSteps * 4;
            if (layout->spacing() != sectionSpacing) {
                layout->setSpacing(sectionSpacing);
            }
            const int metricSpacing = baseMetricSpacing + spacingSteps * 3;
            if (metricsLayout_->spacing() != metricSpacing) {
                metricsLayout_->setSpacing(metricSpacing);
            }
            otherHeight += spacingSteps * spacingStepHeight;
            const int candidateHeight = std::max(0, available.height() - otherHeight);
            const bool fitsWithoutScrolling = otherHeight + chart_->heightForWidth(contentWidth, candidateHeight)
                <= available.height();
            const auto scrollPolicy = fitsWithoutScrolling ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded;
            if (verticalScrollBarPolicy() != scrollPolicy) {
                setVerticalScrollBarPolicy(scrollPolicy);
            }
            if (!fitsWithoutScrolling) {
                available = viewport()->size();
                contentWidth = std::max(1, available.width() - margins.left() - margins.right());
                otherHeight = heightWithoutChart(contentWidth);
            }
            chart_->setAvailableHeight(std::max(0, available.height() - otherHeight));
        });
    }

    MemoryPieChart* chart_ = nullptr;
    QVBoxLayout* metricsLayout_ = nullptr;
    bool layoutPending_ = false;
};

class OverviewHeadingLayout final : public QBoxLayout {
public:
    OverviewHeadingLayout(QLabel* title, QWidget* action, QWidget* parent,
                          Qt::Alignment actionAlignment = Qt::AlignLeft)
        : QBoxLayout(QBoxLayout::LeftToRight, parent)
        , title_(title)
        , action_(action)
    {
        setContentsMargins(0, 0, 0, 0);
        addWidget(title_, 1, Qt::AlignVCenter);
        addWidget(action_, 0, actionAlignment | Qt::AlignVCenter);
    }

    QSize sizeHint() const override
    {
        const int preferredWidth = rowWidth();
        return {preferredWidth, heightForWidth(preferredWidth)};
    }

    QSize minimumSize() const override
    {
        const QSize titleMinimum = title_->minimumSizeHint();
        const QSize actionMinimum = action_->isHidden() ? QSize(0, 0) : action_->minimumSizeHint();
        return {std::max(titleMinimum.width(), actionMinimum.width()),
                std::max(titleMinimum.height(), actionMinimum.height())};
    }

    bool hasHeightForWidth() const override
    {
        return true;
    }

    int heightForWidth(int availableWidth) const override
    {
        const bool stacked = availableWidth < rowWidth();
        const int actionWidth = action_->isHidden() ? 0
            : std::min(std::max(1, availableWidth), action_->sizeHint().width());
        const int titleWidth = stacked || action_->isHidden() ? availableWidth
            : availableWidth - actionWidth - spacing();
        const int titleHeight = title_->hasHeightForWidth()
            ? std::max(title_->minimumSizeHint().height(), title_->heightForWidth(std::max(1, titleWidth)))
            : title_->sizeHint().height();
        if (action_->isHidden()) {
            return titleHeight;
        }
        const int actionHeight = action_->hasHeightForWidth()
            ? action_->heightForWidth(actionWidth) : action_->sizeHint().height();
        return stacked ? titleHeight + spacing() + actionHeight : std::max(titleHeight, actionHeight);
    }

    int minimumHeightForWidth(int availableWidth) const override
    {
        return heightForWidth(availableWidth);
    }

    void setGeometry(const QRect& rect) override
    {
        const bool stacked = rect.width() < rowWidth();
        const auto requestedDirection = stacked ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
        if (direction() != requestedDirection) {
            setDirection(requestedDirection);
            setStretch(0, stacked ? 0 : 1);
        }
        QBoxLayout::setGeometry(rect);
    }

private:
    int rowWidth() const
    {
        return title_->sizeHint().width()
            + (action_->isHidden() ? 0 : action_->sizeHint().width() + spacing());
    }

    QLabel* title_;
    QWidget* action_;
};

class OverviewHeadingWidget final : public QWidget {
public:
    OverviewHeadingWidget(QLabel* title, QWidget* action, QWidget* parent)
        : QWidget(parent)
    {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        new OverviewHeadingLayout(title, action, this);
    }
};

class ProcessHeadingWidget final : public QWidget {
public:
    ProcessHeadingWidget(QLabel* scope, QLabel* summary, QWidget* parent)
        : QWidget(parent)
        , scope_(scope)
        , summary_(summary)
        , layout_(new QBoxLayout(QBoxLayout::LeftToRight, this))
    {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        layout_->setContentsMargins(0, 0, 0, 0);
        layout_->setSpacing(12);
        layout_->addWidget(scope, 0, Qt::AlignVCenter);
        layout_->addWidget(summary, 1);
    }

    [[nodiscard]] int preferredRowWidth() const
    {
        return scope_->fontMetrics().horizontalAdvance(scope_->text())
            + summary_->fontMetrics().horizontalAdvance(summary_->text()) + layout_->spacing();
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        updateWrapping();
    }

    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::LayoutRequest) {
            updateWrapping();
        }
        return QWidget::event(event);
    }

private:
    void updateWrapping()
    {
        const auto direction = width() < preferredRowWidth() ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
        if (layout_->direction() != direction) {
            layout_->setDirection(direction);
            updateGeometry();
        }
    }

    QLabel* scope_;
    QLabel* summary_;
    QBoxLayout* layout_;
};

class ProcessHeaderWidget final : public QWidget {
public:
    ProcessHeaderWidget(ProcessHeadingWidget* heading, QWidget* search, QWidget* parent)
        : QWidget(parent)
        , heading_(heading)
        , search_(search)
        , layout_(new QBoxLayout(QBoxLayout::LeftToRight, this))
    {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        layout_->setContentsMargins(0, 0, 0, 0);
        layout_->setSpacing(12);
        layout_->addWidget(heading, 1);
        layout_->addWidget(search);
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        updateWrapping();
    }

    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::LayoutRequest) {
            updateWrapping();
        }
        return QWidget::event(event);
    }

private:
    void updateWrapping()
    {
        const int rowWidth = heading_->preferredRowWidth() + search_->sizeHint().width() + layout_->spacing();
        const auto direction = width() < rowWidth ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
        if (layout_->direction() != direction) {
            layout_->setDirection(direction);
            updateGeometry();
        }
    }

    ProcessHeadingWidget* heading_;
    QWidget* search_;
    QBoxLayout* layout_;
};

class ProcessTreeWidget final : public QTreeWidget {
public:
    explicit ProcessTreeWidget(QWidget* parent)
        : QTreeWidget(parent)
    {
        connect(header(), &QHeaderView::sortIndicatorChanged, this,
                [this](int, Qt::SortOrder) { updateSortDescription(); });
        connect(header(), &QHeaderView::sectionResized, this, [this](int section) {
            if (section >= 0 && section < static_cast<int>(manuallySizedColumns_.size())
                && columnsInitialized_ && !resizingName_ && !updatingColumnMetrics_) {
                if (!isColumnHidden(section)) {
                    manuallySizedColumns_[static_cast<std::size_t>(section)] = true;
                }
                resizeNameColumn();
            }
        });
    }

    void initializeColumnMetrics()
    {
        columnsInitialized_ = true;
        updateColumnMetrics();
    }

    void setUserColumnRelevant(bool relevant)
    {
        if (userColumnRelevant_ != relevant) {
            userColumnRelevant_ = relevant;
            resizeNameColumn();
            updateSortDescription();
        }
    }

    void setSortDescriptionLabel(QLabel* label)
    {
        sortDescriptionLabel_ = label;
        updateSortDescription();
    }

    void setEmptyStateLabel(QLabel* label)
    {
        emptyStateLabel_ = label;
        updateEmptyStateMinimumHeight();
    }

    void updateEmptyStateMinimumHeight()
    {
        int requiredHeight = 120;
        if (emptyStateLabel_ != nullptr && !emptyStateLabel_->isHidden()) {
            const auto* emptyLayout = viewport()->layout();
            const int contentHeight = emptyLayout->totalHeightForWidth(viewport()->width());
            const int scrollBarHeight = horizontalScrollBar()->isHidden()
                ? 0 : horizontalScrollBar()->sizeHint().height();
            requiredHeight = std::max(requiredHeight,
                                      header()->height() + contentHeight + scrollBarHeight + 2 * frameWidth());
        }
        if (minimumHeight() != requiredHeight) {
            setMinimumHeight(requiredHeight);
        }
    }

protected:
    bool event(QEvent* event) override
    {
        return handleKeyboardContextMenu(event) || QTreeWidget::event(event);
    }

    bool viewportEvent(QEvent* event) override
    {
        const bool handled = handleKeyboardContextMenu(event) || QTreeWidget::viewportEvent(event);
        if (event->type() == QEvent::LayoutRequest || event->type() == QEvent::Resize) {
            updateEmptyStateMinimumHeight();
        }
        return handled;
    }

    void changeEvent(QEvent* event) override
    {
        if (event->type() == QEvent::FontChange || event->type() == QEvent::ApplicationFontChange
            || event->type() == QEvent::StyleChange) {
            const bool alreadyUpdating = std::exchange(updatingColumnMetrics_, true);
            QTreeWidget::changeEvent(event);
            updatingColumnMetrics_ = alreadyUpdating;
            if (columnsInitialized_) {
                updateColumnMetrics();
            }
            updateEmptyStateMinimumHeight();
            return;
        }
        QTreeWidget::changeEvent(event);
        if (event->type() != QEvent::PaletteChange) {
            return;
        }
        const QBrush warningForeground(processWarningColor(palette()));
        const QBrush filteredForeground(palette().color(QPalette::PlaceholderText));
        for (QTreeWidgetItemIterator iterator(this); *iterator != nullptr; ++iterator) {
            QTreeWidgetItem* item = *iterator;
            const bool filteredParent = item->data(0, kProcessKindRole).toInt()
                == static_cast<int>(ProcessItemKind::FilteredParent);
            if (!filteredParent && !item->data(0, kHighMemoryRole).toBool()) {
                continue;
            }
            const QBrush foreground = filteredParent ? filteredForeground : warningForeground;
            item->setForeground(0, foreground);
            item->setForeground(2, foreground);
        }
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QTreeWidget::resizeEvent(event);
        resizeNameColumn();
    }

private:
    bool handleKeyboardContextMenu(QEvent* event)
    {
        if (event->type() != QEvent::ContextMenu
            || static_cast<QContextMenuEvent*>(event)->reason() != QContextMenuEvent::Keyboard) {
            return false;
        }
        event->accept();
        QTreeWidgetItem* item = currentItem();
        if (isTreeItemVisible(item)) {
            scrollToItem(item);
            const QRect itemRect = visualItemRect(item).intersected(viewport()->rect());
            if (!itemRect.isEmpty()) {
                emit customContextMenuRequested(itemRect.center());
            }
        }
        return true;
    }

    void updateColumnMetrics()
    {
        if (updatingColumnMetrics_) {
            return;
        }
        updatingColumnMetrics_ = true;
        header()->setMinimumHeight(std::max(fontMetrics().height(), header()->fontMetrics().height()) + 16);
        const QFontMetrics metrics(font());
        for (int column = 1; column < std::min(columnCount(), static_cast<int>(manuallySizedColumns_.size())); ++column) {
            const QString sample = column == 1 ? QStringLiteral("99 个进程")
                : column == 5 ? QStringLiteral("用户名") : QStringLiteral("999.9 MiB");
            const int width = std::max(metrics.horizontalAdvance(sample) + 16, header()->sectionSizeHint(column));
            const auto index = static_cast<std::size_t>(column);
            if (!manuallySizedColumns_[index]) {
                setColumnWidth(column, width);
            }
        }
        updatingColumnMetrics_ = false;
        resizeNameColumn();
    }

    void updateSortDescription()
    {
        if (sortDescriptionLabel_ == nullptr) {
            return;
        }
        const int column = header()->sortIndicatorSection();
        if (column < 0 || column >= columnCount()) {
            return;
        }
        const QString columnName = headerItem()->text(column);
        const QString order = header()->sortIndicatorOrder() == Qt::DescendingOrder
            ? QStringLiteral("降序") : QStringLiteral("升序");
        const QString visibility = isColumnHidden(column)
            ? column == 5 && !userColumnRelevant_
                ? QStringLiteral("此列在我的进程范围隐藏，行顺序仍依据该列。")
                : QStringLiteral("此列在窄窗口中隐藏，行顺序仍依据该列。")
            : QStringLiteral("点击表头可更改排序。");
        const QString description = QStringLiteral("列表当前按“%1”%2排列。%3")
                                        .arg(columnName, order, visibility);
        sortDescriptionLabel_->setToolTip(description);
        sortDescriptionLabel_->setAccessibleDescription(description);
    }

    void resizeNameColumn()
    {
        if (resizingName_) {
            return;
        }
        resizingName_ = true;
        const bool compact = viewport()->width() < 620;
        if (columnCount() >= 6
            && (compactColumns_ != compact || isColumnHidden(5) != (compact || !userColumnRelevant_))) {
            compactColumns_ = compact;
            setColumnHidden(4, compact);
            setColumnHidden(5, compact || !userColumnRelevant_);
            if (!compact && columnsInitialized_) {
                updateColumnMetrics();
            }
            updateSortDescription();
        }
        int available = viewport()->width();
        for (int column = 1; column < columnCount(); ++column) {
            if (!isColumnHidden(column)) {
                available -= columnWidth(column);
            }
        }
        const int minimumNameWidth = compact ? 120
            : fontMetrics().horizontalAdvance(QStringLiteral("应用窗口标题与所属进程")) + 64;
        if (!manuallySizedColumns_[0]) {
            setColumnWidth(0, std::max(minimumNameWidth, available));
        }
        resizingName_ = false;
    }

    bool resizingName_ = false;
    bool compactColumns_ = false;
    bool userColumnRelevant_ = true;
    bool updatingColumnMetrics_ = false;
    bool columnsInitialized_ = false;
    std::array<bool, 6> manuallySizedColumns_{};
    QLabel* sortDescriptionLabel_ = nullptr;
    QLabel* emptyStateLabel_ = nullptr;
};

class MemoryUsageDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QStyledItemDelegate::paint(painter, option, index);
        const double share = std::clamp(index.data(kMemoryShareRole).toDouble(), 0.0, 1.0);
        if (share <= 0.0) {
            return;
        }
        const QRectF track = option.rect.adjusted(4, option.rect.height() - 3, -4, -1);
        QColor color = option.palette.color(option.state & QStyle::State_Selected
                                                ? QPalette::HighlightedText : QPalette::Highlight);
        color.setAlpha(160);
        painter->save();
        painter->setClipRect(option.rect);
        painter->setPen(Qt::NoPen);
        painter->setBrush(color);
        painter->drawRoundedRect(QRectF(track.left(), track.top(),
                                       std::max(2.0, track.width() * share), track.height()), 1.0, 1.0);
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(std::max(size.height(), option.fontMetrics.height() + 12));
        return size;
    }
};

void setNumericItem(QTableWidget* table, int row, int column, const QString& text, std::uint64_t value)
{
    auto* item = dynamic_cast<NumericTableItem*>(table->item(row, column));
    if (item == nullptr) {
        table->setItem(row, column, new NumericTableItem(text, value));
    } else {
        item->setText(text);
        item->setData(Qt::UserRole, numericData(value));
    }
}

void setTextItem(QTableWidget* table, int row, int column, const QString& text)
{
    QTableWidgetItem* item = table->item(row, column);
    if (item == nullptr) {
        item = new QTableWidgetItem(text);
        table->setItem(row, column, item);
    } else {
        item->setText(text);
        item->setData(Qt::UserRole, QVariant());
    }
    item->setTextAlignment(column < 2 ? Qt::AlignLeft | Qt::AlignVCenter
                                     : Qt::AlignRight | Qt::AlignVCenter);
}

void setNumericItem(QTreeWidgetItem* item, int column, const QString& text, std::uint64_t value)
{
    item->setText(column, text);
    item->setData(column, Qt::UserRole, numericData(value));
    item->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
}

QString processIdentity(qint64 pid, std::uint64_t startTime)
{
    return QStringLiteral("%1:%2").arg(pid).arg(startTime);
}

QString applicationKeyForWindow(const WindowInfo& window,
                                const QHash<qint64, const ProcessMemory*>& processesByPid)
{
    const ProcessMemory* process = processesByPid.value(window.pid, nullptr);
    return process == nullptr ? QStringLiteral("pid:%1").arg(window.pid)
                              : QStringLiteral("window-process:%1")
                                    .arg(processIdentity(process->pid, process->startTimeTicks));
}

bool openProcessIdentityFile(QFile& file, int* openError)
{
    if (openError != nullptr) {
        *openError = 0;
    }
    const QByteArray encodedPath = QFile::encodeName(file.fileName());
    const int descriptor = ::open(encodedPath.constData(), O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) {
        if (openError != nullptr) {
            *openError = errno;
        }
        return false;
    }
    if (!file.open(descriptor, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        ::close(descriptor);
        return false;
    }
    return true;
}

bool readProcessStartTime(qint64 pid, std::uint64_t& startTime, int* openError = nullptr)
{
    QFile statFile(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!openProcessIdentityFile(statFile, openError)) {
        return false;
    }
    const QByteArray stat = statFile.readAll();
    const qsizetype closingName = stat.lastIndexOf(')');
    if (closingName < 0) {
        return false;
    }
    const QList<QByteArray> fields = stat.mid(closingName + 1).simplified().split(' ');
    if (fields.size() <= 19) {
        return false;
    }
    bool ok = false;
    const std::uint64_t parsed = fields.at(19).toULongLong(&ok);
    if (!ok) {
        return false;
    }
    startTime = parsed;
    return true;
}

bool readProcessUids(qint64 pid, std::array<std::uint64_t, 4>& uids, int* openError = nullptr)
{
    QFile statusFile(QStringLiteral("/proc/%1/status").arg(pid));
    if (!openProcessIdentityFile(statusFile, openError)) {
        return false;
    }

    for (;;) {
        const QByteArray line = statusFile.readLine();
        if (line.isEmpty()) {
            return false;
        }
        if (!line.startsWith("Uid:")) {
            continue;
        }
        const QList<QByteArray> values = line.mid(4).simplified().split(' ');
        if (values.size() != static_cast<qsizetype>(uids.size())) {
            return false;
        }
        for (std::size_t index = 0; index < uids.size(); ++index) {
            bool ok = false;
            uids[index] = values.at(static_cast<qsizetype>(index)).toULongLong(&ok);
            if (!ok) {
                return false;
            }
        }
        return true;
    }
}

bool sendSignalToProcess(qint64 pid, std::uint64_t startTime, int signal, QString& error,
                         std::optional<std::uint64_t> expectedUid = std::nullopt,
                         std::optional<std::chrono::steady_clock::time_point> deadline = std::nullopt,
                         std::optional<std::uint64_t> bootDeadline = std::nullopt,
                         std::function<std::optional<std::uint64_t>()> bootTimeReader = {},
                         bool* retryableFailure = nullptr)
{
    if (retryableFailure != nullptr) {
        *retryableFailure = false;
    }
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    const auto reportSystemError = [&](int systemError) {
        error = QStringLiteral("PID %1: %2").arg(pid).arg(QString::fromLocal8Bit(std::strerror(systemError)));
        if (retryableFailure != nullptr) {
            *retryableFailure = systemError == EMFILE || systemError == ENFILE || systemError == ENOMEM
                || systemError == EAGAIN || systemError == EINTR;
        }
    };
    if (pid <= 0 || pid > std::numeric_limits<pid_t>::max()) {
        error = QStringLiteral("无效 PID，未发送信号");
        return false;
    }
    const long rawPidFd = ::syscall(SYS_pidfd_open, static_cast<pid_t>(pid), 0U);
    if (rawPidFd < 0) {
        reportSystemError(errno);
        return false;
    }
    const int pidFd = static_cast<int>(rawPidFd);

    std::uint64_t currentStartTime = 0;
    int identityOpenError = 0;
    if (!readProcessStartTime(pid, currentStartTime, &identityOpenError) || currentStartTime != startTime) {
        ::close(pidFd);
        if (identityOpenError != 0) {
            reportSystemError(identityOpenError);
        } else {
            error = QStringLiteral("PID %1 已退出或已被复用，未发送信号").arg(pid);
        }
        return false;
    }

    if (expectedUid.has_value()) {
        std::array<std::uint64_t, 4> uids{};
        if (!readProcessUids(pid, uids, &identityOpenError)
            || std::any_of(uids.cbegin(), uids.cend(), [expectedUid](std::uint64_t uid) {
                   return uid == 0 || uid != *expectedUid;
               })) {
            ::close(pidFd);
            if (identityOpenError != 0) {
                reportSystemError(identityOpenError);
            } else {
                error = QStringLiteral("PID %1 的身份不可读、已变化或属于 root，未发送信号").arg(pid);
            }
            return false;
        }
    }

    bool expired = deadline.has_value() && std::chrono::steady_clock::now() > *deadline;
    if (bootDeadline.has_value() && bootTimeReader) {
        if (const auto nowBootTime = bootTimeReader(); nowBootTime.has_value()) {
            expired = *nowBootTime > *bootDeadline;
        }
    }
    if (expired) {
        ::close(pidFd);
        error = QStringLiteral("采样或突增记录已过期，未发送信号");
        return false;
    }

    const long result = ::syscall(SYS_pidfd_send_signal, pidFd, signal, nullptr, 0U);
    const int savedErrno = errno;
    ::close(pidFd);
    if (result != 0) {
        reportSystemError(savedErrno);
        return false;
    }
    return true;
#else
    Q_UNUSED(pid)
    Q_UNUSED(startTime)
    Q_UNUSED(signal)
    Q_UNUSED(expectedUid)
    Q_UNUSED(deadline)
    Q_UNUSED(bootDeadline)
    Q_UNUSED(bootTimeReader)
    error = QStringLiteral("当前系统头文件不支持 pidfd，拒绝使用可能命中复用 PID 的方式结束进程");
    return false;
#endif
}

QWidget* makeMetric(const QString& title, QLabel*& value, QLabel*& detail, bool inlineDetail = false)
{
    auto* widget = new QWidget;
    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    auto* titleLabel = new QLabel(title);
    titleLabel->setWordWrap(true);
    QFont titleFont = titleLabel->font();
    titleFont.setWeight(QFont::DemiBold);
    titleLabel->setFont(titleFont);
    value = new QLabel(QStringLiteral("--"));
    value->setAccessibleName(QStringLiteral("%1：--").arg(title));
    value->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
    QFont valueFont = value->font();
    valueFont.setWeight(QFont::DemiBold);
    value->setFont(valueFont);
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    detail = new QLabel(QStringLiteral("等待采样"));
    detail->setAccessibleName(QStringLiteral("%1 详情：等待采样").arg(title));
    detail->setTextFormat(Qt::PlainText);
    QFont detailFont = detail->font();
    detailFont.setPointSizeF(std::max(8.0, detailFont.pointSizeF() - 1.0));
    detail->setFont(detailFont);
    detail->setWordWrap(true);
    detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detail->setForegroundRole(QPalette::PlaceholderText);

    QWidget* headingValue = value;
    if (inlineDetail) {
        auto* readingsWidget = new QWidget(widget);
        readingsWidget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        auto* readings = new QFormLayout(readingsWidget);
        readings->setContentsMargins(0, 0, 0, 0);
        readings->setSpacing(12);
        readings->setRowWrapPolicy(QFormLayout::WrapLongRows);
        readings->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        readings->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
        readings->addRow(value, detail);
        headingValue = readingsWidget;
    }
    auto* heading = new OverviewHeadingLayout(titleLabel, headingValue, nullptr, Qt::AlignRight);
    heading->setSpacing(6);
    layout->addLayout(heading);
    if (!inlineDetail) {
        layout->addWidget(detail);
    }
    return widget;
}

void setMetricText(QLabel* label, const QString& metric, const QString& text, bool detail = false)
{
    label->setText(text);
    label->setAccessibleName(QStringLiteral("%1%2：%3")
                                 .arg(metric, detail ? QStringLiteral(" 详情") : QString(), text));
}

bool processInScope(const ProcessMemory& process, int scope, std::uint64_t currentUid)
{
    if (scope == 0) {
        return process.uid == currentUid;
    }
    if (scope == 2) {
        return process.uid != currentUid
            && process.uid != std::numeric_limits<std::uint64_t>::max();
    }
    return true;
}

QIcon resolveProcessIcon(const ProcessMemory* process, const WindowInfo* window)
{
    ApplicationIconRequest request;
    if (window != nullptr) {
        request.desktopFileName = window->desktopFileName;
        request.iconName = window->iconName;
        request.resourceClass = window->resourceClass.isEmpty() ? window->appId : window->resourceClass;
        request.resourceName = window->resourceName;
    }
    if (process != nullptr) {
        request.executableName = process->executable;
        if (request.resourceClass.isEmpty()) {
            request.resourceClass = process->name;
        }
    }
    return ApplicationIconResolver::resolve(request);
}

} // namespace

MainWindow::MainWindow(QWidget* parent, bool enableWindowTracking)
    : QMainWindow(parent)
    , refreshTimer_(new QTimer(this))
    , processTreeIdleTimer_(new QTimer(this))
    , refreshWatcher_(new QFutureWatcher<MemorySnapshot>(this))
{
    protectionBootTimeReader_ = []() { return currentBootTimeTicks(); };
    setWindowTitle(QStringLiteral("MemMonitor"));
    setWindowFlag(Qt::FramelessWindowHint);
    setWindowIcon(QIcon::fromTheme(QStringLiteral("utilities-system-monitor"),
                                  style()->standardIcon(QStyle::SP_ComputerIcon)));
    setMinimumSize(800, 600);
    resize(1120, 760);
    loadSettings();
    buildUi();

    if (enableWindowTracking) {
        windowTracker_ = new WindowTracker([this](QVector<WindowInfo> windows) {
            updateTrackedWindows(std::move(windows));
        }, this);
    }

    connect(refreshTimer_, &QTimer::timeout, this, &MainWindow::requestRefresh);
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() { saveSettings(); });
    connect(refreshWatcher_, &QFutureWatcher<MemorySnapshot>::finished, this, [this]() {
        refreshInFlight_ = false;
        if (discardRefreshResult_) {
            discardRefreshResult_ = false;
            const bool refreshAgain = !samplingPaused_ || pausedRefreshPending_;
            pausedRefreshPending_ = false;
            updateSamplingControls();
            if (refreshAgain) {
                requestRefresh();
            }
            return;
        }
        applySnapshot(refreshWatcher_->result());
    });

    processTreeIdleTimer_->setSingleShot(true);
    processTreeIdleTimer_->setInterval(900);
    connect(processTreeIdleTimer_, &QTimer::timeout, this, [this]() {
        if (processTreeUpdatePending_ && hasSnapshot_ && !displayUpdatesDeferred_
            && !processTree_->verticalScrollBar()->isSliderDown()) {
            processTreeUpdatePending_ = false;
            updateProcessTree(latestSnapshot_);
        }
    });

    refreshTimer_->start(refreshIntervalMs_);
    requestRefresh();
}

MainWindow::~MainWindow()
{
    refreshTimer_->stop();
    if (refreshWatcher_->isRunning()) {
        refreshWatcher_->cancel();
        refreshWatcher_->waitForFinished();
    }
    const auto dialogs = processDetails_;
    for (const QPointer<ProcessDetailsDialog>& dialog : dialogs) {
        delete dialog.data();
    }
}

void MainWindow::buildUi()
{
    auto* central = new QWidget(this);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* headerWidget = new QWidget(central);
    headerWidget->setObjectName(QStringLiteral("windowHeader"));
    headerWidget->setFixedHeight(40);
    auto* header = new QHBoxLayout(headerWidget);
    header->setContentsMargins(18, 0, 0, 0);
    header->setSpacing(4);
    auto* title = new QLabel(QStringLiteral("MemMonitor"), headerWidget);
    title->setObjectName(QStringLiteral("windowTitleLabel"));
    title->setContentsMargins(4, 4, 0, 0);
    QFont titleFont = title->font();
    titleFont.setFamilies({QStringLiteral("Noto Sans Mono"), QStringLiteral("Hack"), QStringLiteral("DejaVu Sans Mono"), QStringLiteral("monospace")});
    titleFont.setStyleHint(QFont::Monospace);
    titleFont.setWeight(QFont::Normal);
    titleFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.5);
    title->setFont(titleFont);
    header->addWidget(title);
    header->addStretch(1);

    pauseButton_ = new QPushButton;
    pauseButton_->setObjectName(QStringLiteral("pauseSamplingButton"));
    pauseButton_->setCheckable(true);
    pauseButton_->setFlat(true);
    pauseButton_->setFixedSize(32, 32);
    pauseButton_->setShortcut(QKeySequence(QStringLiteral("Ctrl+P")));
    connect(pauseButton_, &QPushButton::toggled, this, &MainWindow::setSamplingPaused);
    header->addWidget(pauseButton_);

    refreshButton_ = new QPushButton;
    refreshButton_->setObjectName(QStringLiteral("refreshButton"));
    refreshButton_->setIcon(QIcon::fromTheme(QStringLiteral("view-refresh"), style()->standardIcon(QStyle::SP_BrowserReload)));
    refreshButton_->setToolTip(QStringLiteral("立即刷新（F5）；暂停时仅刷新一次"));
    refreshButton_->setAccessibleName(QStringLiteral("立即刷新"));
    refreshButton_->setFlat(true);
    refreshButton_->setFixedSize(32, 32);
    connect(refreshButton_, &QPushButton::clicked, this, &MainWindow::requestRefresh);
    header->addWidget(refreshButton_);

    auto* refreshShortcut = new QShortcut(QKeySequence::Refresh, this);
    refreshShortcut->setObjectName(QStringLiteral("refreshShortcut"));
    connect(refreshShortcut, &QShortcut::activated, this, &MainWindow::requestRefresh);

    auto* settingsButton = new QPushButton;
    settingsButton->setObjectName(QStringLiteral("settingsButton"));
    settingsButton->setIcon(QIcon::fromTheme(QStringLiteral("settings-configure"), style()->standardIcon(QStyle::SP_FileDialogDetailedView)));
    settingsButton->setToolTip(QStringLiteral("设置（Ctrl+,）"));
    settingsButton->setAccessibleName(QStringLiteral("设置"));
    settingsButton->setShortcut(QKeySequence(QStringLiteral("Ctrl+,")));
    settingsButton->setFlat(true);
    settingsButton->setFixedSize(32, 32);
    connect(settingsButton, &QPushButton::clicked, this, &MainWindow::showSettings);
    header->addWidget(settingsButton);

    auto* aboutButton = new QPushButton;
    aboutButton->setObjectName(QStringLiteral("aboutButton"));
    aboutButton->setIcon(QIcon::fromTheme(QStringLiteral("help-about"), style()->standardIcon(QStyle::SP_MessageBoxInformation)));
    aboutButton->setToolTip(QStringLiteral("关于"));
    aboutButton->setAccessibleName(QStringLiteral("关于"));
    aboutButton->setFlat(true);
    aboutButton->setFixedSize(32, 32);
    connect(aboutButton, &QPushButton::clicked, this, &MainWindow::showAbout);
    header->addWidget(aboutButton);
    header->addSpacing(12);

    auto* windowControls = new QWidget(headerWidget);
    windowControls->setObjectName(QStringLiteral("windowControls"));
    auto* controlsLayout = new QHBoxLayout(windowControls);
    controlsLayout->setContentsMargins(0, 0, 0, 0);
    controlsLayout->setSpacing(0);
    auto* minimizeButton = new WindowCaptionButton(WindowCaptionButton::Action::Minimize, windowControls);
    minimizeButton->setObjectName(QStringLiteral("minimizeWindowButton"));
    auto* maximizeButton = new WindowCaptionButton(WindowCaptionButton::Action::Maximize, windowControls);
    maximizeButton->setObjectName(QStringLiteral("maximizeWindowButton"));
    auto* closeButton = new WindowCaptionButton(WindowCaptionButton::Action::Close, windowControls);
    closeButton->setObjectName(QStringLiteral("closeWindowButton"));
    controlsLayout->addWidget(minimizeButton);
    controlsLayout->addWidget(maximizeButton);
    controlsLayout->addWidget(closeButton);
    header->addWidget(windowControls);
    root->addWidget(headerWidget);

    auto* content = new QWidget(central);
    auto* contentRoot = new QVBoxLayout(content);
    contentRoot->setContentsMargins(24, 12, 24, 16);
    contentRoot->setSpacing(12);
    auto* mainSplitter = new QSplitter(Qt::Horizontal, content);
    mainSplitter->setObjectName(QStringLiteral("mainSplitter"));
    mainSplitter->setChildrenCollapsible(false);
    mainSplitter->setHandleWidth(1);

    auto* leftPanel = new QWidget(mainSplitter);
    leftPanel->setMinimumWidth(320);
    leftPanel->setMaximumWidth(340);
    auto* leftRoot = new QVBoxLayout(leftPanel);
    leftRoot->setContentsMargins(0, 0, 12, 0);
    leftRoot->setSpacing(8);
    auto* overviewScroll = new OverviewScrollArea(leftPanel);
    overviewScroll->setObjectName(QStringLiteral("overviewScroll"));
    overviewScroll->setFrameShape(QFrame::NoFrame);
    overviewScroll->setWidgetResizable(true);
    overviewScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* overview = new QWidget(leftPanel);
    overview->setObjectName(QStringLiteral("memoryOverview"));
    overview->setMinimumWidth(0);
    auto* overviewLayout = new QVBoxLayout(overview);
    overviewLayout->setContentsMargins(0, 8, 0, 8);
    overviewLayout->setSpacing(16);
    samplingStateLabel_ = new QLabel(overview);
    samplingStateLabel_->setObjectName(QStringLiteral("samplingStateLabel"));
    samplingStateLabel_->setWordWrap(true);
    QFont samplingFont = samplingStateLabel_->font();
    samplingFont.setPointSizeF(std::max(8.0, samplingFont.pointSizeF() - 1.0));
    samplingStateLabel_->setFont(samplingFont);
    samplingStateLabel_->hide();
    memoryNotice_ = new QToolButton(overview);
    memoryNotice_->setObjectName(QStringLiteral("memoryNotice"));
    memoryNotice_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    memoryNotice_->setIcon(QIcon::fromTheme(QStringLiteral("dialog-warning"), style()->standardIcon(QStyle::SP_MessageBoxWarning)));
    memoryNotice_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    memoryNotice_->setFocusPolicy(Qt::StrongFocus);
    memoryNotice_->setAutoFillBackground(true);
    QFont noticeFont = memoryNotice_->font();
    noticeFont.setWeight(QFont::DemiBold);
    memoryNotice_->setFont(noticeFont);
    memoryNotice_->hide();
    connect(memoryNotice_, &QToolButton::clicked, this, [this]() {
        showOverviewDetails(QStringLiteral("内存告警详情（最后采样）"), memoryNoticeDetails_);
    });
    protectionSettingsButton_ = new QToolButton(overview);
    protectionSettingsButton_->setObjectName(QStringLiteral("protectionSettingsButton"));
    protectionSettingsButton_->setAutoRaise(true);
    protectionSettingsButton_->setFocusPolicy(Qt::StrongFocus);
    protectionSettingsButton_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    protectionSettingsButton_->setAccessibleName(QStringLiteral("打开异常内存保护设置"));
    connect(protectionSettingsButton_, &QToolButton::clicked, this, [this]() { showSettings(true); });
    auto* overviewActions = new QWidget(overview);
    overviewActions->setObjectName(QStringLiteral("overviewActions"));
    overviewActions->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    auto* overviewActionsLayout = new QFormLayout(overviewActions);
    overviewActionsLayout->setContentsMargins(0, 0, 0, 0);
    overviewActionsLayout->setSpacing(6);
    overviewActionsLayout->setRowWrapPolicy(QFormLayout::WrapLongRows);
    overviewActionsLayout->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
    overviewActionsLayout->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    overviewActionsLayout->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    auto* protectionActionsLayout = new QHBoxLayout;
    protectionActionsLayout->setContentsMargins(0, 0, 0, 0);
    protectionActionsLayout->setSpacing(6);
    protectionActionsLayout->addWidget(protectionSettingsButton_);
    overviewActionsLayout->addRow(memoryNotice_, protectionActionsLayout);
    auto* memoryText = new QWidget(overview);
    auto* memoryTextLayout = new QVBoxLayout(memoryText);
    memoryTextLayout->setContentsMargins(0, 0, 0, 0);
    memoryTextLayout->setSpacing(6);
    physicalValue_ = new QLabel(QStringLiteral("--"));
    physicalValue_->setWordWrap(true);
    QFont totalFont = physicalValue_->font();
    totalFont.setPointSize(totalFont.pointSize() + 7);
    totalFont.setWeight(QFont::DemiBold);
    physicalValue_->setFont(totalFont);
    physicalDetail_ = new QLabel(QStringLiteral("等待第一次采样"));
    physicalDetail_->setObjectName(QStringLiteral("physicalMemorySummary"));
    physicalDetail_->setWordWrap(true);
    QFont physicalDetailFont = physicalDetail_->font();
    physicalDetailFont.setPointSizeF(std::max(8.0, physicalDetailFont.pointSizeF() - 1.0));
    physicalDetail_->setFont(physicalDetailFont);
    physicalDetail_->setTextFormat(Qt::PlainText);
    physicalDetail_->setToolTip(QStringLiteral("估算可用是 MemAvailable，包含内核认为可以回收的部分缓存；空闲是 MemFree。zram 占用的 RAM 已计入物理消耗，不重复扣减。估算可用不保证分配成功或不会 OOM。"));
    physicalProgress_ = new QProgressBar(memoryText);
    physicalProgress_->setObjectName(QStringLiteral("memoryProgress"));
    physicalProgress_->setRange(0, 1000);
    physicalProgress_->setTextVisible(false);
    physicalProgress_->hide();
    physicalProgress_->setAccessibleName(QStringLiteral("物理内存使用率：等待采样"));
    physicalProgress_->setAccessibleDescription(QStringLiteral("等待第一次完整的 /proc/meminfo 采样。"));
    samplingStateLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    memoryTextLayout->addWidget(physicalValue_);
    memoryTextLayout->addWidget(new OverviewHeadingWidget(physicalDetail_, overviewActions, memoryText));
    memoryTextLayout->addWidget(samplingStateLabel_);
    overviewLayout->addWidget(memoryText);
    memoryChart_ = new MemoryPieChart(overview);
    memoryChart_->setObjectName(QStringLiteral("memoryPieChart"));
    memoryChart_->setOverviewMode(true);
    connect(memoryChart_, &MemoryPieChart::detailsRequested, this, [this]() {
        showOverviewDetails(QStringLiteral("内存详情（最后采样）"),
                            overviewDetails_.isEmpty() ? memoryChart_->detailsText() : overviewDetails_);
    });
    overviewLayout->addWidget(memoryChart_);
    auto* metricsLayout = new QVBoxLayout;
    metricsLayout->setContentsMargins(0, 0, 0, 0);
    metricsLayout->setSpacing(16);
    metricsLayout->addWidget(makeMetric(QStringLiteral("内存盘用量 · /tmp"), memoryDiskValue_, memoryDiskDetail_));
    auto* zramSwapMetric = makeMetric(QStringLiteral("zram / 交换区"), swapValue_, swapDetail_);
    zramSwapMetric->setObjectName(QStringLiteral("zramSwapMetric"));
    metricsLayout->addWidget(zramSwapMetric);
    metricsLayout->addWidget(makeMetric(QStringLiteral("内存压力"), pressureValue_, pressureDetail_, true));
    swapValue_->setObjectName(QStringLiteral("swapFreeValue"));
    pressureValue_->setObjectName(QStringLiteral("memoryPressureValue"));
    memoryDiskValue_->setObjectName(QStringLiteral("memoryDiskValue"));
    overviewLayout->addLayout(metricsLayout);
    protectionHistoryButton_ = new QToolButton(overview);
    protectionHistoryButton_->setObjectName(QStringLiteral("protectionHistoryButton"));
    protectionHistoryButton_->setAutoRaise(true);
    protectionHistoryButton_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    protectionHistoryButton_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    protectionHistoryButton_->setFocusPolicy(Qt::StrongFocus);
    protectionHistoryButton_->setAccessibleName(QStringLiteral("查看最近自动保护处置记录"));
    protectionHistoryButton_->hide();
    connect(protectionHistoryButton_, &QToolButton::clicked, this, [this]() {
        showOverviewDetails(QStringLiteral("自动保护记录（本次运行，最近 5 次尝试）"),
                            recentProtectionAttempts_.join(QStringLiteral("\n\n")));
    });
    protectionActionsLayout->addWidget(protectionHistoryButton_);
    overviewLayout->addStretch(1);
    overviewScroll->setOverview(overview, memoryChart_, metricsLayout);
    leftRoot->addWidget(overviewScroll);

    statusLabel_ = new QLabel(QStringLiteral("正在读取内存数据…"), content);
    statusLabel_->setObjectName(QStringLiteral("statusLabel"));
    statusLabel_->setWordWrap(true);
    statusLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont statusFont = statusLabel_->font();
    statusFont.setPointSizeF(std::max(8.0, statusFont.pointSizeF() - 1.0));
    statusLabel_->setFont(statusFont);
    statusLabel_->setForegroundRole(QPalette::PlaceholderText);

    auto* rightPanel = new QWidget(mainSplitter);
    auto* rightRoot = new QVBoxLayout(rightPanel);
    rightRoot->setContentsMargins(12, 0, 0, 0);
    rightRoot->setSpacing(6);
    auto* tabs = new QTabWidget(rightPanel);
    tabs->setDocumentMode(true);
    tabs->tabBar()->setExpanding(false);

    auto* processScroll = new QScrollArea;
    processScroll->setObjectName(QStringLiteral("processScroll"));
    processScroll->setFrameShape(QFrame::NoFrame);
    processScroll->setWidgetResizable(true);
    processScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* processPage = new QWidget(processScroll);
    auto* processRoot = new QVBoxLayout(processPage);
    processRoot->setContentsMargins(0, 12, 0, 0);
    processRoot->setSpacing(10);
    processScopeLabel_ = new QLabel(QStringLiteral("我的进程"));
    processScopeLabel_->setObjectName(QStringLiteral("processScopeLabel"));
    processScopeLabel_->setToolTip(QStringLiteral("在设置中更改显示的进程范围"));
    QFont sectionFont = processScopeLabel_->font();
    sectionFont.setWeight(QFont::DemiBold);
    processScopeLabel_->setFont(sectionFont);
    tableSummaryLabel_ = new QLabel(QStringLiteral("等待采样"));
    tableSummaryLabel_->setObjectName(QStringLiteral("processSummary"));
    tableSummaryLabel_->setWordWrap(true);
    tableSummaryLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    tableSummaryLabel_->setForegroundRole(QPalette::PlaceholderText);
    auto* processHeading = new ProcessHeadingWidget(processScopeLabel_, tableSummaryLabel_, processPage);
    processFilter_ = new ProcessFilterEdit(processPage);
    processFilter_->setObjectName(QStringLiteral("processFilter"));
    processFilter_->setPlaceholderText(QStringLiteral("搜索名称、PID 或路径"));
    processFilter_->setClearButtonEnabled(true);
    const QString searchDescription = QStringLiteral("支持进程名、PID、UID、用户名、命令行、可执行文件路径、应用名和窗口标题；不区分大小写，匹配包含的文字。Ctrl+F 聚焦搜索，Esc 清空搜索；搜索框中按无修饰 Enter、Return 或向下键跳到首个匹配项，无匹配时焦点留在搜索框。");
    processFilter_->setToolTip(searchDescription);
    processFilter_->setAccessibleName(QStringLiteral("搜索应用和进程"));
    processFilter_->setAccessibleDescription(searchDescription);
    const QIcon searchIcon = QIcon::fromTheme(QStringLiteral("edit-find"));
    if (!searchIcon.isNull()) {
        processFilter_->addAction(searchIcon, QLineEdit::LeadingPosition);
    }
    processFilter_->setMinimumWidth(180);
    processFilter_->setMaximumWidth(250);
    connect(processFilter_, &QLineEdit::textChanged, this, &MainWindow::applyProcessFilter);
    auto* processSearch = new QWidget(processPage);
    auto* processSearchLayout = new QHBoxLayout(processSearch);
    processSearchLayout->setContentsMargins(0, 0, 0, 0);
    processSearchLayout->addStretch(1);
    processSearchLayout->addWidget(processFilter_, 1);
    processRoot->addWidget(new ProcessHeaderWidget(processHeading, processSearch, processPage));

    processAccountingLabel_ = new QLabel(QStringLiteral("等待采样"), processPage);
    processAccountingLabel_->setObjectName(QStringLiteral("processAccountingSummary"));
    processAccountingLabel_->setWordWrap(true);
    processAccountingLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    processAccountingLabel_->setForegroundRole(QPalette::PlaceholderText);
    QFont accountingFont = processAccountingLabel_->font();
    accountingFont.setPointSizeF(std::max(8.0, accountingFont.pointSizeF() - 1.0));
    processAccountingLabel_->setFont(accountingFont);
    processAccountingLabel_->setAccessibleName(QStringLiteral("进程内存对账摘要"));
    processRoot->addWidget(processAccountingLabel_);

    processTree_ = new ProcessTreeWidget(processPage);
    processTree_->setObjectName(QStringLiteral("processTree"));
    processTree_->setMinimumHeight(120);
    processTree_->setColumnCount(6);
    processTree_->setHeaderLabels({
        QStringLiteral("应用 / 进程"), QStringLiteral("PID"), QStringLiteral("内存"),
        QStringLiteral("交换"), QStringLiteral("总足迹"), QStringLiteral("用户"),
    });
    processTree_->headerItem()->setToolTip(2, QStringLiteral("驻留 PSS：按比例分摊共享页后的物理内存占用"));
    processTree_->headerItem()->setToolTip(3, QStringLiteral("SwapPss：交换区中归属该进程的逻辑数据量，包含 zram 中的数据；不是压缩后占用的 RAM"));
    processTree_->headerItem()->setToolTip(4, QStringLiteral("PSS + SwapPss：驻留内存与逻辑交换量之和"));
    for (int column = 2; column <= 4; ++column) {
        processTree_->headerItem()->setToolTip(column, processTree_->headerItem()->toolTip(column)
                                                   + QStringLiteral("；≈ 表示含近似采样"));
    }
    processTree_->setAlternatingRowColors(true);
    processTree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    processTree_->setSelectionMode(QAbstractItemView::SingleSelection);
    processTree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    processTree_->setSortingEnabled(false);
    processTree_->setUniformRowHeights(true);
    processTree_->setExpandsOnDoubleClick(false);
    processTree_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    processTree_->setIconSize(QSize(20, 20));
    processTree_->setTextElideMode(Qt::ElideRight);
    processTree_->setContextMenuPolicy(Qt::CustomContextMenu);
    processTree_->setAccessibleName(QStringLiteral("应用和进程内存列表"));
    processTree_->setItemDelegate(new MemoryUsageDelegate(processTree_));
    processTree_->setFrameShape(QFrame::StyledPanel);
    processTree_->setIndentation(18);
    for (int column = 1; column <= 4; ++column) {
        processTree_->headerItem()->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
    }
    processTree_->setToolTip(QStringLiteral("展开应用查看所属进程；双击应用或进程行，或按 Enter 查看详情（后台汇总行除外）；菜单键打开当前行操作，Ctrl+C 复制当前行。右键进程或应用可操作，后台汇总行可复制或展开 / 收起。"));
    processTree_->header()->setStretchLastSection(false);
    processTree_->header()->setSectionResizeMode(QHeaderView::Interactive);
    processTree_->header()->setSortIndicator(4, Qt::DescendingOrder);
    static_cast<ProcessTreeWidget*>(processTree_)->initializeColumnMetrics();
    static_cast<ProcessTreeWidget*>(processTree_)->setSortDescriptionLabel(tableSummaryLabel_);
    connect(processTree_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
        if (!updatingProcessTree_) {
            processTreeIdleTimer_->start();
        }
    });
    connect(processTree_->verticalScrollBar(), &QScrollBar::sliderPressed,
            processTreeIdleTimer_, qOverload<>(&QTimer::stop));
    connect(processTree_->verticalScrollBar(), &QScrollBar::sliderReleased,
            processTreeIdleTimer_, qOverload<>(&QTimer::start));
    connect(processTree_, &QTreeWidget::customContextMenuRequested,
            this, &MainWindow::showProcessContextMenu);
    const auto openDetails = [this](const QTreeWidgetItem* item) {
        if (!isTreeItemVisible(item)) {
            return;
        }
        if (const ProcessMemory* process = processForItem(item)) {
            showProcessDetails(process->pid, process->startTimeTicks,
                               item->data(0, kProcessKindRole).toInt() == static_cast<int>(ProcessItemKind::Application));
        }
    };
    connect(processTree_, &QTreeWidget::itemDoubleClicked, this, [openDetails](QTreeWidgetItem* item, int) {
        openDetails(item);
    });
    auto* detailsAction = new QAction(processTree_);
    detailsAction->setShortcuts({QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
    detailsAction->setShortcutContext(Qt::WidgetShortcut);
    connect(detailsAction, &QAction::triggered, this, [this, openDetails]() {
        openDetails(processTree_->currentItem());
    });
    processTree_->addAction(detailsAction);
    auto* copyProcessAction = new QAction(processTree_);
    copyProcessAction->setShortcut(QKeySequence::Copy);
    copyProcessAction->setShortcutContext(Qt::WidgetShortcut);
    connect(copyProcessAction, &QAction::triggered, this, [this]() {
        const QTreeWidgetItem* item = processTree_->currentItem();
        if (!isTreeItemVisible(item)) {
            return;
        }
        QStringList cells;
        for (int column = 0; column < processTree_->columnCount(); ++column) {
            cells.push_back(item->text(column));
        }
        QApplication::clipboard()->setText(cells.join(QLatin1Char('\t')));
    });
    processTree_->addAction(copyProcessAction);
    static_cast<ProcessFilterEdit*>(processFilter_)->setActivateResultHandler([this, processScroll]() {
        QTreeWidgetItem* firstVisible = nullptr;
        QTreeWidgetItem* firstMatch = nullptr;
        for (QTreeWidgetItemIterator iterator(processTree_); *iterator != nullptr; ++iterator) {
            QTreeWidgetItem* item = *iterator;
            if (!isTreeItemVisible(item)) {
                continue;
            }
            if (firstVisible == nullptr) {
                firstVisible = item;
            }
            if (item->data(0, kProcessFilterMatchRole).toBool()) {
                firstMatch = item;
                break;
            }
        }
        QTreeWidgetItem* target = firstMatch != nullptr ? firstMatch : firstVisible;
        if (target == nullptr) {
            return false;
        }
        processTree_->setCurrentItem(target);
        processTree_->setFocus(Qt::ShortcutFocusReason);
        processTree_->scrollToItem(target, QAbstractItemView::PositionAtCenter);
        const QRect itemRect = processTree_->visualItemRect(target);
        const QPoint pagePosition = processTree_->viewport()->mapTo(processScroll->widget(), itemRect.center());
        processScroll->ensureVisible(pagePosition.x(), pagePosition.y(), 0, 0);
        return true;
    });
    processEmptyLabel_ = new QLabel(processTree_->viewport());
    processEmptyLabel_->setObjectName(QStringLiteral("processEmptyState"));
    processEmptyLabel_->setAlignment(Qt::AlignCenter);
    processEmptyLabel_->setWordWrap(true);
    processEmptyLabel_->setForegroundRole(QPalette::PlaceholderText);
    processEmptyLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* emptyLayout = new QVBoxLayout(processTree_->viewport());
    emptyLayout->setContentsMargins(24, 24, 24, 24);
    emptyLayout->addWidget(processEmptyLabel_, 0, Qt::AlignVCenter);
    processEmptyLabel_->hide();
    static_cast<ProcessTreeWidget*>(processTree_)->setEmptyStateLabel(processEmptyLabel_);
    processRoot->addWidget(processTree_, 1);
    processScroll->setWidget(processPage);
    tabs->addTab(processScroll, QStringLiteral("进程"));
    auto* findAction = new QAction(this);
    findAction->setShortcut(QKeySequence::Find);
    connect(findAction, &QAction::triggered, this, [this, tabs, processScroll]() {
        tabs->setCurrentWidget(processScroll);
        processScroll->ensureWidgetVisible(processFilter_);
        processFilter_->setFocus(Qt::ShortcutFocusReason);
        processFilter_->selectAll();
    });
    addAction(findAction);
    auto* clearSearchAction = new QAction(processPage);
    clearSearchAction->setShortcut(QKeySequence(Qt::Key_Escape));
    clearSearchAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(clearSearchAction, &QAction::triggered, processFilter_, &QLineEdit::clear);
    processPage->addAction(clearSearchAction);

    auto* zramScroll = new QScrollArea;
    zramScroll->setObjectName(QStringLiteral("zramScroll"));
    zramScroll->setFrameShape(QFrame::NoFrame);
    zramScroll->setWidgetResizable(true);
    zramScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* zramPage = new QWidget(zramScroll);
    auto* zramRoot = new QVBoxLayout(zramPage);
    zramRoot->setContentsMargins(0, 12, 0, 0);
    zramRoot->setSpacing(10);
    auto* zramTitle = new QLabel(QStringLiteral("zram 设备"));
    zramTitle->setObjectName(QStringLiteral("zramTitle"));
    zramTitle->setFont(sectionFont);
    zramSummaryLabel_ = new QLabel(QStringLiteral("等待采样"));
    zramSummaryLabel_->setWordWrap(true);
    zramSummaryLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    zramSummaryLabel_->setAccessibleName(QStringLiteral("zram 设备读取状态"));
    zramSummaryLabel_->setAccessibleDescription(QStringLiteral("正在等待第一次内存采样。"));
    zramRoot->addWidget(new ProcessHeadingWidget(zramTitle, zramSummaryLabel_, zramPage));

    zramTable_ = new ZramTableWidget(zramPage);
    zramTable_->setHorizontalHeaderLabels({
        QStringLiteral("设备"), QStringLiteral("算法"), QStringLiteral("容量上限"),
        QStringLiteral("逻辑数据"), QStringLiteral("压缩数据"), QStringLiteral("实际占用"), QStringLiteral("压缩比"),
    });
    zramTable_->setObjectName(QStringLiteral("zramTable"));
    zramTable_->setAccessibleName(QStringLiteral("zram 设备统计"));
    zramTable_->setAccessibleDescription(QStringLiteral("正在等待第一次内存采样。"));
    zramTable_->horizontalHeaderItem(2)->setToolTip(QStringLiteral("允许存放的逻辑容量上限；不是已占用的物理内存"));
    zramTable_->horizontalHeaderItem(3)->setToolTip(QStringLiteral("压缩前的原始数据量"));
    zramTable_->horizontalHeaderItem(4)->setToolTip(QStringLiteral("压缩后的数据量"));
    zramTable_->horizontalHeaderItem(5)->setToolTip(QStringLiteral("实际使用的物理 RAM，包含压缩数据与管理开销；来自 mm_stat 的 mem_used_total"));
    zramTable_->horizontalHeaderItem(6)->setToolTip(QStringLiteral("逻辑数据量 ÷ 压缩数据量"));
    zramTable_->setAlternatingRowColors(true);
    zramTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    zramTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    zramTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    zramTable_->setShowGrid(false);
    zramTable_->setTextElideMode(Qt::ElideRight);
    zramTable_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    zramTable_->verticalHeader()->setVisible(false);
    zramTable_->verticalHeader()->setMinimumSectionSize(30);
    zramTable_->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    zramTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    zramTable_->horizontalHeader()->setStretchLastSection(false);
    static_cast<ZramTableWidget*>(zramTable_)->updateMinimumColumnWidth();
    for (int column = 0; column < zramTable_->columnCount(); ++column) {
        const Qt::Alignment alignment = column < 2 ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignRight | Qt::AlignVCenter;
        zramTable_->horizontalHeaderItem(column)->setTextAlignment(alignment);
        if (column >= 2 && column <= 5) {
            zramTable_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Stretch);
        }
    }
    zramPresentation_ = new QStackedWidget(zramPage);
    zramPresentation_->setObjectName(QStringLiteral("zramPresentation"));
    zramPresentation_->addWidget(zramTable_);
    zramCardsPage_ = new QWidget(zramPresentation_);
    zramCardsPage_->setObjectName(QStringLiteral("zramCardsPage"));
    auto* zramCardsLayout = new QVBoxLayout(zramCardsPage_);
    zramCardsLayout->setContentsMargins(0, 4, 8, 4);
    zramCardsLayout->setSpacing(12);
    zramCardsContainer_ = new QWidget(zramCardsPage_);
    zramCardsContainer_->setObjectName(QStringLiteral("zramCardsContainer"));
    auto* zramCardList = new QVBoxLayout(zramCardsContainer_);
    zramCardList->setContentsMargins(0, 0, 0, 0);
    zramCardList->setSpacing(12);
    zramCardsEmptyLabel_ = new QLabel(QStringLiteral("未检测到 zram 设备"), zramCardsContainer_);
    zramCardsEmptyLabel_->setObjectName(QStringLiteral("zramCardsEmptyLabel"));
    zramCardsEmptyLabel_->setAlignment(Qt::AlignCenter);
    zramCardsEmptyLabel_->setAccessibleName(QStringLiteral("zram 设备状态：未检测到设备"));
    zramCardList->addWidget(zramCardsEmptyLabel_);
    zramCardsLayout->addWidget(zramCardsContainer_, 1);
    zramPresentation_->addWidget(zramCardsPage_);
    connect(zramTable_->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, [this]() {
                if (hasSnapshot_ && zramPresentation_->currentWidget() == zramCardsPage_) {
                    updateZramCards(latestSnapshot_);
                }
            });
    zramRoot->addWidget(zramPresentation_, 1);
    auto* zramNote = new QLabel(QStringLiteral("逻辑数据为压缩前大小；实际占用含管理开销，已计入物理内存。"));
    zramNote->setObjectName(QStringLiteral("zramNote"));
    zramNote->setWordWrap(true);
    zramNote->setFont(statusFont);
    zramNote->setForegroundRole(QPalette::PlaceholderText);
    zramRoot->addWidget(zramNote);
    zramTable_->installEventFilter(this);
    zramTable_->viewport()->installEventFilter(this);
    zramTable_->horizontalHeader()->installEventFilter(this);
    connect(zramTable_->horizontalScrollBar(), &QScrollBar::rangeChanged,
            this, [this]() { scheduleZramPresentationUpdate(); });
    connect(zramTable_->horizontalHeader(), &QHeaderView::sectionResized,
            this, [this]() { scheduleZramPresentationUpdate(); });
    zramScroll->setWidget(zramPage);
    tabs->addTab(zramScroll, QStringLiteral("zram"));

    auto* historyScroll = new QScrollArea;
    historyScroll->setObjectName(QStringLiteral("historyScroll"));
    historyScroll->setFrameShape(QFrame::NoFrame);
    historyScroll->setWidgetResizable(true);
    historyScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* historyPage = new QWidget(historyScroll);
    auto* historyRoot = new QVBoxLayout(historyPage);
    historyRoot->setContentsMargins(0, 12, 0, 0);
    historyRoot->setSpacing(10);
    auto* historyHeading = new QLabel(QStringLiteral("最近 5 分钟"), historyPage);
    historyHeading->setObjectName(QStringLiteral("historyHeading"));
    historyHeading->setFont(sectionFont);
    historyRoot->addWidget(historyHeading);
    historyChart_ = new MemoryHistoryChart(historyPage);
    historyChart_->setObjectName(QStringLiteral("memoryHistoryChart"));
    historyRoot->addWidget(historyChart_, 1);
    auto* historyNote = new QLabel(QStringLiteral("悬停查看采样值；Tab 聚焦后用方向键浏览，Home / End 跳至最早 / 最新。物理内存与交换区按各自容量计算，缺失采样和暂停期间留空。"), historyPage);
    historyNote->setObjectName(QStringLiteral("historyNote"));
    historyNote->setWordWrap(true);
    historyNote->setFont(statusFont);
    historyNote->setForegroundRole(QPalette::PlaceholderText);
    historyRoot->addWidget(historyNote);
    historyScroll->setWidget(historyPage);
    tabs->addTab(historyScroll, QStringLiteral("趋势"));
    rightRoot->addWidget(tabs, 1);

    mainSplitter->addWidget(leftPanel);
    mainSplitter->addWidget(rightPanel);
    mainSplitter->setStretchFactor(0, 35);
    mainSplitter->setStretchFactor(1, 65);
    mainSplitter->setSizes({360, 680});
    contentRoot->addWidget(mainSplitter, 1);
    contentRoot->addWidget(statusLabel_);
    root->addWidget(content, 1);
    setCentralWidget(central);
    updateDynamicFonts();
    new WindowChrome(this, headerWidget, title, minimizeButton, maximizeButton, closeButton);

    bool restoredWindowGeometry = false;
    if (!savedWindowGeometry_.isEmpty()) {
        restoredWindowGeometry = restoreGeometry(savedWindowGeometry_);
        if (!restoredWindowGeometry) {
            resize(1120, 760);
        }
    }
    if (!savedSplitterState_.isEmpty() && !mainSplitter->restoreState(savedSplitterState_)) {
        mainSplitter->setSizes({360, 680});
    }
    bool visibleOnScreen = false;
    for (const QScreen* screen : QApplication::screens()) {
        if (screen != nullptr && screen->availableGeometry().intersects(frameGeometry())) {
            visibleOnScreen = true;
            break;
        }
    }
    if (!visibleOnScreen || !restoredWindowGeometry) {
        if (const QScreen* screen = QApplication::primaryScreen()) {
            const QRect available = screen->availableGeometry();
            QSize targetSize = size();
            targetSize.setWidth(std::max(minimumWidth(), std::min(targetSize.width(), available.width())));
            targetSize.setHeight(std::max(minimumHeight(), std::min(targetSize.height(), available.height())));
            resize(targetSize);
            move(available.left() + std::max(0, (available.width() - width()) / 2),
                 available.top() + std::max(0, (available.height() - height()) / 2));
        }
    }

    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        setupTrayIcon();
    }
    updateSamplingControls();
}

void MainWindow::setupTrayIcon()
{
    trayIcon_ = new QSystemTrayIcon(this);
    QIcon trayIcon = QIcon::fromTheme(QStringLiteral("utilities-system-monitor"));
    if (trayIcon.isNull()) {
        trayIcon = style()->standardIcon(QStyle::SP_ComputerIcon);
    }
    trayIcon_->setIcon(trayIcon);
    trayIcon_->setToolTip(QStringLiteral("MemMonitor"));
    connect(trayIcon_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            restoreFromTray();
        }
    });

    auto* menu = new QMenu(this);
    auto* showAction = menu->addAction(QStringLiteral("显示窗口"));
    connect(showAction, &QAction::triggered, this, &MainWindow::restoreFromTray);
    auto* refreshAction = menu->addAction(QStringLiteral("立即刷新"));
    connect(refreshAction, &QAction::triggered, this, &MainWindow::requestRefresh);
    samplingTrayAction_ = menu->addAction(QString());
    samplingTrayAction_->setObjectName(QStringLiteral("toggleSamplingTrayAction"));
    connect(samplingTrayAction_, &QAction::triggered, this, [this]() {
        setSamplingPaused(!samplingPaused_);
    });
    menu->setToolTipsVisible(true);
    menu->addSeparator();
    auto* quitAction = menu->addAction(QStringLiteral("退出"));
    connect(quitAction, &QAction::triggered, qApp, &QApplication::quit);
    trayIcon_->setContextMenu(menu);
    updateSamplingControls();
    trayIcon_->show();
}

void MainWindow::restoreFromTray()
{
    setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    raise();
    activateWindow();
}

void MainWindow::updateDynamicFonts()
{
    const QFont baseFont = font();
    if (auto* title = findChild<QLabel*>(QStringLiteral("windowTitleLabel")); title != nullptr) {
        QFont titleFont = title->font();
        titleFont.setPointSizeF(std::max(15.0, baseFont.pointSizeF() + 5.0));
        if (titleFont != title->font()) {
            title->setFont(titleFont);
        }
        if (QWidget* header = title->parentWidget(); header != nullptr) {
            header->setFixedHeight(std::max(40, title->sizeHint().height()));
        }
    }
    QFont mutedFont = baseFont;
    mutedFont.setPointSizeF(std::max(8.0, baseFont.pointSizeF() - 1.0));
    for (QLabel* label : {samplingStateLabel_, physicalDetail_, memoryDiskDetail_,
                          swapDetail_, pressureDetail_, statusLabel_, processAccountingLabel_}) {
        if (label != nullptr) {
            label->setFont(mutedFont);
        }
    }
    if (auto* zramNote = findChild<QLabel*>(QStringLiteral("zramNote")); zramNote != nullptr) {
        zramNote->setFont(mutedFont);
    }
    if (auto* historyNote = findChild<QLabel*>(QStringLiteral("historyNote")); historyNote != nullptr) {
        historyNote->setFont(mutedFont);
    }
    if (physicalValue_ != nullptr) {
        QFont valueFont = baseFont;
        valueFont.setPointSizeF(baseFont.pointSizeF() + 7.0);
        valueFont.setWeight(QFont::DemiBold);
        physicalValue_->setFont(valueFont);
    }
}

void MainWindow::requestRefresh()
{
    if (refreshInFlight_) {
        if (samplingPaused_ && discardRefreshResult_) {
            pausedRefreshPending_ = true;
        }
        updateSamplingControls();
        return;
    }

    refreshInFlight_ = true;
    discardRefreshResult_ = false;
    pausedRefreshPending_ = false;
    updateSamplingControls();
    refreshWatcher_->setFuture(QtConcurrent::run([]() {
        return MemorySampler::collect();
    }));
}

void MainWindow::setSamplingPaused(bool paused)
{
    if (samplingPaused_ == paused) {
        return;
    }
    samplingPaused_ = paused;
    pausedRefreshPending_ = false;
    processGrowthSamples_.clear();
    lastProcessGrowthStartedAt_ = {};
    lastProcessGrowthBootTimeTicks_ = 0;
    historyChart_->setPaused(paused);
    if (paused) {
        refreshTimer_->stop();
        discardRefreshResult_ = refreshInFlight_;
    } else {
        discardRefreshResult_ = refreshInFlight_;
        refreshTimer_->start(refreshIntervalMs_);
        requestRefresh();
    }
    updateSamplingControls();
    updateStatusLabel();
    updateProcessDetails();
}

void MainWindow::updateSamplingControls()
{
    const bool compactOverviewActions = protectionHistoryButton_ != nullptr && !protectionHistoryButton_->isHidden();
    const QString protectionAction = compactOverviewActions ? QStringLiteral("保护")
        : ::geteuid() == 0 ? QStringLiteral("保护不可用")
        : abnormalProcessTerminationEnabled_ ? QStringLiteral("保护设置") : QStringLiteral("保护未开启");
    const QString protectionHint = ::geteuid() == 0
        ? QStringLiteral("当前以 root 运行，自动结束进程保护不可用；点击查看设置说明。")
        : abnormalProcessTerminationEnabled_
            ? QStringLiteral("打开异常内存保护设置；暂停采样时保护也会暂停。")
            : QStringLiteral("异常内存保护默认关闭；点击查看并配置。启用前需要确认，强制结束可能丢失未保存数据。");
    if (protectionSettingsButton_->text() != protectionAction) {
        protectionSettingsButton_->setText(protectionAction);
    }
    if (protectionSettingsButton_->toolTip() != protectionHint) {
        protectionSettingsButton_->setToolTip(protectionHint);
        protectionSettingsButton_->setAccessibleDescription(protectionHint);
    }
    if (!samplingControlStateKnown_ || samplingControlPaused_ != samplingPaused_) {
        samplingControlStateKnown_ = true;
        samplingControlPaused_ = samplingPaused_;
        pauseButton_->setChecked(samplingPaused_);
        const QString label = samplingPaused_ ? QStringLiteral("继续采样") : QStringLiteral("暂停采样");
        pauseButton_->setAccessibleName(label);
        pauseButton_->setToolTip(label + QStringLiteral("（Ctrl+P）"));
        pauseButton_->setIcon(makeSamplingControlIcon(samplingPaused_, palette()));
    }
    if (samplingTrayAction_ != nullptr) {
        const QString label = samplingPaused_ ? QStringLiteral("继续采样") : QStringLiteral("暂停采样");
        const QString hint = samplingPaused_
            ? QStringLiteral("继续自动采样；已启用的自动保护将重新建立增长基线。")
            : QStringLiteral("暂停自动采样及已启用的自动保护；仍可通过“立即刷新”单次采样。");
        if (samplingTrayAction_->text() != label) {
            samplingTrayAction_->setText(label);
        }
        if (samplingTrayAction_->toolTip() != hint) {
            samplingTrayAction_->setToolTip(hint);
        }
    }
    QStringList samplingStates;
    QStringList samplingHints;
    if (samplingPaused_) {
        samplingStates.push_back(QStringLiteral("已暂停"));
        samplingHints.push_back(QStringLiteral("自动采样已暂停；按 F5 可单次刷新"));
    }
    if (abnormalProcessTerminationEnabled_) {
        const auto nowBootTimeTicks = protectionBootTimeReader_ ? protectionBootTimeReader_() : std::nullopt;
        const auto maximumSampleGap = std::chrono::milliseconds(static_cast<qint64>(refreshIntervalMs_) * 2);
        const bool baselineIsFresh = lastProcessGrowthBootTimeTicks_ != 0 && nowBootTimeTicks.has_value()
            ? withinBootTimeWindow(lastProcessGrowthBootTimeTicks_, *nowBootTimeTicks, maximumSampleGap)
            : withinProtectionWindow(lastProcessGrowthStartedAt_, std::chrono::steady_clock::now(), maximumSampleGap);
        if (samplingPaused_) {
            samplingStates.push_back(QStringLiteral("自动保护已暂停"));
            samplingHints.push_back(QStringLiteral("自动保护随采样暂停；继续后重新建立增长基线。"));
        } else if (!baselineIsFresh) {
            samplingStates.push_back(QStringLiteral("自动保护待采样"));
            samplingHints.push_back(QStringLiteral("自动保护等待有效采样和当前用户进程的精确 PSS；保护启动或重置后的首次有效读数仅建立增长基线。"));
        } else {
            samplingStates.push_back(QStringLiteral("自动保护开启"));
            samplingHints.push_back(processGrowthSamples_.isEmpty()
                ? QStringLiteral("已取得有效系统采样，暂无当前用户进程的精确 PSS 基线；已有进程需先建立基线。启动时间可由相邻采样确认的新进程，首次精确 PSS 达到阈值且复核内存压力仍较高时才尝试结束。")
                : QStringLiteral("已取得有效增长基线；后续检测到 PSS 突增，或可确认的新进程首次占用达到阈值，且复核内存压力仍较高时才尝试结束进程。"));
        }
    }
    const QString samplingState = samplingStates.join(QStringLiteral(" · "));
    const QString samplingHint = samplingHints.join(QLatin1Char('\n'));
    const QString accessibleState = samplingState.isEmpty()
        ? QString() : QStringLiteral("采样状态：%1").arg(samplingState);
    if (samplingStateLabel_->text() != samplingState) {
        samplingStateLabel_->setText(samplingState);
    }
    if (samplingStateLabel_->toolTip() != samplingHint) {
        samplingStateLabel_->setToolTip(samplingHint);
    }
    if (samplingStateLabel_->accessibleName() != accessibleState) {
        samplingStateLabel_->setAccessibleName(accessibleState);
    }
    if (samplingStateLabel_->accessibleDescription() != samplingHint) {
        samplingStateLabel_->setAccessibleDescription(samplingHint);
    }
    if (pauseButton_->accessibleDescription() != samplingHint) {
        pauseButton_->setAccessibleDescription(samplingHint);
    }
    const QPalette::ColorRole foregroundRole = samplingPaused_ ? QPalette::WindowText : QPalette::PlaceholderText;
    if (samplingStateLabel_->foregroundRole() != foregroundRole) {
        samplingStateLabel_->setForegroundRole(foregroundRole);
    }
    const bool shouldShowState = !samplingState.isEmpty();
    if (samplingStateLabel_->isHidden() == shouldShowState) {
        samplingStateLabel_->setVisible(shouldShowState);
    }
}

void MainWindow::applySnapshot(const MemorySnapshot& snapshot)
{
    checkAbnormalGrowthProtection(snapshot);
    latestSnapshot_ = snapshot;
    hasSnapshot_ = true;
    closeOutOfScopeProcessDetails();
    historyChart_->appendSnapshot(snapshot, refreshIntervalMs_);
    if (displayUpdatesDeferred_) {
        processTreeUpdatePending_ = true;
    } else {
        updateCards(snapshot);
        scheduleProcessTreeUpdate();
        updateZramTable(snapshot);
        updateStatusLabel();
    }
    checkWarnings(snapshot);
    updateProcessDetails();
    updateSamplingControls();
}

void MainWindow::updateStatusLabel()
{
    if (!hasSnapshot_) {
        statusLabel_->setText(samplingPaused_ ? QStringLiteral("已暂停 · 尚无采样")
                                              : QStringLiteral("正在读取内存数据…"));
        return;
    }
    const MemorySnapshot& snapshot = latestSnapshot_;
    int approximateProcesses = 0;
    for (const ProcessMemory& process : snapshot.processes) {
        if (process.approximate) {
            ++approximateProcesses;
        }
    }
    const QString zramState = snapshot.zramDevices.isEmpty()
        ? QStringLiteral("未检测到 zram")
        : QStringLiteral("%1 个 zram 设备").arg(snapshot.zramDevices.size());
    const QString windowState = windowTracker_ == nullptr
        ? QStringLiteral("窗口标题不可用")
        : windowTracker_->isAvailable() ? QStringLiteral("KWin 窗口已关联") : QStringLiteral("KWin 窗口不可用");
    const QString windowCount = windowTracker_ != nullptr && windowTracker_->isAvailable()
        ? QStringLiteral("%1 个窗口").arg(windows_.size())
        : QStringLiteral("窗口标题不可用");
    statusLabel_->setText((samplingPaused_ ? QStringLiteral("已暂停 · 最后更新于 %1  ·  %2 个进程  ·  %3  ·  %4")
                                         : QStringLiteral("更新于 %1  ·  %2 个进程  ·  %3  ·  %4"))
                              .arg(snapshot.timestamp.toString(QStringLiteral("HH:mm:ss")))
                              .arg(snapshot.processes.size())
                              .arg(zramState)
                              .arg(windowCount));
    statusLabel_->setToolTip(QStringLiteral("进程数据：%1 个近似采样，%2 个读取时已退出或无权限；物理内存：%3；交换区：%4；%5")
                                 .arg(approximateProcesses)
                                 .arg(snapshot.processesSkipped)
                                 .arg(snapshot.memoryInfoComplete ? QStringLiteral("完整") : QStringLiteral("不完整"))
                                 .arg(snapshot.swapInfoComplete ? QStringLiteral("完整") : QStringLiteral("不完整"))
                                 .arg(windowState));
}

void MainWindow::updateCards(const MemorySnapshot& snapshot)
{
    QString physicalReadings;
    if (snapshot.memoryInfoComplete) {
        const double ratio = static_cast<double>(snapshot.memoryUsedBytes)
            / static_cast<double>(snapshot.memoryTotalBytes);
        const int progress = static_cast<int>(std::min(1000.0, std::max(0.0, ratio * 1000.0 + 0.5)));
        physicalProgress_->setValue(progress);
        if (physicalProgress_->accessibleName() != QStringLiteral("物理内存使用率")) {
            physicalProgress_->setAccessibleName(QStringLiteral("物理内存使用率"));
            physicalProgress_->setAccessibleDescription(QStringLiteral("根据 /proc/meminfo 的 MemAvailable 估算物理内存使用率；zram 实际 RAM 已包含在物理已用中。"));
        }
        physicalValue_->setText(QStringLiteral("%1 / %2")
                                    .arg(formatBytes(snapshot.memoryUsedBytes), formatBytes(snapshot.memoryTotalBytes)));
        physicalDetail_->setText(QStringLiteral("可用 %1").arg(formatBytes(snapshot.memoryAvailableBytes)));
        physicalReadings = QStringLiteral("物理已用 %1 / %2\n估算可用 %3 · 空闲 %4")
                               .arg(formatBytes(snapshot.memoryUsedBytes), formatBytes(snapshot.memoryTotalBytes),
                                    formatBytes(snapshot.memoryAvailableBytes),
                                    snapshot.memoryFreeReadable ? formatBytes(snapshot.memoryFreeBytes) : QStringLiteral("不可读"));
    } else {
        physicalProgress_->reset();
        if (physicalProgress_->accessibleName() != QStringLiteral("物理内存使用率：不可读")) {
            physicalProgress_->setAccessibleName(QStringLiteral("物理内存使用率：不可读"));
            physicalProgress_->setAccessibleDescription(QStringLiteral("无法完整读取 /proc/meminfo，当前没有有效的物理内存使用率。"));
        }
        physicalValue_->setText(QStringLiteral("不可用"));
        physicalDetail_->setText(QStringLiteral("估算可用不可读"));
        physicalReadings = snapshot.memoryFreeReadable
            ? QStringLiteral("估算可用不可读 · 空闲 %1").arg(formatBytes(snapshot.memoryFreeBytes))
            : QStringLiteral("无法完整读取 /proc/meminfo");
    }
    const QString physicalExplanation = physicalReadings + QStringLiteral("\n估算可用是 MemAvailable，包含内核认为可以回收的部分缓存；空闲是 MemFree。zram 占用的 RAM 已计入物理消耗，不重复扣减。估算可用不保证分配成功或不会 OOM。");
    physicalDetail_->setToolTip(physicalExplanation);
    physicalDetail_->setAccessibleDescription(physicalExplanation);

    std::uint64_t zramMemory = 0;
    std::uint64_t zramOriginal = 0;
    std::uint64_t zramCompressed = 0;
    std::uint64_t zramCapacity = 0;
    std::uint64_t zramFailedWrites = 0;
    bool zramFailedWritesOverflow = false;
    bool zramCapacityComplete = true;
    int readable = 0;
    int ioReadable = 0;
    for (const ZramDevice& device : snapshot.zramDevices) {
        if (device.ioStatisticsReadable) {
            ++ioReadable;
            if (device.failedWrites > std::numeric_limits<std::uint64_t>::max() - zramFailedWrites) {
                zramFailedWrites = std::numeric_limits<std::uint64_t>::max();
                zramFailedWritesOverflow = true;
            } else {
                zramFailedWrites += device.failedWrites;
            }
        }
        zramCapacityComplete = zramCapacityComplete && device.diskSizeReadable;
        if (device.diskSizeReadable) {
            zramCapacity += device.diskSizeBytes;
        }
        if (!device.statisticsReadable) {
            continue;
        }
        ++readable;
        zramMemory += device.memoryUsedBytes;
        zramOriginal += device.originalDataBytes;
        zramCompressed += device.compressedDataBytes;
    }
    memoryChart_->setMemory(snapshot.memoryInfoComplete ? snapshot.memoryTotalBytes : 0,
                            snapshot.memoryAvailableBytes, zramMemory, zramOriginal,
                            zramCapacityComplete ? zramCapacity : 0,
                            readable == snapshot.zramDevices.size());

    QString zramSummary;
    QString zramShortSummary;
    QString zramExplanation;
    if (snapshot.zramDevices.isEmpty()) {
        zramSummary = QStringLiteral("没有活动 zram 设备");
        zramShortSummary = zramSummary;
    } else {
        const bool statisticsComplete = readable == snapshot.zramDevices.size();
        const QString logicalData = readable == 0 ? QStringLiteral("不可读")
            : statisticsComplete ? formatBytes(zramOriginal)
                                 : QStringLiteral("部分 %1").arg(formatBytes(zramOriginal));
        const QString compressedData = readable == 0 ? QStringLiteral("不可读")
            : statisticsComplete ? formatBytes(zramCompressed)
                                 : QStringLiteral("部分 %1").arg(formatBytes(zramCompressed));
        const QString ramData = readable == 0 ? QStringLiteral("不可用")
            : statisticsComplete ? formatBytes(zramMemory)
                                 : QStringLiteral("部分 %1").arg(formatBytes(zramMemory));
        zramSummary = QStringLiteral("zram RAM %1 · 逻辑 %2 / %3")
                          .arg(ramData, logicalData, zramCapacityComplete
                                   ? formatBytes(zramCapacity) : QStringLiteral("容量不可读"));
        zramShortSummary = QStringLiteral("zram RAM %1").arg(ramData);
        const QString swapText = snapshot.swapInfoComplete ? formatBytes(snapshot.swapUsedBytes) : QStringLiteral("不可用");
        zramExplanation = QStringLiteral("zram 实际 RAM 已包含在物理已用中。\n压缩前数据 %1，压缩数据 %2。逻辑使用率不等同于交换槽位使用率。\n交换区已用 %3；%4/%5 个 zram 设备 mm_stat 可读，设备逻辑容量独立读取。")
                                  .arg(logicalData, compressedData, swapText)
                                  .arg(readable).arg(snapshot.zramDevices.size());
    }

    QString swapSummary;
    if (snapshot.swapInfoComplete && snapshot.swapTotalBytes > 0) {
        setMetricText(swapValue_, QStringLiteral("zram / 交换区"),
                      QStringLiteral("剩余 %1").arg(formatBytes(snapshot.swapFreeBytes)));
        swapSummary = QStringLiteral("交换已用 %1 / %2 · %3")
                          .arg(formatBytes(snapshot.swapUsedBytes), formatBytes(snapshot.swapTotalBytes),
                               formatPercent(snapshot.swapUsedBytes, snapshot.swapTotalBytes));
    } else {
        setMetricText(swapValue_, QStringLiteral("zram / 交换区"), QStringLiteral("--"));
        swapSummary = snapshot.swapInfoComplete ? QStringLiteral("未启用交换区")
                                                : QStringLiteral("无法读取交换区统计");
    }
    setMetricText(swapDetail_, QStringLiteral("zram / 交换区"),
                  zramShortSummary, true);
    const QString swapExplanation = QStringLiteral("所有交换区的剩余逻辑槽位（SwapFree），包含用作交换区的 zram；不是额外物理 RAM。zram 快满时，系统继续换出匿名页的余地会减少；这不能通过从 MemAvailable 再减一次 zram RAM 来修正。");
    const QString swapFreeSummary = snapshot.swapInfoComplete && snapshot.swapTotalBytes > 0
        ? QStringLiteral("交换区剩余 %1\n").arg(formatBytes(snapshot.swapFreeBytes)) : QString();
    const QString combinedExplanation = zramSummary + QLatin1Char('\n') + swapSummary + QLatin1Char('\n') + swapFreeSummary
        + (zramExplanation.isEmpty() ? swapExplanation : zramExplanation + QLatin1Char('\n') + swapExplanation);
    swapValue_->setToolTip(combinedExplanation);
    swapDetail_->setToolTip(combinedExplanation);

    setMetricText(pressureValue_, QStringLiteral("内存压力"), snapshot.memoryPressureReadable
                      ? QStringLiteral("阻塞 %1%")
                            .arg(QString::number(snapshot.memoryPressureSomeAvg10, 'f', 1))
                      : QStringLiteral("不可读"));
    const QString oomText = snapshot.oomKillCountReadable
        ? QStringLiteral("OOM 击杀 %1").arg(snapshot.oomKillCount)
        : QStringLiteral("OOM 计数不可读");
    setMetricText(pressureDetail_, QStringLiteral("内存压力"), snapshot.oomKillCountReadable
                      ? QStringLiteral("OOM %1").arg(snapshot.oomKillCount) : oomText, true);
    const QString pressureReadings = snapshot.memoryPressureReadable
        ? QStringLiteral("部分阻塞 %1% · 完全阻塞 %2%\n%3")
              .arg(QString::number(snapshot.memoryPressureSomeAvg10, 'f', 1),
                   QString::number(snapshot.memoryPressureFullAvg10, 'f', 1), oomText)
        : QStringLiteral("内存压力不可读\n%1").arg(oomText);
    const QString pressureExplanation = QStringLiteral("PSI 最近 10 秒平均值：部分阻塞为至少一个任务因内存压力停顿的时间比例；完全阻塞为所有非空闲任务同时停顿的比例。它表示已经发生的压力，不预测剩余可分配容量。\nOOM 击杀为本次开机以来内核杀死的进程数，不包含应用自身的分配失败、堆上限或用户态内存管理程序的终止。");
    pressureValue_->setToolTip(pressureReadings + QLatin1Char('\n') + pressureExplanation);
    pressureDetail_->setToolTip(pressureValue_->toolTip());
    const MemoryDiskUsage& tmpfsUsage = snapshot.tmpPathUsage;
    QStringList otherTmpfsDetails;
    for (const MemoryDiskUsage& disk : snapshot.memoryDisks) {
        if (!disk.tmpfs || disk.mountPoint == tmpfsUsage.filesystemMountPoint) {
            continue;
        }
        const QString usage = disk.readable && disk.totalBytes > 0
            ? QStringLiteral("%1 · 已用 %2 / %3")
                  .arg(formatPercent(disk.usedBytes, disk.totalBytes), formatBytes(disk.usedBytes),
                       formatBytes(disk.totalBytes))
            : QStringLiteral("不可读");
        otherTmpfsDetails.push_back(QStringLiteral("%1：%2").arg(disk.mountPoint, usage));
    }
    const QString otherTmpfsExplanation = otherTmpfsDetails.isEmpty()
        ? QString()
        : QStringLiteral("\n其他 tmpfs 挂载：\n%1").arg(otherTmpfsDetails.join(QLatin1Char('\n')));
    QString diskReadings;
    if (!snapshot.memoryDisksReadable) {
        setMetricText(memoryDiskValue_, QStringLiteral("内存盘用量 · /tmp"), QStringLiteral("不可读"));
        setMetricText(memoryDiskDetail_, QStringLiteral("内存盘用量 · /tmp"), QStringLiteral("无法读取挂载信息"), true);
        const QString diskExplanation = QStringLiteral("无法读取 /proc/self/mountinfo，无法判断 /tmp 是否为 tmpfs；用量暂不可用。此值不代表对应页当前实际驻留 RAM，也不与物理内存重复计数。");
        memoryDiskValue_->setToolTip(diskExplanation);
        memoryDiskDetail_->setToolTip(diskExplanation);
        diskReadings = diskExplanation;
    } else if (!snapshot.memoryDiskTmpPathReadable) {
        setMetricText(memoryDiskValue_, QStringLiteral("内存盘用量 · /tmp"), QStringLiteral("--"));
        setMetricText(memoryDiskDetail_, QStringLiteral("内存盘用量 · /tmp"), QStringLiteral("无法确认 /tmp 所在挂载"), true);
        diskReadings = QStringLiteral("无法确认 /tmp 的当前可见挂载；仅统计 mountinfo 中类型为 tmpfs 的内存文件系统。") + otherTmpfsExplanation;
        memoryDiskValue_->setToolTip(tooltipText(diskReadings));
        memoryDiskDetail_->setToolTip(memoryDiskValue_->toolTip());
    } else if (!tmpfsUsage.tmpfs) {
        setMetricText(memoryDiskValue_, QStringLiteral("内存盘用量 · /tmp"), QStringLiteral("--"));
        setMetricText(memoryDiskDetail_, QStringLiteral("内存盘用量 · /tmp"), QStringLiteral("/tmp 不是 tmpfs 内存盘"), true);
        const QString diskExplanation = tooltipText(QStringLiteral("mountinfo 中 /tmp 的当前可见挂载类型不是 tmpfs；不显示底层被覆盖挂载的用量。")
                                                    + otherTmpfsExplanation);
        memoryDiskValue_->setToolTip(diskExplanation);
        memoryDiskDetail_->setToolTip(diskExplanation);
        diskReadings = QStringLiteral("mountinfo 中 /tmp 的当前可见挂载类型不是 tmpfs；不显示底层被覆盖挂载的用量。") + otherTmpfsExplanation;
    } else if (!tmpfsUsage.readable || tmpfsUsage.totalBytes == 0) {
        setMetricText(memoryDiskValue_, QStringLiteral("内存盘用量 · /tmp"), QStringLiteral("不可读"));
        setMetricText(memoryDiskDetail_, QStringLiteral("内存盘用量 · /tmp"), QStringLiteral("无法读取文件系统容量"), true);
        const QString diskExplanation = tooltipText(QStringLiteral("/tmp 所在 tmpfs 已识别，但当前无法读取文件系统容量；用量暂不可用。此值不代表对应页当前实际驻留 RAM，也不与物理内存重复计数。")
                                                    + otherTmpfsExplanation);
        memoryDiskValue_->setToolTip(diskExplanation);
        memoryDiskDetail_->setToolTip(diskExplanation);
        diskReadings = QStringLiteral("/tmp 所在 tmpfs 已识别，但当前无法读取文件系统容量；用量暂不可用。此值不代表对应页当前实际驻留 RAM，也不与物理内存重复计数。") + otherTmpfsExplanation;
    } else {
        setMetricText(memoryDiskValue_, QStringLiteral("内存盘用量 · /tmp"),
                      formatPercent(tmpfsUsage.usedBytes, tmpfsUsage.totalBytes));
        setMetricText(memoryDiskDetail_, QStringLiteral("内存盘用量 · /tmp"), QStringLiteral("已用 %1 / %2")
                          .arg(formatBytes(tmpfsUsage.usedBytes), formatBytes(tmpfsUsage.totalBytes)), true);
        const QString diskExplanation = tmpfsUsage.filesystemMountPoint == QStringLiteral("/tmp")
            ? QStringLiteral("/tmp 挂载于 tmpfs：用量是文件系统使用情况，不等于实际驻留 RAM，也不与物理内存重复计数。")
            : QStringLiteral("/tmp 位于 %1 的 tmpfs 文件系统中；显示整个文件系统占用，不是 /tmp 目录独占用量，也不等于实际驻留 RAM，不与物理内存重复计数。")
                  .arg(tmpfsUsage.filesystemMountPoint);
        diskReadings = QStringLiteral("/tmp：%1 · 已用 %2 / %3 · 剩余 %4\n")
                           .arg(formatPercent(tmpfsUsage.usedBytes, tmpfsUsage.totalBytes),
                                formatBytes(tmpfsUsage.usedBytes), formatBytes(tmpfsUsage.totalBytes),
                                formatBytes(tmpfsUsage.availableBytes))
            + diskExplanation + otherTmpfsExplanation;
        const QString fullDiskExplanation = tooltipText(diskReadings);
        memoryDiskValue_->setToolTip(fullDiskExplanation);
        memoryDiskDetail_->setToolTip(fullDiskExplanation);
    }
    if (!snapshot.zramDevices.isEmpty()) {
        const QString coverage = QStringLiteral("%1/%2 个设备 io_stat 可读")
                                     .arg(ioReadable).arg(snapshot.zramDevices.size());
        const QString writeFailures = ioReadable == 0
            ? QStringLiteral("zram 设备累计写失败不可读（%1）。").arg(coverage)
            : QStringLiteral("zram 设备累计写失败 %1%2 次（%3%4），不代表当前仍在失败。")
                  .arg(zramFailedWritesOverflow ? QStringLiteral("至少 ") : QString(),
                       QString::number(zramFailedWrites),
                       ioReadable == snapshot.zramDevices.size() ? QString() : QStringLiteral("仅已读部分，"),
                       coverage);
        const QString details = swapDetail_->toolTip();
        const QString fullExplanation = details + QLatin1Char('\n') + writeFailures;
        swapValue_->setToolTip(fullExplanation);
        swapDetail_->setToolTip(fullExplanation);
    }
    swapValue_->setAccessibleDescription(swapValue_->toolTip());
    swapDetail_->setAccessibleDescription(swapDetail_->toolTip());
    pressureValue_->setAccessibleDescription(pressureValue_->toolTip());
    pressureDetail_->setAccessibleDescription(pressureDetail_->toolTip());
    memoryDiskValue_->setAccessibleDescription(diskReadings);
    memoryDiskDetail_->setAccessibleDescription(diskReadings);
    overviewDetails_ = QStringList{physicalExplanation, memoryChart_->detailsText(), diskReadings,
                                  swapDetail_->toolTip(), pressureDetail_->toolTip()}
                           .join(QStringLiteral("\n\n"));
    updateMemoryNotice(snapshot);
}

void MainWindow::updateMemoryNotice(const MemorySnapshot& snapshot)
{
    QStringList notices;
    bool critical = false;
    if (snapshot.memoryInfoComplete && snapshot.memoryTotalBytes > 0
        && snapshot.memoryAvailableBytes <= snapshot.memoryTotalBytes
        && belowAvailableThreshold(snapshot.memoryAvailableBytes, snapshot.memoryTotalBytes, 10)) {
        notices.push_back(QStringLiteral("估算可用偏低：%1（%2）")
                              .arg(formatBytes(snapshot.memoryAvailableBytes),
                                   formatPercent(snapshot.memoryAvailableBytes, snapshot.memoryTotalBytes)));
        critical = belowAvailableThreshold(snapshot.memoryAvailableBytes, snapshot.memoryTotalBytes, 5);
    }
    if (snapshot.swapInfoComplete && snapshot.swapTotalBytes > 0
        && snapshot.swapFreeBytes <= snapshot.swapTotalBytes
        && belowAvailableThreshold(snapshot.swapFreeBytes, snapshot.swapTotalBytes, 10)) {
        notices.push_back(QStringLiteral("交换区余量偏低：%1（%2）")
                              .arg(formatBytes(snapshot.swapFreeBytes),
                                   formatPercent(snapshot.swapFreeBytes, snapshot.swapTotalBytes)));
        critical = critical || belowAvailableThreshold(snapshot.swapFreeBytes, snapshot.swapTotalBytes, 5);
    }
    const MemoryDiskUsage& tmpUsage = snapshot.tmpPathUsage;
    if (snapshot.memoryDisksReadable && snapshot.memoryDiskTmpPathReadable
        && tmpUsage.tmpfs && tmpUsage.readable && tmpUsage.totalBytes > 0
        && tmpUsage.availableBytes <= tmpUsage.totalBytes
        && belowAvailableThreshold(tmpUsage.availableBytes, tmpUsage.totalBytes, 10)) {
        notices.push_back(QStringLiteral("/tmp 余量偏低：%1（%2）")
                              .arg(formatBytes(tmpUsage.availableBytes),
                                   formatPercent(tmpUsage.availableBytes, tmpUsage.totalBytes)));
        critical = critical || belowAvailableThreshold(tmpUsage.availableBytes, tmpUsage.totalBytes, 5);
    }
    if (snapshot.memoryPressureReadable && snapshot.memoryPressureSomeAvg10 >= 10.0) {
        notices.push_back(QStringLiteral("内存阻塞：部分 %1%，完全 %2%")
                              .arg(QString::number(snapshot.memoryPressureSomeAvg10, 'f', 1),
                                   QString::number(snapshot.memoryPressureFullAvg10, 'f', 1)));
        critical = critical || snapshot.memoryPressureSomeAvg10 >= 25.0
            || snapshot.memoryPressureFullAvg10 >= 10.0;
    }
    memoryNoticeDetails_ = notices.join(QLatin1Char('\n'));
    memoryNotice_->setText(notices.isEmpty() ? QString() : QStringLiteral("告警 · %1").arg(notices.size()));
    memoryNotice_->setAccessibleName(QStringLiteral("查看内存告警详情"));
    memoryNotice_->setAccessibleDescription(memoryNoticeDetails_);
    memoryNotice_->setVisible(!notices.isEmpty());
    if (notices.isEmpty()) {
        memoryNotice_->setToolTip(QString());
        return;
    }
    const bool dark = palette().color(QPalette::Window).lightnessF() < 0.5;
    QPalette noticePalette = palette();
    noticePalette.setColor(QPalette::Window, critical
        ? dark ? QColor(78, 37, 41) : QColor(255, 231, 231)
        : dark ? QColor(72, 55, 30) : QColor(255, 242, 215));
    noticePalette.setColor(QPalette::WindowText, critical
        ? dark ? QColor(255, 190, 190) : QColor(145, 30, 35)
        : dark ? QColor(255, 218, 149) : QColor(112, 70, 0));
    noticePalette.setColor(QPalette::Button, noticePalette.color(QPalette::Window));
    noticePalette.setColor(QPalette::ButtonText, noticePalette.color(QPalette::WindowText));
    memoryNotice_->setPalette(noticePalette);
    memoryNotice_->setToolTip(tooltipText(memoryNoticeDetails_ + QStringLiteral("\n\n点击查看完整读数。估算可用、交换区剩余或 /tmp 所在 tmpfs 的可用空间低于各自总量的 10% 时提示，低于 5% 时加深颜色。/tmp 提示表示其所在文件系统余量，不代表物理 RAM 余量。PSI 部分阻塞达到 10% 时提示，达到 25% 或完全阻塞达到 10% 时加深颜色。\n"
                                                                             "这里展示当前读数，不合并为 OOM 预测。桌面通知仍由设置中的告警开关和阈值控制。")));
}

void MainWindow::showOverviewDetails(const QString& title, const QString& details)
{
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("overviewDetailsDialog"));
    dialog.setWindowTitle(title);
    auto* layout = new QVBoxLayout(&dialog);
    auto* text = new QPlainTextEdit(&dialog);
    text->setObjectName(QStringLiteral("overviewDetailsText"));
    text->setAccessibleName(title);
    text->setReadOnly(true);
    text->setUndoRedoEnabled(false);
    text->setTabChangesFocus(true);
    text->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    text->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    text->setPlainText(details);
    text->document()->setDocumentMargin(10);
    layout->addWidget(text, 1);
    auto* buttons = new DialogButtonBox(QDialogButtonBox::Close, &dialog);
    buttons->setButtonText(QDialogButtonBox::Close, QStringLiteral("关闭"));
    auto* copy = buttons->addButton(QStringLiteral("复制全部"), QDialogButtonBox::ActionRole);
    copy->setObjectName(QStringLiteral("copyOverviewDetailsButton"));
    connect(copy, &QPushButton::clicked, &dialog, [text]() {
        QApplication::clipboard()->setText(text->toPlainText());
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    const QScreen* currentScreen = screen();
    dialog.resize(QSize(560, 360).boundedTo(currentScreen == nullptr
        ? QSize(560, 360) : currentScreen->availableGeometry().size()));
    text->setFocus();
    dialog.exec();
}

void MainWindow::updateProcessTree(const MemorySnapshot& snapshot)
{
    if (processTree_ == nullptr) {
        return;
    }

    processTreeIdleTimer_->stop();
    processTreeUpdatePending_ = false;
    updatingProcessTree_ = true;
    const int scrollPosition = processTree_->verticalScrollBar()->value();
    const int horizontalScrollPosition = processTree_->horizontalScrollBar()->value();
    const QModelIndex scrollAnchor = processTree_->indexAt(QPoint(0, 0));
    const QTreeWidgetItem* scrollAnchorItem = processTree_->itemAt(QPoint(0, 0));
    const QString scrollAnchorIdentity = scrollAnchorItem == nullptr
        ? QString() : scrollAnchorItem->data(0, kProcessIdentityRole).toString();
    const int scrollAnchorOffset = processTree_->visualRect(scrollAnchor).top();
    const QString filter = processFilter_->text().trimmed();
    const bool restoreAfterSearch = searchActive_ && filter.isEmpty();
    if (!searchActive_ && !filter.isEmpty()) {
        expansionBeforeSearch_.clear();
        for (auto iterator = processItems_.cbegin(); iterator != processItems_.cend(); ++iterator) {
            expansionBeforeSearch_.insert(iterator.key(), iterator.value()->isExpanded());
        }
        scrollAnchorBeforeSearch_ = scrollAnchorIdentity;
        scrollOffsetBeforeSearch_ = scrollAnchorOffset;
        scrollPositionBeforeSearch_ = scrollPosition;
    }
    searchActive_ = !filter.isEmpty();
    const QString currentIdentity = processTree_->currentItem() == nullptr ? QString()
        : processTree_->currentItem()->data(0, kProcessIdentityRole).toString();
    const int currentColumn = processTree_->currentColumn();
    const QModelIndexList selectedRows = processTree_->selectionModel()->selectedRows();
    const QString selectedIdentity = selectedRows.isEmpty() ? QString()
        : selectedRows.constFirst().data(kProcessIdentityRole).toString();
    QVector<QTreeWidgetItem*> expandedItems;
    for (QTreeWidgetItem* item : std::as_const(processItems_)) {
        if (item->isExpanded()) {
            expandedItems.push_back(item);
        }
    }
    const bool hadTree = processTree_->topLevelItemCount() > 0;
    QSet<QString> liveIdentities;
    QSet<QTreeWidgetItem*> newItems;
    const auto acquireItem = [this, &liveIdentities, &newItems](const QString& identity) {
        liveIdentities.insert(identity);
        auto* item = static_cast<ProcessTreeItem*>(processItems_.value(identity, nullptr));
        if (item == nullptr) {
            item = new ProcessTreeItem(static_cast<QTreeWidget*>(nullptr));
            item->setData(0, kProcessIdentityRole, identity);
            processItems_.insert(identity, item);
            newItems.insert(item);
        }
        return item;
    };
    const auto attachItem = [this](QTreeWidgetItem* item, QTreeWidgetItem* parent) {
        if (item->treeWidget() == processTree_ && item->parent() == parent) {
            return;
        }
        if (QTreeWidgetItem* oldParent = item->parent()) {
            oldParent->takeChild(oldParent->indexOfChild(item));
        } else if (item->treeWidget() == processTree_) {
            processTree_->takeTopLevelItem(processTree_->indexOfTopLevelItem(item));
        }
        if (parent != nullptr) {
            parent->addChild(item);
        } else {
            processTree_->addTopLevelItem(item);
        }
    };

    processTree_->setUpdatesEnabled(false);
    processTree_->setSortingEnabled(false);
    const int scope = defaultProcessScope_;
    const std::uint64_t currentUid = static_cast<std::uint64_t>(::getuid());
    const QColor highMemoryColor = processWarningColor(processTree_->palette());
    QHash<qint64, const ProcessMemory*> processesByPid;
    QHash<qint64, ProcessTreeItem*> itemsByPid;
    processesByPid.reserve(snapshot.processes.size());
    itemsByPid.reserve(snapshot.processes.size());
    QSet<qint64> inScopePids;
    QSet<qint64> visibleProcessPids;
    QSet<qint64> ancestryResolved;

    for (const ProcessMemory& process : snapshot.processes) {
        processesByPid.insert(process.pid, &process);
        if (processInScope(process, scope, currentUid)) {
            inScopePids.insert(process.pid);
            visibleProcessPids.insert(process.pid);
        }
    }
    for (const ProcessMemory& process : snapshot.processes) {
        if (!inScopePids.contains(process.pid) || ancestryResolved.contains(process.pid)) {
            continue;
        }
        QVector<qint64> ancestry;
        QSet<qint64> visited;
        qint64 currentPid = process.pid;
        while (currentPid > 0 && !ancestryResolved.contains(currentPid) && !visited.contains(currentPid)) {
            const ProcessMemory* current = processesByPid.value(currentPid, nullptr);
            if (current == nullptr) {
                break;
            }
            visited.insert(currentPid);
            ancestry.push_back(currentPid);
            const qint64 parentPid = current->ppid;
            const ProcessMemory* parent = processesByPid.value(parentPid, nullptr);
            if (parent == nullptr) {
                break;
            }
            visibleProcessPids.insert(parentPid);
            currentPid = parentPid;
        }
        for (const qint64 pid : ancestry) {
            ancestryResolved.insert(pid);
        }
    }

    for (const ProcessMemory& process : snapshot.processes) {
        if (!visibleProcessPids.contains(process.pid)) {
            continue;
        }

        const bool isFilteredParent = !inScopePids.contains(process.pid);
        auto* item = acquireItem(processIdentity(process.pid, process.startTimeTicks));
        item->setText(0, isFilteredParent ? QStringLiteral("范围外父进程") : process.name);
        item->setData(0, kProcessKindRole,
                      static_cast<int>(isFilteredParent ? ProcessItemKind::FilteredParent : ProcessItemKind::Process));
        item->setData(0, kProcessPidRole, process.pid);
        item->setData(0, kProcessStartTimeRole, numericData(process.startTimeTicks));
        bool matchesFilter = false;
        if (!isFilteredParent && !filter.isEmpty()) {
            QStringList processSearchParts{process.name, QString::number(process.pid), processUserLabel(process),
                                           process.command, process.executable};
            if (process.uid != std::numeric_limits<std::uint64_t>::max()) {
                processSearchParts.push_back(QString::number(process.uid));
            }
            matchesFilter = searchFieldsContain(processSearchParts, filter);
        }
        item->setData(0, kProcessFilterMatchRole, matchesFilter);
        item->setProcessToolTips(isFilteredParent ? nullptr : &process);
        item->setToolTip(0, isFilteredParent
                               ? tooltipText(QStringLiteral("PID %1\n此父进程位于当前筛选范围之外，仅用于保留父子关系。")
                                                 .arg(process.pid))
                               : QString());
        setNumericItem(item, 1, QString::number(process.pid), static_cast<std::uint64_t>(process.pid));
        if (isFilteredParent) {
            item->setText(2, QString());
            item->setText(3, QString());
            item->setText(4, QString());
            item->setData(2, Qt::UserRole, QVariant());
            item->setData(3, Qt::UserRole, QVariant());
            item->setData(4, Qt::UserRole, QVariant());
            item->setData(2, kMemoryShareRole, 0.0);
            item->setToolTip(2, QString());
            item->setToolTip(3, QString());
            item->setToolTip(4, QString());
        } else {
            const bool footprintExact = process.pssExact && process.swapPssExact;
            setNumericItem(item, 2, formatMemoryValue(process.pssBytes, process.pssExact), process.pssBytes);
            setNumericItem(item, 3, formatMemoryValue(process.swapPssBytes, process.swapPssExact), process.swapPssBytes);
            setNumericItem(item, 4, formatMemoryValue(process.footprintBytes(), footprintExact), process.footprintBytes());
            item->setData(2, kMemoryShareRole, snapshot.memoryInfoComplete && snapshot.memoryTotalBytes > 0
                              ? static_cast<double>(process.pssBytes) / static_cast<double>(snapshot.memoryTotalBytes) : 0.0);
            item->setToolTip(2, QStringLiteral("%1物理内存的 %2；条形长度表示占物理内存的比例。\n%3")
                                   .arg(process.pssExact ? QStringLiteral("占") : QStringLiteral("约占"),
                                        formatPercent(process.pssBytes, snapshot.memoryTotalBytes),
                                        process.pssExact ? QStringLiteral("驻留 PSS，按比例分摊共享页。")
                                                         : QStringLiteral("≈ 无法读取精确 PSS，使用 RSS 近似值，共享页可能重复；此值不触发告警。")));
            item->setToolTip(3, process.swapPssExact
                                   ? QStringLiteral("SwapPss：按共享比例分摊的逻辑交换量，不是压缩后 RAM。")
                                   : QStringLiteral("≈ 无法读取 SwapPss，使用 Swap 或 VmSwap 近似值，共享交换页可能重复。"));
            item->setToolTip(4, footprintExact
                                   ? QStringLiteral("驻留 PSS + 逻辑 SwapPss，不代表压缩后的实际 RAM。")
                                   : QStringLiteral("≈ 驻留与交换量之和包含近似采样，共享页可能重复。"));
        }
        item->setText(5, isFilteredParent ? QStringLiteral("范围外") : processUserLabel(process));
        item->setToolTip(5, QString());
        const bool highMemory = !isFilteredParent && snapshot.memoryInfoComplete && process.pssExact
            && exceedsWarningThreshold(process.residentBytes(), snapshot.memoryTotalBytes,
                                       static_cast<unsigned>(processWarningPercent_));
        item->setData(0, kHighMemoryRole, highMemory);
        const QBrush foreground = isFilteredParent
            ? QBrush(processTree_->palette().color(QPalette::PlaceholderText))
            : highMemory ? QBrush(highMemoryColor) : QBrush();
        item->setForeground(2, foreground);
        item->setForeground(0, foreground);
        itemsByPid.insert(process.pid, item);
    }

    QHash<qint64, QString> appKeyByWindowPid;
    QHash<QString, QString> appNameByKey;
    QHash<QString, QVector<WindowInfo>> windowsByApp;
    for (const WindowInfo& window : windows_) {
        if (!inScopePids.contains(window.pid) || !itemsByPid.contains(window.pid)) {
            continue;
        }
        const QString appKey = appKeyByWindowPid.value(window.pid, applicationKeyForWindow(window, processesByPid));
        appKeyByWindowPid.insert(window.pid, appKey);
        windowsByApp[appKey].push_back(window);
        if (!appNameByKey.contains(appKey)) {
            const ProcessMemory* process = processesByPid.value(window.pid, nullptr);
            const QString name = process == nullptr || process->name.isEmpty()
                ? (window.appId.isEmpty() ? QStringLiteral("应用") : window.appId)
                : process->name;
            appNameByKey.insert(appKey, name);
        }
    }

    QHash<QString, QSet<qint64>> processPidsByApp;
    QHash<qint64, QString> processAppKey;
    QHash<qint64, QString> resolvedAppKeyByPid;
    for (auto iterator = appKeyByWindowPid.cbegin(); iterator != appKeyByWindowPid.cend(); ++iterator) {
        resolvedAppKeyByPid.insert(iterator.key(), iterator.value());
    }
    for (const ProcessMemory& process : snapshot.processes) {
        if (!inScopePids.contains(process.pid)) {
            continue;
        }

        QString appKey;
        if (resolvedAppKeyByPid.contains(process.pid)) {
            appKey = resolvedAppKeyByPid.value(process.pid);
        } else {
            QVector<qint64> ancestry;
            QSet<qint64> visited;
            qint64 currentPid = process.pid;
            while (currentPid > 0 && !resolvedAppKeyByPid.contains(currentPid) && !visited.contains(currentPid)) {
                const ProcessMemory* current = processesByPid.value(currentPid, nullptr);
                if (current == nullptr) {
                    break;
                }
                visited.insert(currentPid);
                ancestry.push_back(currentPid);
                currentPid = current->ppid;
            }
            if (currentPid > 0 && resolvedAppKeyByPid.contains(currentPid)) {
                appKey = resolvedAppKeyByPid.value(currentPid);
            }
            for (const qint64 pid : ancestry) {
                resolvedAppKeyByPid.insert(pid, appKey);
            }
        }
        if (!appKey.isEmpty()) {
            processPidsByApp[appKey].insert(process.pid);
            processAppKey.insert(process.pid, appKey);
        }
    }

    const auto saturatingAdd = [](std::uint64_t left, std::uint64_t right) {
        constexpr std::uint64_t maximum = std::numeric_limits<std::uint64_t>::max();
        return right > maximum - left ? maximum : left + right;
    };

    QStringList appKeys = processPidsByApp.keys();
    std::sort(appKeys.begin(), appKeys.end(), [&appNameByKey](const QString& left, const QString& right) {
        return appNameByKey.value(left).localeAwareCompare(appNameByKey.value(right)) < 0;
    });
    for (const QString& appKey : appKeys) {
        const QSet<qint64>& appPids = processPidsByApp.value(appKey);
        const QVector<WindowInfo>& appWindows = windowsByApp.value(appKey);
        std::uint64_t pss = 0;
        std::uint64_t swapPss = 0;
        std::uint64_t footprint = 0;
        bool pssExact = true;
        bool swapPssExact = true;
        ProcessUserSummary appUsers;
        for (const qint64 pid : appPids) {
            const ProcessMemory* process = processesByPid.value(pid, nullptr);
            if (process == nullptr) {
                continue;
            }
            pss = saturatingAdd(pss, process->pssBytes);
            swapPss = saturatingAdd(swapPss, process->swapPssBytes);
            footprint = saturatingAdd(footprint, process->footprintBytes());
            pssExact = pssExact && process->pssExact;
            swapPssExact = swapPssExact && process->swapPssExact;
            appUsers.add(*process);
        }
        auto* applicationItem = acquireItem(QStringLiteral("application:%1").arg(appKey));
        const QString appName = appNameByKey.value(appKey, QStringLiteral("应用"));
        bool matchesFilter = false;
        if (!filter.isEmpty()) {
            QStringList searchParts{appNameByKey.value(appKey)};
            for (const WindowInfo& window : appWindows) {
                searchParts << window.title << window.appId << window.resourceName;
            }
            matchesFilter = searchFieldsContain(searchParts, filter);
        }
        const QStringList windowTitles = [&appWindows]() {
            QStringList titles;
            titles.reserve(appWindows.size());
            for (const WindowInfo& window : appWindows) {
                if (!window.title.trimmed().isEmpty()) {
                    titles.push_back(window.title);
                }
            }
            return titles;
        }();
        const QString windowSummary = windowTitles.isEmpty()
            ? appName : windowTitles.join(QStringLiteral(" / "));
        const QString windowDescription = windowTitles.isEmpty()
            ? QStringLiteral("标题不可用") : windowTitles.join(QLatin1Char('\n'));
        applicationItem->setText(0, windowSummary);
        applicationItem->setData(0, kProcessKindRole, static_cast<int>(ProcessItemKind::Application));
        applicationItem->setData(0, kProcessIdentityRole, QStringLiteral("application:%1").arg(appKey));
        applicationItem->setData(0, kProcessFilterMatchRole, matchesFilter);
        applicationItem->setToolTip(0, tooltipText(
            QStringLiteral("%1\n窗口：%2\n%3 个进程\n组内内存为各进程采样值之和，展开查看明细。%4")
                .arg(appName, windowDescription, QString::number(appPids.size()),
                     pssExact && swapPssExact ? QString()
                                              : QStringLiteral("\n≈ 表示组内含近似采样，共享页可能重复。"))
                + QStringLiteral("\n应用行已包含组内进程；展开行是明细，不要重复相加。进程归属依据窗口进程及其父子关系估算。")));
        const WindowInfo* representativeWindow = appWindows.isEmpty() ? nullptr : &appWindows.constFirst();
        const ProcessMemory* firstProcess = representativeWindow == nullptr ? nullptr
            : processesByPid.value(representativeWindow->pid, nullptr);
        applicationItem->setData(0, kApplicationOwnerPidRole, firstProcess == nullptr ? qint64{0} : firstProcess->pid);
        applicationItem->setData(0, kProcessStartTimeRole,
                                 firstProcess == nullptr ? QVariant() : numericData(firstProcess->startTimeTicks));
        QIcon appIcon = firstProcess != nullptr && firstProcess->pid == QCoreApplication::applicationPid()
            ? windowIcon() : QIcon();
        for (const WindowInfo& appWindow : appWindows) {
            if (!appIcon.isNull()) {
                break;
            }
            appIcon = resolveProcessIcon(firstProcess, &appWindow);
        }
        if (appIcon.isNull()) {
            appIcon = style()->standardIcon(QStyle::SP_ComputerIcon);
        }
        applicationItem->setIcon(0, appIcon);
        setNumericItem(applicationItem, 1, QStringLiteral("%1 个进程").arg(appPids.size()),
                       static_cast<std::uint64_t>(appPids.size()));
        setNumericItem(applicationItem, 2, formatMemoryValue(pss, pssExact), pss);
        applicationItem->setData(2, kMemoryShareRole, snapshot.memoryInfoComplete && snapshot.memoryTotalBytes > 0
                                   ? static_cast<double>(pss) / static_cast<double>(snapshot.memoryTotalBytes) : 0.0);
        applicationItem->setToolTip(2, QStringLiteral("组内进程合计占物理内存的 %1；条形长度表示占物理内存的比例。%2")
                                          .arg(formatPercent(pss, snapshot.memoryTotalBytes),
                                               pssExact ? QString()
                                                        : QStringLiteral("\n≈ 包含 RSS 近似值，共享页可能重复，展开查看各进程。")));
        setNumericItem(applicationItem, 3, formatMemoryValue(swapPss, swapPssExact), swapPss);
        setNumericItem(applicationItem, 4, formatMemoryValue(footprint, pssExact && swapPssExact), footprint);
        applicationItem->setToolTip(3, swapPssExact
                                          ? QStringLiteral("组内逻辑 SwapPss 之和，不是压缩后 RAM。")
                                          : QStringLiteral("≈ 组内交换量包含 Swap 或 VmSwap 近似值，共享页可能重复。"));
        applicationItem->setToolTip(4, pssExact && swapPssExact
                                          ? QStringLiteral("组内驻留 PSS + 逻辑 SwapPss 之和。")
                                          : QStringLiteral("≈ 组内驻留与交换量之和包含近似采样，共享页可能重复。"));
        applicationItem->setText(5, appUsers.displayLabel());
        applicationItem->setToolTip(5, appUsers.toolTip());
        attachItem(applicationItem, nullptr);
        if (newItems.contains(applicationItem)) {
            applicationItem->setExpanded(true);
        }

        for (const qint64 pid : appPids) {
            ProcessTreeItem* item = itemsByPid.value(pid, nullptr);
            if (item == nullptr) {
                continue;
            }
            const ProcessMemory* process = processesByPid.value(pid, nullptr);
            const bool parentInApp = process != nullptr && appPids.contains(process->ppid);
            ProcessTreeItem* parentItem = parentInApp ? itemsByPid.value(process->ppid, nullptr) : nullptr;
            if (parentItem != nullptr && parentItem != item) {
                attachItem(item, parentItem);
            } else {
                attachItem(item, applicationItem);
            }
            item->setIcon(0, QIcon());
        }
    }

    QSet<qint64> backgroundPids;
    QVector<qint64> backgroundRoots;
    backgroundRoots.reserve(inScopePids.size());
    for (const qint64 pid : inScopePids) {
        if (!processAppKey.contains(pid)) {
            backgroundPids.insert(pid);
            backgroundRoots.push_back(pid);
        }
    }
    QSet<qint64> backgroundAncestryResolved;
    for (const qint64 pid : backgroundRoots) {
        const ProcessMemory* process = processesByPid.value(pid, nullptr);
        if (process == nullptr || backgroundAncestryResolved.contains(process->ppid)) {
            continue;
        }
        QSet<qint64> ancestry;
        QVector<qint64> visitedAncestry;
        qint64 parentPid = process->ppid;
        while (parentPid > 0 && !ancestry.contains(parentPid)
               && !backgroundAncestryResolved.contains(parentPid)
               && visibleProcessPids.contains(parentPid)
               && !processAppKey.contains(parentPid)) {
            ancestry.insert(parentPid);
            visitedAncestry.push_back(parentPid);
            backgroundPids.insert(parentPid);
            const ProcessMemory* parent = processesByPid.value(parentPid, nullptr);
            if (parent == nullptr) {
                break;
            }
            parentPid = parent->ppid;
        }
        for (const qint64 ancestorPid : visitedAncestry) {
            backgroundAncestryResolved.insert(ancestorPid);
        }
    }
    for (const qint64 pid : visibleProcessPids) {
        if (inScopePids.contains(pid) || backgroundPids.contains(pid)) {
            continue;
        }
        const ProcessMemory* process = processesByPid.value(pid, nullptr);
        if (process != nullptr) {
            liveIdentities.remove(processIdentity(process->pid, process->startTimeTicks));
        }
    }
    ProcessTreeItem* backgroundGroup = nullptr;
    if (!backgroundPids.isEmpty()) {
        std::uint64_t pss = 0;
        std::uint64_t swapPss = 0;
        std::uint64_t footprint = 0;
        std::uint64_t processCount = 0;
        bool pssExact = true;
        bool swapPssExact = true;
        ProcessUserSummary backgroundUsers;
        for (const qint64 pid : backgroundPids) {
            if (!inScopePids.contains(pid)) {
                continue;
            }
            const ProcessMemory* process = processesByPid.value(pid, nullptr);
            if (process == nullptr) {
                continue;
            }
            pss = saturatingAdd(pss, process->pssBytes);
            swapPss = saturatingAdd(swapPss, process->swapPssBytes);
            footprint = saturatingAdd(footprint, process->footprintBytes());
            ++processCount;
            pssExact = pssExact && process->pssExact;
            swapPssExact = swapPssExact && process->swapPssExact;
            backgroundUsers.add(*process);
        }

        if (processCount > 0) {
            backgroundGroup = acquireItem(QStringLiteral("process-group:background"));
            backgroundGroup->setText(0, QStringLiteral("后台与未关联应用进程"));
            backgroundGroup->setData(0, kProcessKindRole, static_cast<int>(ProcessItemKind::ProcessGroup));
            backgroundGroup->setData(0, kProcessFilterMatchRole,
                                     !filter.isEmpty() && backgroundGroup->text(0).contains(filter, Qt::CaseInsensitive));
            backgroundGroup->setText(5, backgroundUsers.displayLabel());
            backgroundGroup->setToolTip(5, backgroundUsers.toolTip());
            backgroundGroup->setToolTip(0, QStringLiteral("%1 个当前范围内进程的合计。应用归属根据已检测窗口及进程父子关系估算；无法归属的进程列在此组。展开后查看进程明细，勿将此合计与子项重复相加。%2")
                                            .arg(processCount)
                                            .arg(pssExact && swapPssExact ? QString()
                                                                          : QStringLiteral("\n≈ 组内含近似采样，共享页可能重复。")));
            backgroundGroup->setIcon(0, style()->standardIcon(QStyle::SP_ComputerIcon));
            setNumericItem(backgroundGroup, 1, QStringLiteral("%1 个进程").arg(processCount), processCount);
            setNumericItem(backgroundGroup, 2, formatMemoryValue(pss, pssExact), pss);
            backgroundGroup->setData(2, kMemoryShareRole, snapshot.memoryInfoComplete && snapshot.memoryTotalBytes > 0
                                         ? static_cast<double>(pss) / static_cast<double>(snapshot.memoryTotalBytes) : 0.0);
            backgroundGroup->setToolTip(2, QStringLiteral("组内进程 PSS 合计，占物理内存的 %1。展开后的进程是明细，不要再次相加。%2")
                                              .arg(formatPercent(pss, snapshot.memoryTotalBytes),
                                                   pssExact ? QString()
                                                            : QStringLiteral("\n≈ 包含 RSS 近似值，共享页可能重复。")));
            setNumericItem(backgroundGroup, 3, formatMemoryValue(swapPss, swapPssExact), swapPss);
            setNumericItem(backgroundGroup, 4, formatMemoryValue(footprint, pssExact && swapPssExact), footprint);
            backgroundGroup->setToolTip(3, swapPssExact
                                              ? QStringLiteral("组内逻辑 SwapPss 之和，不是压缩后 RAM。")
                                              : QStringLiteral("≈ 组内交换量包含 Swap 或 VmSwap 近似值，共享页可能重复。"));
            backgroundGroup->setToolTip(4, pssExact && swapPssExact
                                              ? QStringLiteral("组内驻留 PSS + 逻辑 SwapPss 之和。")
                                              : QStringLiteral("≈ 组内驻留与交换量之和包含近似采样，共享页可能重复。"));
            attachItem(backgroundGroup, nullptr);
            if (newItems.contains(backgroundGroup)) {
                backgroundGroup->setExpanded(true);
            }
        }
    }
    for (const qint64 pid : backgroundPids) {
        ProcessTreeItem* item = itemsByPid.value(pid, nullptr);
        if (item == nullptr) {
            continue;
        }
        const ProcessMemory* process = processesByPid.value(pid, nullptr);
        const bool parentInBackground = process != nullptr && backgroundPids.contains(process->ppid);
        ProcessTreeItem* parentItem = parentInBackground ? itemsByPid.value(process->ppid, nullptr) : nullptr;
        if (parentItem != nullptr && parentItem != item) {
            attachItem(item, parentItem);
            item->setIcon(0, QIcon());
        } else {
            const QIcon processIcon = process != nullptr && processInScope(*process, scope, currentUid)
                ? resolveProcessIcon(process, nullptr) : QIcon();
            item->setIcon(0, processIcon);
            attachItem(item, backgroundGroup);
            if (newItems.contains(item) && !hadTree) {
                item->setExpanded(true);
            }
        }
    }

    QList<QTreeWidgetItem*> removedItems;
    for (auto iterator = processItems_.begin(); iterator != processItems_.end();) {
        if (liveIdentities.contains(iterator.key())) {
            ++iterator;
            continue;
        }
        QTreeWidgetItem* item = iterator.value();
        if (QTreeWidgetItem* parent = item->parent()) {
            parent->takeChild(parent->indexOfChild(item));
        } else if (item->treeWidget() == processTree_) {
            processTree_->takeTopLevelItem(processTree_->indexOfTopLevelItem(item));
        }
        removedItems.push_back(item);
        expansionBeforeSearch_.remove(iterator.key());
        iterator = processItems_.erase(iterator);
    }
    for (QTreeWidgetItem* item : std::as_const(expandedItems)) {
        if (item->treeWidget() == processTree_ && !item->isExpanded()) {
            item->setExpanded(true);
        }
    }
    qDeleteAll(removedItems);
    QTreeWidgetItem* currentItem = processItems_.value(currentIdentity, nullptr);
    if (!currentIdentity.isEmpty()
        && (processTree_->currentItem() != currentItem || processTree_->currentColumn() != currentColumn)) {
        processTree_->setCurrentItem(currentItem, currentColumn, QItemSelectionModel::NoUpdate);
    }
    QTreeWidgetItem* selectedItem = processItems_.value(selectedIdentity, nullptr);
    if (selectedItem == nullptr) {
        processTree_->clearSelection();
    } else if (!selectedItem->isSelected()) {
        processTree_->clearSelection();
        selectedItem->setSelected(true);
    }

    if (restoreAfterSearch) {
        for (auto iterator = expansionBeforeSearch_.cbegin(); iterator != expansionBeforeSearch_.cend(); ++iterator) {
            if (QTreeWidgetItem* item = processItems_.value(iterator.key(), nullptr)) {
                item->setExpanded(iterator.value());
            }
        }
        expansionBeforeSearch_.clear();
    }
    QSet<QString> titleMatchedApps;
    QSet<QString> titleMatchedIdentities;
    if (!filter.isEmpty()) {
        for (const WindowInfo& window : windows_) {
            if (inScopePids.contains(window.pid)
                && searchFieldsContain({window.title, window.appId, window.resourceName}, filter)) {
                const QString appKey = appKeyByWindowPid.value(window.pid);
                if (!appKey.isEmpty()) {
                    titleMatchedApps.insert(appKey);
                    titleMatchedIdentities.insert(QStringLiteral("application:%1").arg(appKey));
                }
            }
        }
    }
    const bool backgroundTitleMatches = backgroundGroup != nullptr && !filter.isEmpty()
        && backgroundGroup->text(0).contains(filter, Qt::CaseInsensitive);
    if (filter.isEmpty()) {
        for (QTreeWidgetItem* item : std::as_const(processItems_)) {
            item->setHidden(false);
        }
    } else {
        struct VisibilityFrame final {
            QTreeWidgetItem* item = nullptr;
            bool inheritedMatch = false;
            bool matchesGroup = false;
            bool descendantMatches = false;
            int nextChild = 0;
        };
        const auto matchesGroupTitle = [&titleMatchedIdentities, backgroundGroup, backgroundTitleMatches](
                                           const QTreeWidgetItem* item) {
            return (item == backgroundGroup && backgroundTitleMatches)
                || (item->data(0, kProcessKindRole).toInt() == static_cast<int>(ProcessItemKind::Application)
                    && titleMatchedIdentities.contains(item->data(0, kProcessIdentityRole).toString()));
        };
        for (int index = 0; index < processTree_->topLevelItemCount(); ++index) {
            QTreeWidgetItem* root = processTree_->topLevelItem(index);
            QVector<VisibilityFrame> pending{{root, false, matchesGroupTitle(root)}};
            while (!pending.isEmpty()) {
                VisibilityFrame& current = pending.last();
                if (current.nextChild < current.item->childCount()) {
                    QTreeWidgetItem* child = current.item->child(current.nextChild++);
                    const bool inheritedMatch = current.inheritedMatch || current.matchesGroup;
                    pending.push_back({child, inheritedMatch, matchesGroupTitle(child)});
                    continue;
                }

                const bool ownMatch = current.inheritedMatch || current.matchesGroup
                    || current.item->data(0, kProcessFilterMatchRole).toBool();
                const bool visible = ownMatch || current.descendantMatches;
                current.item->setHidden(!visible);
                const QString identity = current.item->data(0, kProcessIdentityRole).toString();
                if (!expansionBeforeSearch_.contains(identity)) {
                    expansionBeforeSearch_.insert(identity, current.item->isExpanded());
                }
                if (current.descendantMatches) {
                    current.item->setExpanded(true);
                }
                pending.pop_back();
                if (!pending.isEmpty()) {
                    pending.last().descendantMatches = pending.last().descendantMatches || visible;
                }
            }
        }
    }

    processTree_->setSortingEnabled(true);

    processTree_->doItemsLayout();
    if (restoreAfterSearch) {
        if (QTreeWidgetItem* item = processItems_.value(scrollAnchorBeforeSearch_, nullptr);
            isTreeItemVisible(item)) {
            processTree_->scrollToItem(item, QAbstractItemView::PositionAtTop);
            processTree_->verticalScrollBar()->setValue(processTree_->verticalScrollBar()->value() - scrollOffsetBeforeSearch_);
        } else {
            processTree_->verticalScrollBar()->setValue(scrollPositionBeforeSearch_);
        }
        scrollAnchorBeforeSearch_.clear();
    } else if (QTreeWidgetItem* item = processItems_.value(scrollAnchorIdentity, nullptr);
               isTreeItemVisible(item)) {
        processTree_->scrollToItem(item, QAbstractItemView::PositionAtTop);
        processTree_->verticalScrollBar()->setValue(processTree_->verticalScrollBar()->value() - scrollAnchorOffset);
    } else {
        processTree_->verticalScrollBar()->setValue(scrollPosition);
    }
    processTree_->horizontalScrollBar()->setValue(horizontalScrollPosition);
    processTree_->setUpdatesEnabled(true);
    processTree_->viewport()->update();
    updatingProcessTree_ = false;

    int scopeCount = 0;
    int matchCount = 0;
    QSet<QString> matchedApps;
    std::uint64_t scopePssBytes = 0;
    std::uint64_t allProcessPssBytes = 0;
    int approximatePssProcesses = 0;
    int approximateScopePssProcesses = 0;
    for (const ProcessMemory& process : snapshot.processes) {
        allProcessPssBytes = saturatingAdd(allProcessPssBytes, process.pssBytes);
        if (!process.pssExact) {
            ++approximatePssProcesses;
        }
        if (!processInScope(process, scope, currentUid)) {
            continue;
        }
        ++scopeCount;
        scopePssBytes = saturatingAdd(scopePssBytes, process.pssBytes);
        if (!process.pssExact) {
            ++approximateScopePssProcesses;
        }
        const ProcessTreeItem* item = itemsByPid.value(process.pid, nullptr);
        const bool matches = filter.isEmpty() || titleMatchedApps.contains(processAppKey.value(process.pid))
            || (backgroundTitleMatches && backgroundPids.contains(process.pid))
            || (item != nullptr && item->data(0, kProcessFilterMatchRole).toBool());
        if (matches) {
            ++matchCount;
            if (processAppKey.contains(process.pid)) {
                matchedApps.insert(processAppKey.value(process.pid));
            }
        }
    }
    tableSummaryLabel_->setText(filter.isEmpty()
                                    ? QStringLiteral("%1 个进程 · %2 个应用").arg(scopeCount).arg(processPidsByApp.size())
                                    : QStringLiteral("匹配 %1 个进程 · %2 个应用").arg(matchCount).arg(matchedApps.size()));
    QString accountingDetails;
    if (!snapshot.memoryInfoComplete) {
        accountingDetails = QStringLiteral("当前范围 PSS %1 · 全部已读进程 PSS %2 · 系统占用不可读")
                                .arg(formatMemoryValue(scopePssBytes, approximateScopePssProcesses == 0),
                                     formatMemoryValue(allProcessPssBytes, approximatePssProcesses == 0));
    } else if (allProcessPssBytes <= snapshot.memoryUsedBytes) {
        accountingDetails = QStringLiteral("当前范围 PSS %1 · 全部已读进程 PSS %2 · 与系统估算占用差额 %3")
                                .arg(formatMemoryValue(scopePssBytes, approximateScopePssProcesses == 0),
                                     formatMemoryValue(allProcessPssBytes, approximatePssProcesses == 0),
                                     formatMemoryValue(snapshot.memoryUsedBytes - allProcessPssBytes,
                                                       approximatePssProcesses == 0));
    } else {
        accountingDetails = QStringLiteral("当前范围 PSS %1 · 全部已读进程 PSS %2 · 进程 PSS 超出系统估算 %3")
                                .arg(formatMemoryValue(scopePssBytes, approximateScopePssProcesses == 0),
                                     formatMemoryValue(allProcessPssBytes, approximatePssProcesses == 0),
                                     formatMemoryValue(allProcessPssBytes - snapshot.memoryUsedBytes,
                                                       approximatePssProcesses == 0));
    }
    processAccountingLabel_->setText(QStringLiteral("范围 PSS %1 · 系统 %2")
                                        .arg(formatMemoryValue(scopePssBytes, approximateScopePssProcesses == 0),
                                             snapshot.memoryInfoComplete ? formatBytes(snapshot.memoryUsedBytes)
                                                                         : QStringLiteral("不可读")));
    processAccountingLabel_->setAccessibleDescription(accountingDetails);
    processAccountingLabel_->setToolTip(accountingDetails + QStringLiteral("\n\n") + QStringLiteral(
        "左侧系统估算占用 = MemTotal - MemAvailable；右侧 PSS 是逐进程按比例分摊共享驻留页后的合计，两者口径不同，不应要求相等。\n"
        "全部已读进程合计包含当前范围之外的进程；应用行只汇总当前范围内按窗口进程及父子关系关联的进程。应用行与展开的进程明细不可重复相加。\n"
        "差额只是系统估算占用与已读进程 PSS 的算术差，不是精确的内核或缓存用量：其中可能包含内核、缓存等未由进程 PSS 解释的部分，也受 MemAvailable 估算、进程读取权限、进程退出及逐个读取期间变化影响。\n"
        "%1 个进程的 PSS 使用 RSS 近似值；另有 %2 个进程在本轮读取时跳过。数值来自同一轮采样，但 /proc 不是原子快照。")
        .arg(approximatePssProcesses)
        .arg(snapshot.processesSkipped));
    const QStringList scopeNames{QStringLiteral("我的进程"), QStringLiteral("所有进程"), QStringLiteral("其他用户 / 系统")};
    processScopeLabel_->setText(scopeNames.value(scope));
    static_cast<ProcessTreeWidget*>(processTree_)->setUserColumnRelevant(scope != 0);
    const bool empty = matchCount == 0 && matchedApps.isEmpty();
    processEmptyLabel_->setText(filter.isEmpty()
                                   ? QStringLiteral("当前范围内没有可显示的进程\n可在设置中调整进程范围")
                                   : QStringLiteral("没有匹配的应用或进程\n换个关键词，或按 Esc 清空搜索"));
    processEmptyLabel_->setVisible(empty);
    static_cast<ProcessTreeWidget*>(processTree_)->updateEmptyStateMinimumHeight();
}

void MainWindow::scheduleProcessTreeUpdate()
{
    if (!hasSnapshot_ || processTree_ == nullptr) {
        return;
    }
    processTreeUpdatePending_ = true;
    if (displayUpdatesDeferred_ || processTreeIdleTimer_->isActive()
        || processTree_->verticalScrollBar()->isSliderDown()) {
        return;
    }
    processTreeUpdatePending_ = false;
    updateProcessTree(latestSnapshot_);
}

void MainWindow::updateZramTable(const MemorySnapshot& snapshot)
{
    zramTable_->setUpdatesEnabled(false);
    if (snapshot.zramDevices.isEmpty()) {
        if (zramTable_->columnSpan(0, 0) == 1) {
            zramTable_->clearContents();
        }
        zramTable_->setRowCount(1);
        setTextItem(zramTable_, 0, 0, QStringLiteral("未检测到 zram 设备"));
        zramTable_->setSpan(0, 0, 1, zramTable_->columnCount());
        zramTable_->setCurrentItem(nullptr);
        zramTable_->clearSelection();
        zramTable_->horizontalScrollBar()->setValue(0);
        zramSummaryLabel_->setText(QStringLiteral("没有设备"));
        zramSummaryLabel_->setToolTip(QString());
        zramSummaryLabel_->setAccessibleDescription(QStringLiteral("没有检测到 zram 设备。"));
        zramTable_->setAccessibleDescription(QStringLiteral("没有检测到 zram 设备。"));
        zramTable_->setUpdatesEnabled(true);
        updateZramCards(snapshot);
        scheduleZramPresentationUpdate();
        return;
    }

    QString currentDevice;
    const int currentColumn = zramTable_->currentColumn();
    if (zramTable_->currentRow() >= 0 && zramTable_->item(zramTable_->currentRow(), 0) != nullptr) {
        currentDevice = zramTable_->item(zramTable_->currentRow(), 0)->text();
    }
    QItemSelectionModel* selectionModel = zramTable_->selectionModel();
    const QModelIndexList selectedRows = selectionModel->selectedRows();
    const QString selectedDevice = selectedRows.isEmpty() ? QString() : selectedRows.constFirst().data().toString();
    if (zramTable_->columnSpan(0, 0) > 1) {
        zramTable_->clearSpans();
        zramTable_->clearContents();
    }
    const int rowCount = static_cast<int>(snapshot.zramDevices.size());
    zramTable_->setRowCount(rowCount);
    int readable = 0;
    int currentRow = -1;
    int selectedRow = -1;
    for (int row = 0; row < rowCount; ++row) {
        const ZramDevice& device = snapshot.zramDevices.at(row);
        if (device.name == currentDevice) {
            currentRow = row;
        }
        if (device.name == selectedDevice) {
            selectedRow = row;
        }
        setTextItem(zramTable_, row, 0, device.name);
        const QString writeFailures = device.ioStatisticsReadable
            ? QString::number(device.failedWrites) : QStringLiteral("不可读");
        const QString memoryLimit = !device.memoryLimitReadable ? QStringLiteral("不可读")
            : device.memoryLimitBytes == 0 ? QStringLiteral("未设置") : formatBytes(device.memoryLimitBytes);
        zramTable_->item(row, 0)->setToolTip(QStringLiteral("设备累计写失败：%1\nzram RAM 限额：%2\n历史写失败计数不代表当前仍在失败；RAM 限额与设备逻辑容量不同。")
                                              .arg(writeFailures, memoryLimit));
        setTextItem(zramTable_, row, 1, device.compressionAlgorithm.isEmpty()
                       ? QStringLiteral("不可读") : device.compressionAlgorithm);
        if (device.diskSizeReadable) {
            setNumericItem(zramTable_, row, 2, formatBytes(device.diskSizeBytes), device.diskSizeBytes);
        } else {
            setTextItem(zramTable_, row, 2, QStringLiteral("不可读"));
        }
        if (!device.statisticsReadable) {
            for (int column = 3; column <= 5; ++column) {
                setTextItem(zramTable_, row, column, QStringLiteral("不可读"));
            }
            setTextItem(zramTable_, row, 6, QStringLiteral("--"));
            zramTable_->item(row, 6)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            continue;
        }

        ++readable;
        setNumericItem(zramTable_, row, 3, formatBytes(device.originalDataBytes), device.originalDataBytes);
        setNumericItem(zramTable_, row, 4, formatBytes(device.compressedDataBytes), device.compressedDataBytes);
        setNumericItem(zramTable_, row, 5, formatBytes(device.memoryUsedBytes), device.memoryUsedBytes);
        const QString ratio = device.compressedDataBytes == 0
            ? QStringLiteral("--")
            : QStringLiteral("%1×").arg(QString::number(static_cast<double>(device.originalDataBytes)
                                                         / static_cast<double>(device.compressedDataBytes), 'f', 2));
        setTextItem(zramTable_, row, 6, ratio);
        zramTable_->item(row, 6)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    if (currentRow >= 0) {
        if (zramTable_->currentRow() != currentRow || zramTable_->currentColumn() != currentColumn) {
            zramTable_->setCurrentCell(currentRow, currentColumn, QItemSelectionModel::NoUpdate);
        }
    } else if (!currentDevice.isEmpty()) {
        zramTable_->setCurrentItem(nullptr, QItemSelectionModel::NoUpdate);
    }
    if (selectedRow < 0) {
        zramTable_->clearSelection();
    } else if (!zramTable_->item(selectedRow, 0)->isSelected()) {
        selectionModel->select(zramTable_->model()->index(selectedRow, 0),
                               QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    zramSummaryLabel_->setText(QStringLiteral("%1/%2 个设备占用可读").arg(readable).arg(snapshot.zramDevices.size()));
    const qsizetype unreadable = snapshot.zramDevices.size() - readable;
    const QString accessDescription = unreadable == 0
        ? QStringLiteral("已检测到 %1 个 zram 设备，全部设备的占用统计均可读。")
              .arg(snapshot.zramDevices.size())
        : QStringLiteral("检测到 %1 个 zram 设备，其中 %2 个占用统计可读、%3 个不可读。不可读设备的统计项已标明。")
              .arg(snapshot.zramDevices.size()).arg(readable).arg(unreadable);
    const QString readingExplanation = QStringLiteral("此状态仅统计 mm_stat 的逻辑数据、压缩数据与实际占用。容量、算法、RAM 限额与写失败计数独立读取，读取状态见各项。");
    zramSummaryLabel_->setToolTip(readingExplanation);
    zramSummaryLabel_->setAccessibleDescription(accessDescription + readingExplanation);
    zramTable_->setAccessibleDescription(accessDescription + readingExplanation);
    zramTable_->setUpdatesEnabled(true);
    updateZramCards(snapshot);
    scheduleZramPresentationUpdate();
}

void MainWindow::updateZramCards(const MemorySnapshot& snapshot)
{
    auto* cardList = qobject_cast<QVBoxLayout*>(zramCardsContainer_->layout());
    if (cardList == nullptr) {
        return;
    }
    const QString description = zramTable_->accessibleDescription();
    zramCardsContainer_->setAccessibleName(QStringLiteral("zram 设备卡片"));
    zramCardsContainer_->setAccessibleDescription(description);
    zramCardsEmptyLabel_->setVisible(snapshot.zramDevices.isEmpty());
    zramCardsEmptyLabel_->setAccessibleDescription(description);

    QSet<QString> currentNames;
    const QModelIndexList selectedRows = zramTable_->selectionModel()->selectedRows();
    const QString selectedDevice = selectedRows.isEmpty()
        ? QString() : selectedRows.constFirst().data().toString();
    for (qsizetype index = 0; index < snapshot.zramDevices.size(); ++index) {
        const ZramDevice& device = snapshot.zramDevices.at(index);
        currentNames.insert(device.name);
        QWidget* card = zramCardWidgets_.value(device.name, nullptr);
        QPushButton* heading = zramCardHeadings_.value(device.name, nullptr);
        QVector<QLabel*> fields = zramCardFields_.value(device.name);
        if (card == nullptr) {
            auto* frame = new QFrame(zramCardsContainer_);
            card = frame;
            card->setObjectName(QStringLiteral("zramCard_%1").arg(device.name));
            frame->setFrameShape(QFrame::StyledPanel);
            auto* cardLayout = new QVBoxLayout(card);
            cardLayout->setContentsMargins(12, 10, 12, 12);
            cardLayout->setSpacing(8);
            heading = new QPushButton(card);
            heading->setObjectName(QStringLiteral("zramCardHeading_%1").arg(device.name));
            heading->setCheckable(true);
            heading->setFocusPolicy(Qt::StrongFocus);
            QFont headingFont = heading->font();
            headingFont.setWeight(QFont::DemiBold);
            heading->setFont(headingFont);
            cardLayout->addWidget(heading);
            auto* grid = new QGridLayout;
            grid->setContentsMargins(0, 0, 0, 0);
            grid->setHorizontalSpacing(20);
            grid->setVerticalSpacing(10);
            const QStringList fieldNames{
                QStringLiteral("容量上限"), QStringLiteral("逻辑数据"), QStringLiteral("压缩数据"),
                QStringLiteral("实际占用"), QStringLiteral("压缩比"), QStringLiteral("写失败"),
                QStringLiteral("RAM 限额"),
            };
            for (int fieldIndex = 0; fieldIndex < fieldNames.size(); ++fieldIndex) {
                auto* metric = new QWidget(card);
                auto* metricLayout = new QVBoxLayout(metric);
                metricLayout->setContentsMargins(0, 0, 0, 0);
                metricLayout->setSpacing(2);
                auto* title = new QLabel(fieldNames.at(fieldIndex), metric);
                title->setForegroundRole(QPalette::PlaceholderText);
                title->setWordWrap(true);
                auto* value = new QLabel(QStringLiteral("不可读"), metric);
                value->setWordWrap(true);
                value->setTextInteractionFlags(Qt::TextSelectableByMouse);
                QFont valueFont = value->font();
                valueFont.setWeight(QFont::DemiBold);
                value->setFont(valueFont);
                value->setAccessibleName(fieldNames.at(fieldIndex));
                metricLayout->addWidget(title);
                metricLayout->addWidget(value);
                grid->addWidget(metric, fieldIndex / 2, fieldIndex % 2);
                fields.append(value);
            }
            cardLayout->addLayout(grid);
            zramCardWidgets_.insert(device.name, card);
            zramCardHeadings_.insert(device.name, heading);
            zramCardFields_.insert(device.name, fields);
            cardList->addWidget(card);
            connect(heading, &QPushButton::clicked, this, [this, name = device.name]() {
                for (int row = 0; row < zramTable_->rowCount(); ++row) {
                    const QTableWidgetItem* item = zramTable_->item(row, 0);
                    if (item != nullptr && item->text() == name) {
                        zramTable_->setCurrentCell(row, 0);
                        zramTable_->selectRow(row);
                        break;
                    }
                }
            });
        }
        const QString algorithm = device.compressionAlgorithm.isEmpty()
            ? QStringLiteral("算法不可读") : device.compressionAlgorithm;
        heading->setText(QStringLiteral("%1 · %2").arg(device.name, algorithm));
        heading->setChecked(device.name == selectedDevice);
        heading->setAccessibleName(QStringLiteral("%1，压缩算法：%2").arg(device.name, algorithm));
        heading->setAccessibleDescription(QStringLiteral("选择 %1 设备；%2")
                                              .arg(device.name, description));
        QStringList values{
            device.diskSizeReadable ? formatBytes(device.diskSizeBytes) : QStringLiteral("不可读"),
            QStringLiteral("不可读"), QStringLiteral("不可读"), QStringLiteral("不可读"),
            QStringLiteral("--"), device.ioStatisticsReadable ? QString::number(device.failedWrites)
                                                              : QStringLiteral("不可读"),
            !device.memoryLimitReadable ? QStringLiteral("不可读")
                : device.memoryLimitBytes == 0 ? QStringLiteral("未设置") : formatBytes(device.memoryLimitBytes),
        };
        if (device.statisticsReadable) {
            values[1] = formatBytes(device.originalDataBytes);
            values[2] = formatBytes(device.compressedDataBytes);
            values[3] = formatBytes(device.memoryUsedBytes);
            if (device.compressedDataBytes > 0) {
                values[4] = QStringLiteral("%1×").arg(QString::number(
                    static_cast<double>(device.originalDataBytes)
                        / static_cast<double>(device.compressedDataBytes), 'f', 2));
            }
        }
        const QStringList fieldNames{
            QStringLiteral("容量上限"), QStringLiteral("逻辑数据"), QStringLiteral("压缩数据"),
            QStringLiteral("实际占用"), QStringLiteral("压缩比"), QStringLiteral("写失败"),
            QStringLiteral("RAM 限额"),
        };
        for (int fieldIndex = 0; fieldIndex < fields.size(); ++fieldIndex) {
            fields.at(fieldIndex)->setText(values.at(fieldIndex));
            fields.at(fieldIndex)->setAccessibleName(QStringLiteral("%1：%2")
                                                         .arg(fieldNames.at(fieldIndex), values.at(fieldIndex)));
        }
        card->setAccessibleName(heading->accessibleName());
        card->setAccessibleDescription(QStringLiteral("%1\n%2")
                                           .arg(description, [&fieldNames, &values]() {
                                               QStringList lines;
                                               for (int fieldIndex = 0; fieldIndex < fieldNames.size(); ++fieldIndex) {
                                                   lines.append(QStringLiteral("%1：%2")
                                                                    .arg(fieldNames.at(fieldIndex), values.at(fieldIndex)));
                                               }
                                               return lines.join(QLatin1Char('\n'));
                                           }()));
    }
    for (auto iterator = zramCardWidgets_.begin(); iterator != zramCardWidgets_.end();) {
        if (!currentNames.contains(iterator.key())) {
            cardList->removeWidget(iterator.value());
            delete iterator.value();
            zramCardHeadings_.remove(iterator.key());
            zramCardFields_.remove(iterator.key());
            iterator = zramCardWidgets_.erase(iterator);
        } else {
            ++iterator;
        }
    }
    bool cardOrderMatches = true;
    for (qsizetype index = 0; index < snapshot.zramDevices.size(); ++index) {
        const QWidget* expected = zramCardWidgets_.value(snapshot.zramDevices.at(index).name);
        const QLayoutItem* currentItem = cardList->itemAt(static_cast<int>(index + 1));
        if (currentItem == nullptr || currentItem->widget() != expected) {
            cardOrderMatches = false;
            break;
        }
    }
    if (!cardOrderMatches) {
        for (qsizetype index = 0; index < snapshot.zramDevices.size(); ++index) {
            if (QWidget* card = zramCardWidgets_.value(snapshot.zramDevices.at(index).name); card != nullptr) {
                cardList->removeWidget(card);
                cardList->insertWidget(static_cast<int>(index + 1), card);
            }
        }
    }
}

void MainWindow::scheduleZramPresentationUpdate()
{
    if (zramPresentationSyncPending_) {
        return;
    }
    zramPresentationSyncPending_ = true;
    QTimer::singleShot(0, this, [this]() {
        zramPresentationSyncPending_ = false;
        updateZramPresentation();
    });
}

void MainWindow::updateZramPresentation()
{
    if (zramPresentation_ == nullptr || zramTable_ == nullptr) {
        return;
    }
    const bool needsCards = static_cast<ZramTableWidget*>(zramTable_)->requiredContentWidth()
        > zramPresentation_->width();
    const int targetIndex = needsCards ? 1 : 0;
    if (zramPresentation_->currentIndex() != targetIndex) {
        if (needsCards && hasSnapshot_) {
            updateZramCards(latestSnapshot_);
        }
        zramPresentation_->setCurrentIndex(targetIndex);
    }
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (zramTable_ != nullptr
        && (watched == zramPresentation_ || watched == zramTable_ || watched == zramTable_->viewport()
            || watched == zramTable_->horizontalHeader())) {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show
            || event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange
            || event->type() == QEvent::LayoutRequest) {
            scheduleZramPresentationUpdate();
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::applyProcessFilter()
{
    if (hasSnapshot_) {
        updateProcessTree(latestSnapshot_);
    }
}

const ProcessMemory* MainWindow::processForItem(const QTreeWidgetItem* item) const
{
    if (item == nullptr) {
        return nullptr;
    }
    const bool application = item->data(0, kProcessKindRole).toInt() == static_cast<int>(ProcessItemKind::Application);
    const qint64 pid = item->data(0, application ? kApplicationOwnerPidRole : kProcessPidRole).toLongLong();
    const std::uint64_t startTime = item->data(0, kProcessStartTimeRole).toULongLong();
    for (const ProcessMemory& process : latestSnapshot_.processes) {
        if (process.pid == pid && process.startTimeTicks == startTime) {
            return &process;
        }
    }
    return nullptr;
}

void MainWindow::showProcessDetails(qint64 pid, std::uint64_t startTimeTicks, bool applicationOwner)
{
    const QString identity = processIdentity(pid, startTimeTicks);
    const ProcessMemory* target = nullptr;
    for (const ProcessMemory& process : latestSnapshot_.processes) {
        if (process.pid == pid && process.startTimeTicks == startTimeTicks) {
            target = &process;
            break;
        }
    }
    if (target == nullptr
        || !processInScope(*target, defaultProcessScope_, static_cast<std::uint64_t>(::getuid()))) {
        return;
    }
    const bool hasApplication = applicationOwner || std::any_of(windows_.cbegin(), windows_.cend(), [pid](const WindowInfo& window) {
        return window.pid == pid;
    });
    if (ProcessDetailsDialog* existing = processDetails_.value(identity).data()) {
        if (hasApplication) {
            existing->markAsApplicationOwner();
        }
        existing->setWindowState(existing->windowState() & ~Qt::WindowMinimized);
        existing->show();
        existing->raise();
        existing->activateWindow();
        return;
    }
    auto* dialog = new ProcessDetailsDialog(*target, hasApplication, this);
    processDetails_.insert(identity, dialog);
    dialog->updateSnapshot(latestSnapshot_, windows_, samplingPaused_);
    const auto cleanupConnection = connect(dialog, &QObject::destroyed, this, [this, identity]() {
        processDetails_.remove(identity);
    });
    connect(dialog, &QDialog::finished, this, [this, identity, dialog, cleanupConnection]() {
        if (processDetails_.value(identity).data() == dialog) {
            processDetails_.remove(identity);
        }
        disconnect(cleanupConnection);
    });
    dialog->show();
}

void MainWindow::closeOutOfScopeProcessDetails(bool closeMissing)
{
    QVector<ProcessDetailsDialog*> outOfScope;
    const std::uint64_t currentUid = static_cast<std::uint64_t>(::getuid());
    for (auto it = processDetails_.cbegin(); it != processDetails_.cend(); ++it) {
        ProcessDetailsDialog* dialog = it.value().data();
        if (dialog == nullptr) {
            continue;
        }
        const auto process = std::find_if(latestSnapshot_.processes.cbegin(), latestSnapshot_.processes.cend(),
            [dialog](const ProcessMemory& candidate) {
                return dialog->matchesProcess(candidate);
            });
        if (process == latestSnapshot_.processes.cend()) {
            if (closeMissing) {
                outOfScope.push_back(dialog);
            }
        } else if (!processInScope(*process, defaultProcessScope_, currentUid)) {
            outOfScope.push_back(dialog);
        }
    }
    for (ProcessDetailsDialog* dialog : outOfScope) {
        if (dialog != nullptr) {
            delete dialog;
        }
    }
}

void MainWindow::updateProcessDetails()
{
    for (const QPointer<ProcessDetailsDialog>& dialog : std::as_const(processDetails_)) {
        if (dialog != nullptr) {
            dialog->updateSnapshot(latestSnapshot_, windows_, samplingPaused_);
        }
    }
}

void MainWindow::updateTrackedWindows(QVector<WindowInfo> windows)
{
    std::sort(windows.begin(), windows.end(), [](const WindowInfo& left, const WindowInfo& right) {
        return std::tie(left.pid, left.title, left.appId, left.resourceName,
                        left.desktopFileName, left.iconName, left.resourceClass)
            < std::tie(right.pid, right.title, right.appId, right.resourceName,
                       right.desktopFileName, right.iconName, right.resourceClass);
    });
    const bool windowsChanged = windows_ != windows;
    if (windowsChanged) {
        windows_ = std::move(windows);
    }
    if (!hasSnapshot_) {
        return;
    }
    if (!displayUpdatesDeferred_) {
        updateStatusLabel();
    }
    if (!windowsChanged) {
        return;
    }
    updateProcessDetails();
    scheduleProcessTreeUpdate();
}

void MainWindow::showProcessContextMenu(const QPoint& position)
{
    QTreeWidgetItem* clickedItem = processTree_->itemAt(position);
    if (clickedItem == nullptr) {
        return;
    }

    const int clickedKind = clickedItem->data(0, kProcessKindRole).toInt();
    if (clickedKind == static_cast<int>(ProcessItemKind::ProcessGroup)) {
        processTree_->setCurrentItem(clickedItem);
        QStringList cells;
        for (int column = 0; column < processTree_->columnCount(); ++column) {
            cells.push_back(clickedItem->text(column));
        }

        QMenu menu(this);
        menu.setObjectName(QStringLiteral("processContextMenu"));
        QAction* copySummaryAction = menu.addAction(QStringLiteral("复制汇总行"));
        copySummaryAction->setObjectName(QStringLiteral("copyProcessSummaryAction"));
        connect(copySummaryAction, &QAction::triggered, this, [cells]() {
            QApplication::clipboard()->setText(cells.join(QLatin1Char('\t')));
        });
        const bool expandGroup = !clickedItem->isExpanded();
        QAction* toggleExpansionAction = menu.addAction(expandGroup
            ? QStringLiteral("展开全部进程") : QStringLiteral("收起全部进程"));
        toggleExpansionAction->setObjectName(QStringLiteral("toggleProcessGroupExpansionAction"));
        const QString groupIdentity = clickedItem->data(0, kProcessIdentityRole).toString();
        connect(toggleExpansionAction, &QAction::triggered, this, [this, groupIdentity, expandGroup]() {
            QTreeWidgetItem* group = processItems_.value(groupIdentity, nullptr);
            if (group == nullptr) {
                return;
            }
            QVector<QTreeWidgetItem*> pending{group};
            while (!pending.isEmpty()) {
                QTreeWidgetItem* item = pending.takeLast();
                item->setExpanded(expandGroup);
                for (int index = 0; index < item->childCount(); ++index) {
                    pending.push_back(item->child(index));
                }
            }
        });
        menu.exec(processTree_->viewport()->mapToGlobal(position));
        return;
    }
    const bool isApplication = clickedKind == static_cast<int>(ProcessItemKind::Application);
    const ProcessMemory* process = processForItem(clickedItem);
    if (process == nullptr) {
        return;
    }

    const qint64 pid = process->pid;
    const std::uint64_t startTimeTicks = process->startTimeTicks;
    const QString applicationIdentity = isApplication
        ? clickedItem->data(0, kProcessIdentityRole).toString() : QString();
    const QString applicationKey = isApplication && applicationIdentity.startsWith(QStringLiteral("application:"))
        ? applicationIdentity.mid(QStringLiteral("application:").size()) : QString();
    processTree_->setCurrentItem(clickedItem);
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("processContextMenu"));
    const QIcon stopIcon = QIcon::fromTheme(QStringLiteral("process-stop"),
                                          style()->standardIcon(QStyle::SP_BrowserStop));
    if (clickedKind == static_cast<int>(ProcessItemKind::FilteredParent)) {
        QAction* copyPidAction = menu.addAction(QStringLiteral("复制 PID"));
        copyPidAction->setObjectName(QStringLiteral("copyProcessPidAction"));
        connect(copyPidAction, &QAction::triggered, this, [pid]() {
            QApplication::clipboard()->setText(QString::number(pid));
        });
        menu.exec(processTree_->viewport()->mapToGlobal(position));
        return;
    }
    const QString command = process->command;
    QAction* detailsAction = menu.addAction(QStringLiteral("查看进程详情"));
    detailsAction->setObjectName(QStringLiteral("processDetailsAction"));
    connect(detailsAction, &QAction::triggered, this, [this, pid, startTimeTicks, isApplication]() {
        showProcessDetails(pid, startTimeTicks, isApplication);
    });
    QAction* copyPidAction = menu.addAction(QStringLiteral("复制 PID"));
    copyPidAction->setObjectName(QStringLiteral("copyProcessPidAction"));
    connect(copyPidAction, &QAction::triggered, this, [pid]() {
        QApplication::clipboard()->setText(QString::number(pid));
    });
    QAction* copyCommandAction = menu.addAction(QStringLiteral("复制命令行"));
    copyCommandAction->setObjectName(QStringLiteral("copyProcessCommandAction"));
    copyCommandAction->setEnabled(!command.isEmpty());
    copyCommandAction->setToolTip(QStringLiteral("复制展示文本：参数以空格连接，未重建 shell 引号，不保证可直接执行；超长命令行限制为 4 KiB 并显示截断标记；不可读时可能回退为可执行路径或进程名。"));
    menu.setToolTipsVisible(true);
    connect(copyCommandAction, &QAction::triggered, this, [command]() { QApplication::clipboard()->setText(command); });
    menu.addSeparator();
    if (isApplication) {
        QAction* terminateAppAction = menu.addAction(stopIcon, QStringLiteral("结束应用"));
        terminateAppAction->setObjectName(QStringLiteral("terminateApplicationAction"));
        menu.addSeparator();
        QAction* forceAppAction = menu.addAction(QStringLiteral("强制结束应用"));
        QAction* selected = menu.exec(processTree_->viewport()->mapToGlobal(position));
        if (selected == terminateAppAction || selected == forceAppAction) {
            if (applicationKey.isEmpty()) {
                QMessageBox::warning(this, QStringLiteral("应用已变化"),
                                     QStringLiteral("无法确认该应用的进程范围；未发送信号。请等待刷新后重试。"));
                return;
            }
            terminateProcessItem(pid, startTimeTicks, true, selected == forceAppAction,
                                 applicationKey);
        }
        return;
    }
    const QString targetName = clickedKind == static_cast<int>(ProcessItemKind::Window)
        ? QStringLiteral("所属进程")
        : QStringLiteral("进程");
    QAction* terminateAction = menu.addAction(stopIcon, QStringLiteral("结束%1").arg(targetName));
    QAction* terminateTreeAction = menu.addAction(QStringLiteral("结束%1及子进程").arg(targetName));
    menu.addSeparator();
    QAction* forceAction = menu.addAction(QStringLiteral("强制结束%1").arg(targetName));
    QAction* forceTreeAction = menu.addAction(QStringLiteral("强制结束%1及子进程").arg(targetName));
    QAction* selected = menu.exec(processTree_->viewport()->mapToGlobal(position));
    if (selected == terminateAction) {
        terminateProcessItem(pid, startTimeTicks, false, false);
    } else if (selected == terminateTreeAction) {
        terminateProcessItem(pid, startTimeTicks, true, false);
    } else if (selected == forceAction) {
        terminateProcessItem(pid, startTimeTicks, false, true);
    } else if (selected == forceTreeAction) {
        terminateProcessItem(pid, startTimeTicks, true, true);
    }
}

void MainWindow::terminateProcessItem(qint64 rootPid,
                                      std::uint64_t rootStartTime,
                                      bool includeChildren,
                                      bool force,
                                      const QString& applicationKey)
{
    ProcessMemory rootProcess;
    bool rootFound = false;
    for (const ProcessMemory& process : latestSnapshot_.processes) {
        if (process.pid == rootPid && process.startTimeTicks == rootStartTime) {
            rootProcess = process;
            rootFound = true;
            break;
        }
    }
    if (!rootFound) {
        QMessageBox::warning(this, QStringLiteral("进程已变化"),
                             QStringLiteral("该进程已退出或 PID 已被复用，请等待刷新后重试。"));
        return;
    }
    const auto applicationMembers = [this, &applicationKey]() {
        QSet<QString> members;
        if (applicationKey.isEmpty()) {
            return members;
        }
        QHash<qint64, const ProcessMemory*> processesByPid;
        for (const ProcessMemory& process : latestSnapshot_.processes) {
            processesByPid.insert(process.pid, &process);
        }
        const std::uint64_t currentUid = static_cast<std::uint64_t>(::getuid());
        QHash<qint64, QString> appKeyByWindowPid;
        for (const WindowInfo& window : windows_) {
            const ProcessMemory* process = processesByPid.value(window.pid, nullptr);
            if (process == nullptr || !processInScope(*process, defaultProcessScope_, currentUid)) {
                continue;
            }
            const QString key = applicationKeyForWindow(window, processesByPid);
            appKeyByWindowPid.insert(window.pid, key);
        }
        QHash<qint64, QString> resolvedAppKeyByPid;
        for (auto iterator = appKeyByWindowPid.cbegin(); iterator != appKeyByWindowPid.cend(); ++iterator) {
            resolvedAppKeyByPid.insert(iterator.key(), iterator.value());
        }
        for (const ProcessMemory& process : latestSnapshot_.processes) {
            if (!processInScope(process, defaultProcessScope_, currentUid)) {
                continue;
            }
            QString memberApplicationKey;
            if (resolvedAppKeyByPid.contains(process.pid)) {
                memberApplicationKey = resolvedAppKeyByPid.value(process.pid);
            } else {
                QVector<qint64> ancestry;
                QSet<qint64> visited;
                qint64 currentPid = process.pid;
                while (currentPid > 0 && !resolvedAppKeyByPid.contains(currentPid)
                       && !visited.contains(currentPid)) {
                    const ProcessMemory* current = processesByPid.value(currentPid, nullptr);
                    if (current == nullptr) {
                        break;
                    }
                    visited.insert(currentPid);
                    ancestry.push_back(currentPid);
                    currentPid = current->ppid;
                }
                if (currentPid > 0 && resolvedAppKeyByPid.contains(currentPid)) {
                    memberApplicationKey = resolvedAppKeyByPid.value(currentPid);
                }
                for (const qint64 pid : ancestry) {
                    resolvedAppKeyByPid.insert(pid, memberApplicationKey);
                }
            }
            if (memberApplicationKey == applicationKey) {
                members.insert(processIdentity(process.pid, process.startTimeTicks));
            }
        }
        return members;
    };
    QSet<QString> allowedIdentities;
    if (!applicationKey.isEmpty()) {
        allowedIdentities = applicationMembers();
        if (!allowedIdentities.contains(processIdentity(rootProcess.pid, rootProcess.startTimeTicks))) {
            QMessageBox::warning(this, QStringLiteral("应用范围已变化"),
                                 QStringLiteral("该应用的进程归属已变化，请等待刷新后重试。"));
            return;
        }
    }
    const bool applicationGroup = !applicationKey.isEmpty();

    struct ProcessTarget final {
        qint64 pid = 0;
        std::uint64_t startTimeTicks = 0;
    };
    QVector<ProcessTarget> targets;
    struct PendingProcess final {
        const ProcessMemory* process = nullptr;
        bool expanded = false;
    };
    QHash<qint64, const ProcessMemory*> processesByPid;
    QHash<qint64, QVector<const ProcessMemory*>> childrenByParent;
    if (includeChildren || applicationGroup) {
        for (const ProcessMemory& process : latestSnapshot_.processes) {
            processesByPid.insert(process.pid, &process);
            childrenByParent[process.ppid].push_back(&process);
        }
    }
    QSet<qint64> visited;
    const auto appendPostOrder = [includeChildren, &targets, &visited, &childrenByParent,
                                  &allowedIdentities, applicationGroup](const ProcessMemory& root) {
        QVector<PendingProcess> pending{{&root, false}};
        while (!pending.isEmpty()) {
            const PendingProcess current = pending.takeLast();
            if (current.expanded) {
                targets.push_back({current.process->pid, current.process->startTimeTicks});
                continue;
            }
            if (visited.contains(current.process->pid)) {
                continue;
            }
            visited.insert(current.process->pid);
            pending.push_back({current.process, true});
            if (includeChildren) {
                const auto children = childrenByParent.constFind(current.process->pid);
                if (children != childrenByParent.cend()) {
                    for (auto iterator = children.value().crbegin(); iterator != children.value().crend(); ++iterator) {
                        const ProcessMemory* child = *iterator;
                        if (applicationGroup
                            && !allowedIdentities.contains(processIdentity(child->pid, child->startTimeTicks))) {
                            continue;
                        }
                        pending.push_back({child, false});
                    }
                }
            }
        }
    };
    if (!applicationKey.isEmpty()) {
        for (const ProcessMemory& process : latestSnapshot_.processes) {
            if (!allowedIdentities.contains(processIdentity(process.pid, process.startTimeTicks))) {
                continue;
            }
            const ProcessMemory* parent = processesByPid.value(process.ppid, nullptr);
            const bool parentInGroup = parent != nullptr
                && allowedIdentities.contains(processIdentity(parent->pid, parent->startTimeTicks));
            if (!parentInGroup) {
                appendPostOrder(process);
            }
        }
        for (const ProcessMemory& process : latestSnapshot_.processes) {
            if (allowedIdentities.contains(processIdentity(process.pid, process.startTimeTicks))
                && !visited.contains(process.pid)) {
                appendPostOrder(process);
            }
        }
    } else {
        appendPostOrder(rootProcess);
    }

    const QString signalName = force ? QStringLiteral("SIGKILL") : QStringLiteral("SIGTERM");
    const QString scope = applicationGroup
        ? QStringLiteral("应用分组内的 %1 个进程").arg(targets.size())
        : includeChildren ? QStringLiteral("进程及其 %1 个子进程").arg(targets.size() - 1)
                          : QStringLiteral("该进程");
    QString question = QStringLiteral("结束 %1（PID %2）？\n将向%3发送 %4。未保存的数据可能丢失。")
                           .arg(rootProcess.name, QString::number(rootPid), scope, signalName);
    if (applicationGroup) {
        question += QStringLiteral("\n应用归属依据当前窗口与进程父子关系估算；不会递归包含其他应用分组。");
    }
    QMessageBox confirmation(QMessageBox::Warning, QStringLiteral("确认结束任务"), question,
                             QMessageBox::Yes | QMessageBox::Cancel, this);
    confirmation.setTextFormat(Qt::PlainText);
    confirmation.setDefaultButton(QMessageBox::Cancel);
    if (confirmation.exec() != QMessageBox::Yes) {
        return;
    }
    if (applicationGroup && applicationMembers() != allowedIdentities) {
        QMessageBox::warning(this, QStringLiteral("应用范围已变化"),
                             QStringLiteral("确认期间应用进程归属发生变化，未发送信号。请等待刷新后重试。"));
        return;
    }

    const int signal = force ? SIGKILL : SIGTERM;
    QStringList errors;
    int sent = 0;
    for (const ProcessTarget& process : targets) {
        QString error;
        if (sendSignalToProcess(process.pid, process.startTimeTicks, signal, error)) {
            ++sent;
        } else {
            errors.push_back(error);
        }
    }

    QString result = QStringLiteral("已发送 %1 个信号。向子进程发送信号后，父进程可能会重启或重新创建它们。")
                         .arg(sent);
    if (!errors.isEmpty()) {
        result += QStringLiteral("\n\n未能发送：\n%1").arg(errors.mid(0, 8).join(QLatin1Char('\n')));
        if (errors.size() > 8) {
            result += QStringLiteral("\n另有 %1 个错误未显示。此进程可能需要更高权限。")
                          .arg(errors.size() - 8);
        }
    }
    QMessageBox resultDialog(QMessageBox::Information, QStringLiteral("结束任务"), result,
                             QMessageBox::Ok, this);
    resultDialog.setTextFormat(Qt::PlainText);
    resultDialog.exec();
    QTimer::singleShot(250, this, &MainWindow::requestRefresh);
}

void MainWindow::checkAbnormalGrowthProtection(const MemorySnapshot& snapshot)
{
    const auto maximumSampleGap = std::chrono::milliseconds(static_cast<qint64>(refreshIntervalMs_) * 2);
    const auto readBootTime = [this]() {
        return protectionBootTimeReader_ ? protectionBootTimeReader_() : std::nullopt;
    };
    const auto sampleIsFresh = [&snapshot, maximumSampleGap, &readBootTime]() {
        const auto nowBootTimeTicks = readBootTime();
        if (snapshot.collectionBootTimeTicks != 0 && nowBootTimeTicks.has_value()) {
            return withinBootTimeWindow(snapshot.collectionBootTimeTicks, *nowBootTimeTicks, maximumSampleGap);
        }
        return withinProtectionWindow(snapshot.collectionStartedAt, std::chrono::steady_clock::now(),
                                      maximumSampleGap);
    };
    const bool validSnapshot = !samplingPaused_ && snapshot.memoryInfoReadable && snapshot.memoryInfoComplete
        && snapshot.memoryTotalBytes > 0
        && snapshot.memoryAvailableBytes <= snapshot.memoryTotalBytes
        && sampleIsFresh();
    if (!validSnapshot || !abnormalProcessTerminationEnabled_ || ::geteuid() == 0) {
        processGrowthSamples_.clear();
        lastProcessGrowthStartedAt_ = {};
        lastProcessGrowthBootTimeTicks_ = 0;
        return;
    }

    const std::uint64_t previousBootTimeTicks = lastProcessGrowthBootTimeTicks_;
    const bool continuousSamples = sampleGapIsValid(lastProcessGrowthStartedAt_, lastProcessGrowthBootTimeTicks_,
                                                    snapshot.collectionStartedAt, snapshot.collectionBootTimeTicks,
                                                    maximumSampleGap);
    if (lastProcessGrowthStartedAt_ != std::chrono::steady_clock::time_point{}) {
        if (snapshot.collectionStartedAt == lastProcessGrowthStartedAt_) {
            return;
        }
        if (snapshot.collectionStartedAt < lastProcessGrowthStartedAt_) {
            processGrowthSamples_.clear();
        }
    }
    lastProcessGrowthStartedAt_ = snapshot.collectionStartedAt;
    lastProcessGrowthBootTimeTicks_ = snapshot.collectionBootTimeTicks;
    ++processGrowthSampleSequence_;
    struct TerminationCandidate {
        const ProcessMemory* process = nullptr;
        std::uint64_t growthBytes = 0;
        std::chrono::steady_clock::time_point pendingSince{};
        std::uint64_t pendingSinceBootTimeTicks = 0;
        bool newProcess = false;
    };
    TerminationCandidate candidate;
    for (const ProcessMemory& process : snapshot.processes) {
        if (!eligibleForAbnormalGrowthProtection(process.pid, QCoreApplication::applicationPid(), process.uid,
                                                 static_cast<std::uint64_t>(::geteuid()),
                                                 process.startTimeTicks, process.pssExact)) {
            processGrowthSamples_.remove(process.pid);
            continue;
        }
        ProcessGrowthSample current;
        current.pssBytes = process.residentBytes();
        current.uid = process.uid;
        current.startTimeTicks = process.startTimeTicks;
        current.collectionStartedAt = snapshot.collectionStartedAt;
        current.sampleSequence = processGrowthSampleSequence_;
        current.collectionBootTimeTicks = snapshot.collectionBootTimeTicks;
        const auto previous = processGrowthSamples_.constFind(process.pid);
        if (previous != processGrowthSamples_.cend()
            && previous->sampleSequence == processGrowthSampleSequence_ - 1
            && previous->uid == process.uid
            && previous->startTimeTicks == process.startTimeTicks) {
            current.terminationSent = previous->terminationSent;
            const bool elapsedValid = sampleGapIsValid(previous->collectionStartedAt,
                                                       previous->collectionBootTimeTicks,
                                                       current.collectionStartedAt,
                                                       current.collectionBootTimeTicks,
                                                       maximumSampleGap);
            if (!current.terminationSent && elapsedValid) {
                if (previous->pendingGrowthBytes > 0
                    && ([&]() {
                        const auto nowBootTimeTicks = readBootTime();
                        return (previous->pendingSinceBootTimeTicks != 0 && nowBootTimeTicks.has_value())
                            ? withinBootTimeWindow(previous->pendingSinceBootTimeTicks, *nowBootTimeTicks,
                                                   maximumSampleGap)
                            : withinProtectionWindow(previous->pendingSince, std::chrono::steady_clock::now(),
                                                     maximumSampleGap);
                    })()) {
                    const std::uint64_t baselineBytes = previous->pssBytes - previous->pendingGrowthBytes;
                    if (exceedsAbnormalGrowthThreshold(baselineBytes, current.pssBytes,
                            snapshot.memoryTotalBytes, static_cast<unsigned>(abnormalGrowthPercent_))) {
                        current.pendingGrowthBytes = current.pssBytes - baselineBytes;
                        current.pendingSince = previous->pendingSince;
                        current.pendingSinceBootTimeTicks = previous->pendingSinceBootTimeTicks;
                        current.pendingFromNewProcess = previous->pendingFromNewProcess;
                    }
                }
                if (current.pendingGrowthBytes == 0
                    && exceedsAbnormalGrowthThreshold(previous->pssBytes, current.pssBytes,
                        snapshot.memoryTotalBytes, static_cast<unsigned>(abnormalGrowthPercent_))) {
                    current.pendingGrowthBytes = current.pssBytes - previous->pssBytes;
                    current.pendingSince = current.collectionStartedAt;
                    current.pendingSinceBootTimeTicks = current.collectionBootTimeTicks;
                }
            }
        } else if (continuousSamples
                   && processStartedBetweenSamples(process.startTimeTicks, previousBootTimeTicks,
                                                   snapshot.collectionBootTimeTicks,
                                                   snapshot.collectionFinishedBootTimeTicks)
                   && exceedsAbnormalGrowthThreshold(0, current.pssBytes, snapshot.memoryTotalBytes,
                                                     static_cast<unsigned>(abnormalGrowthPercent_))) {
            current.pendingGrowthBytes = current.pssBytes;
            current.pendingSince = current.collectionStartedAt;
            current.pendingSinceBootTimeTicks = current.collectionBootTimeTicks;
            current.pendingFromNewProcess = true;
        }
        if (current.pendingGrowthBytes > 0
            && (candidate.process == nullptr || current.pendingGrowthBytes > candidate.growthBytes
                || (current.pendingGrowthBytes == candidate.growthBytes
                    && process.pid < candidate.process->pid))) {
            candidate = TerminationCandidate{&process, current.pendingGrowthBytes, current.pendingSince,
                                             current.pendingSinceBootTimeTicks, current.pendingFromNewProcess};
        }
        processGrowthSamples_.insert(process.pid, current);
    }
    for (auto previous = processGrowthSamples_.begin(); previous != processGrowthSamples_.end();) {
        if (previous->sampleSequence == processGrowthSampleSequence_) {
            ++previous;
        } else {
            previous = processGrowthSamples_.erase(previous);
        }
    }
    if (candidate.process == nullptr) {
        return;
    }
    const MemorySnapshot pressure = protectionMemoryReader_();
    if (!sampleIsFresh()) {
        processGrowthSamples_.clear();
        lastProcessGrowthStartedAt_ = {};
        lastProcessGrowthBootTimeTicks_ = 0;
        return;
    }
    if (!pressure.memoryInfoReadable || !pressure.memoryInfoComplete
        || !memoryPressureWarrantsTermination(pressure.memoryAvailableBytes, pressure.memoryTotalBytes,
            pressure.memoryPressureReadable, pressure.memoryPressureSomeAvg10, pressure.memoryPressureFullAvg10)
        || !exceedsAbnormalGrowthThreshold(0, candidate.growthBytes, pressure.memoryTotalBytes,
                                          static_cast<unsigned>(abnormalGrowthPercent_))) {
        return;
    }

    const ProcessMemory& process = *candidate.process;
    QString error;
    const auto deadline = std::min(snapshot.collectionStartedAt, candidate.pendingSince) + maximumSampleGap;
    const std::uint64_t deadlineStartBootTimeTicks =
        (snapshot.collectionBootTimeTicks != 0 && candidate.pendingSinceBootTimeTicks != 0)
        ? std::min(snapshot.collectionBootTimeTicks, candidate.pendingSinceBootTimeTicks) : 0;
    const auto bootDeadline = bootTimeDeadline(deadlineStartBootTimeTicks, maximumSampleGap);
    bool retryableFailure = false;
    const bool terminated = sendSignalToProcess(process.pid, process.startTimeTicks, SIGKILL, error,
                                                process.uid, deadline, bootDeadline, protectionBootTimeReader_,
                                                &retryableFailure);
    const auto attempted = processGrowthSamples_.find(process.pid);
    if (attempted != processGrowthSamples_.end() && attempted->startTimeTicks == process.startTimeTicks) {
        attempted->terminationSent = terminated;
        if (!retryableFailure) {
            attempted->pendingGrowthBytes = 0;
            attempted->pendingFromNewProcess = false;
        }
    }
    const QString action = terminated ? QStringLiteral("已发送 SIGKILL") : QStringLiteral("自动结束失败");
    const QString reason = terminated
        ? (candidate.newProcess ? QStringLiteral("近期新启动进程的精确 PSS 为 %1，达到物理内存的 %2%。")
                                : QStringLiteral("近期精确 PSS 突增 %1，达到物理内存的 %2%。"))
              .arg(formatBytes(candidate.growthBytes))
              .arg(abnormalGrowthPercent_)
        : QStringLiteral("未能安全结束：%1").arg(error);
    showWarningNotification(QStringLiteral("MemMonitor 异常内存保护"),
        QStringLiteral("%1 %2（PID %3）。%4")
            .arg(action, process.name, QString::number(process.pid), reason));
    recordAbnormalProtectionAttempt(process, candidate.growthBytes, candidate.newProcess, terminated,
                                    terminated ? QString() : error);
    QTimer::singleShot(250, this, [this]() {
        if (!samplingPaused_ && abnormalProcessTerminationEnabled_) {
            requestRefresh();
        }
    });
}

void MainWindow::recordAbnormalProtectionAttempt(const ProcessMemory& process, std::uint64_t growthBytes,
                                                 bool newProcess, bool terminated,
                                                 const QString& failureDetails)
{
    const QString trigger = newProcess ? QStringLiteral("新进程首次精确 PSS 达到阈值")
                                       : QStringLiteral("精确 PSS 增长达到阈值");
    const QString outcome = terminated ? QStringLiteral("已发送 SIGKILL")
                                       : QStringLiteral("未发送 SIGKILL：%1").arg(failureDetails.simplified());
    const QString entry = QStringLiteral("%1 · %2（PID %3）· %4：%5 · 系统压力复核通过 · %6")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
             process.name.simplified(), QString::number(process.pid), trigger, formatBytes(growthBytes), outcome);
    recentProtectionAttempts_.prepend(entry);
    constexpr qsizetype maximumRecentAttempts = 5;
    if (recentProtectionAttempts_.size() > maximumRecentAttempts) {
        recentProtectionAttempts_.resize(maximumRecentAttempts);
    }
    protectionHistoryButton_->setText(QStringLiteral("记录 · %1").arg(recentProtectionAttempts_.size()));
    const QString details = QStringLiteral("自动保护记录（本次运行，最近 5 次尝试）\n%1")
                                .arg(recentProtectionAttempts_.join(QLatin1Char('\n')));
    protectionHistoryButton_->setAccessibleDescription(details);
    protectionHistoryButton_->setToolTip(tooltipText(details));
    protectionHistoryButton_->setVisible(true);
    updateSamplingControls();
}

void MainWindow::checkWarnings(const MemorySnapshot& snapshot)
{
    const bool validSnapshot = snapshot.memoryInfoReadable && snapshot.memoryInfoComplete
        && snapshot.memoryTotalBytes > 0
        && snapshot.memoryAvailableBytes <= snapshot.memoryTotalBytes && snapshot.timestamp.isValid();
    if (!notificationsEnabled_ || !validSnapshot) {
        return;
    }

    QSet<QString> unseenWarnings = warnedProcesses_;
    QStringList newWarnings;
    QStringList newlyWarnedProcesses;
    for (const ProcessMemory& process : snapshot.processes) {
        const QString identity = processIdentity(process.pid, process.startTimeTicks);
        unseenWarnings.remove(identity);
        if (!process.pssExact) {
            continue;
        }
        if (!exceedsWarningThreshold(process.residentBytes(), snapshot.memoryTotalBytes,
                                     static_cast<unsigned>(processWarningPercent_))) {
            warnedProcesses_.remove(identity);
            pendingProcessWarningTokens_.remove(identity);
            continue;
        }

        if (warnedProcesses_.contains(identity)) {
            continue;
        }
        warnedProcesses_.insert(identity);
        newlyWarnedProcesses.push_back(identity);
        newWarnings.push_back(QStringLiteral("%1 (PID %2) 的精确驻留 PSS 为 %3，已高于物理内存的 %4%。")
                                   .arg(process.name, QString::number(process.pid), formatBytes(process.residentBytes()),
                                        QString::number(processWarningPercent_)));
    }

    for (const QString& identity : std::as_const(unseenWarnings)) {
        const qsizetype separator = identity.indexOf(QLatin1Char(':'));
        bool pidOk = false;
        bool startTimeOk = false;
        const qint64 pid = identity.left(separator).toLongLong(&pidOk);
        const std::uint64_t startTime = identity.mid(separator + 1).toULongLong(&startTimeOk);
        const bool pidWasSampled = std::any_of(snapshot.processes.cbegin(), snapshot.processes.cend(),
            [pid](const ProcessMemory& process) { return process.pid == pid; });
        if (separator <= 0 || !pidOk || pid <= 0 || pid > std::numeric_limits<pid_t>::max()
            || !startTimeOk || pidWasSampled) {
            warnedProcesses_.remove(identity);
            pendingProcessWarningTokens_.remove(identity);
            continue;
        }
        std::uint64_t currentStartTime = 0;
        const bool identityReadable = readProcessStartTime(pid, currentStartTime);
        const bool exited = !identityReadable
            && ::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH;
        if ((identityReadable && currentStartTime != startTime) || exited) {
            warnedProcesses_.remove(identity);
            pendingProcessWarningTokens_.remove(identity);
        }
    }

    const bool lowAvailable = availableMemoryWarningEnabled_
        && (availableMemoryWarningMode_ == 0
                ? belowAvailableThreshold(snapshot.memoryAvailableBytes, snapshot.memoryTotalBytes,
                                          static_cast<unsigned>(availableMemoryWarningPercent_))
                : snapshot.memoryAvailableBytes
                    < static_cast<std::uint64_t>(availableMemoryWarningMiB_) * 1024U * 1024U);
    const bool newlyLowAvailable = lowAvailable && !availableMemoryWarningActive_;
    if (newlyLowAvailable) {
        const QString threshold = availableMemoryWarningMode_ == 0
            ? QStringLiteral("物理内存的 %1%").arg(availableMemoryWarningPercent_)
            : QStringLiteral("%1 MiB").arg(availableMemoryWarningMiB_);
        newWarnings.push_back(QStringLiteral("系统估算可用内存（MemAvailable）为 %1，已低于%2。此值包含内核估算可回收的内存，不与 zram RAM 再次相加减。")
                                  .arg(formatBytes(snapshot.memoryAvailableBytes), threshold));
    }
    availableMemoryWarningActive_ = lowAvailable;
    if (!lowAvailable) {
        pendingAvailableWarningToken_.reset();
    }

    if (!newWarnings.isEmpty()) {
        const std::uint64_t token = ++warningNotificationSequence_;
        for (const QString& identity : newlyWarnedProcesses) {
            pendingProcessWarningTokens_.insert(identity, token);
        }
        if (newlyLowAvailable) {
            pendingAvailableWarningToken_ = token;
        }
        showWarningNotification(QStringLiteral("MemMonitor 实际内存警告"), newWarnings.join(QStringLiteral("\n")),
                                [this, token, newlyWarnedProcesses, newlyLowAvailable](bool delivered) {
            for (const QString& identity : newlyWarnedProcesses) {
                if (pendingProcessWarningTokens_.value(identity, 0) != token) {
                    continue;
                }
                pendingProcessWarningTokens_.remove(identity);
                if (!delivered) {
                    warnedProcesses_.remove(identity);
                }
            }
            if (newlyLowAvailable && pendingAvailableWarningToken_.value_or(0) == token) {
                pendingAvailableWarningToken_.reset();
                if (!delivered) {
                    availableMemoryWarningActive_ = false;
                }
            }
        });
    }
}

void MainWindow::showWarningNotification(const QString& title, const QString& message,
                                         std::function<void(bool)> deliveryResult)
{
    if (trayIcon_ != nullptr && QSystemTrayIcon::supportsMessages()) {
        trayIcon_->showMessage(title, message, QSystemTrayIcon::Warning, 9000);
        if (deliveryResult) {
            deliveryResult(true);
        }
        return;
    }

    const QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        if (deliveryResult) {
            deliveryResult(false);
        }
        return;
    }
    QDBusMessage notification = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"),
                                                             QStringLiteral("/org/freedesktop/Notifications"),
                                                             QStringLiteral("org.freedesktop.Notifications"),
                                                             QStringLiteral("Notify"));
    const QVariantMap hints{{QStringLiteral("urgency"), QVariant::fromValue<uchar>(2)}};
    notification.setArguments({QStringLiteral("MemMonitor"), uint(0), QString(), title,
                               message.toHtmlEscaped(), QStringList{}, hints, 9000});
    if (!deliveryResult) {
        bus.asyncCall(notification);
        return;
    }
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(notification), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [watcher, deliveryResult = std::move(deliveryResult)]() mutable {
        const QDBusPendingReply<uint> reply = *watcher;
        const bool delivered = !reply.isError();
        watcher->deleteLater();
        deliveryResult(delivered);
    });
}

void MainWindow::showSettings(bool focusProtection)
{
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("settingsDialog"));
    dialog.setWindowTitle(QStringLiteral("设置"));
    dialog.setMinimumWidth(380);

    auto* layout = new QVBoxLayout(&dialog);
    auto* scroll = new QScrollArea(&dialog);
    scroll->setObjectName(QStringLiteral("settingsScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto* content = new QWidget(scroll);
    auto* form = new QFormLayout(content);
    form->setContentsMargins(4, 4, 4, 4);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);

    auto* refreshInterval = new FocusedWheelControl<QSpinBox>(content);
    refreshInterval->setObjectName(QStringLiteral("refreshIntervalSetting"));
    refreshInterval->setRange(500, 10000);
    refreshInterval->setSingleStep(500);
    refreshInterval->setSuffix(QStringLiteral(" ms"));
    refreshInterval->setValue(refreshIntervalMs_);
    refreshInterval->setToolTip(QStringLiteral("异常内存保护共用此采样间隔；较短间隔可缩短检测延迟，实际反应速度也受采样耗时影响。"));
    form->addRow(QStringLiteral("刷新间隔"), refreshInterval);

    auto* processScope = new FocusedWheelControl<QComboBox>(content);
    processScope->setObjectName(QStringLiteral("defaultProcessScopeSetting"));
    processScope->addItem(QStringLiteral("我的进程"), 0);
    processScope->addItem(QStringLiteral("所有进程"), 1);
    processScope->addItem(QStringLiteral("其他用户 / 系统"), 2);
    processScope->setCurrentIndex(defaultProcessScope_);
    form->addRow(QStringLiteral("进程范围"), processScope);

    auto* notifications = new QCheckBox(QStringLiteral("启用内存告警通知"), content);
    notifications->setObjectName(QStringLiteral("notificationsSetting"));
    notifications->setToolTip(QStringLiteral("控制单进程 PSS 与估算可用内存告警通知；异常增长自动保护独立设置，处置结果始终通知。"));
    notifications->setChecked(notificationsEnabled_);
    form->addRow(notifications);

    auto* processWarning = new FocusedWheelControl<QSpinBox>(content);
    processWarning->setObjectName(QStringLiteral("processWarningPercentSetting"));
    processWarning->setRange(1, 100);
    processWarning->setSuffix(QStringLiteral(" %"));
    processWarning->setValue(processWarningPercent_);
    processWarning->setToolTip(QStringLiteral("单进程精确驻留 PSS 严格高于此比例时通知并标色；SwapPss 和近似 RSS 不触发告警。"));
    form->addRow(QStringLiteral("进程 PSS 高于"), processWarning);

    auto* abnormalProtection = new QCheckBox(QStringLiteral("自动结束异常内存进程"), content);
    abnormalProtection->setObjectName(QStringLiteral("abnormalProcessTerminationSetting"));
    abnormalProtection->setAccessibleName(QStringLiteral("自动结束当前用户的异常内存进程"));
    abnormalProtection->setChecked(abnormalProcessTerminationEnabled_);
    const bool abnormalProtectionAvailable = ::geteuid() != 0;
    abnormalProtection->setEnabled(abnormalProtectionAvailable);
    abnormalProtection->setAccessibleDescription(abnormalProtectionAvailable
        ? QStringLiteral("仅普通用户运行时可用。默认关闭；启用后可能向当前用户的异常内存进程发送 SIGKILL。")
        : QStringLiteral("当前以 root 运行，自动结束进程保护不可用。"));
    abnormalProtection->setToolTip(QStringLiteral("默认关闭，仅限普通用户运行时启用。连续有效采样发现精确 PSS 突增，或可确认的新进程首次占用达到阈值，并在发送前重读 MemAvailable 与内存 PSI 确认压力仍较高时，才强制结束当前用户的该进程。压力条件为 MemAvailable 低于物理内存 10%，或 PSI some avg10 达到 25% / full avg10 达到 1%；压力恢复或内存信息不可读时不发送。可能丢失未保存数据。排除 MemMonitor 自身，发送前复核身份并拒绝当时属于 root、其他用户及身份不可读或不匹配的进程；目标在复核后切换权限仍可能存在竞态。暂停采样时暂停保护；采样可能漏过突发峰值，不能保证避免 OOM。"));
    form->addRow(abnormalProtection);
    auto* abnormalProtectionAvailability = new QLabel(content);
    abnormalProtectionAvailability->setObjectName(QStringLiteral("abnormalProtectionAvailability"));
    abnormalProtectionAvailability->setTextFormat(Qt::PlainText);
    abnormalProtectionAvailability->setWordWrap(true);
    abnormalProtectionAvailability->setForegroundRole(QPalette::PlaceholderText);
    abnormalProtectionAvailability->setText(abnormalProtectionAvailable
        ? QStringLiteral("仅普通用户运行时可用；保护默认关闭，并只处理当前用户的非 root 进程。")
        : QStringLiteral("当前以 root 运行，自动结束进程保护不可用；请以普通用户运行 MemMonitor。"));
    abnormalProtectionAvailability->setAccessibleName(QStringLiteral("自动保护可用性说明"));
    abnormalProtectionAvailability->setAccessibleDescription(abnormalProtectionAvailability->text());
    form->addRow(abnormalProtectionAvailability);

    auto* abnormalGrowth = new FocusedWheelControl<QSpinBox>(content);
    abnormalGrowth->setObjectName(QStringLiteral("abnormalGrowthPercentSetting"));
    abnormalGrowth->setRange(1, 100);
    abnormalGrowth->setSuffix(QStringLiteral(" %"));
    abnormalGrowth->setValue(abnormalGrowthPercent_);
    abnormalGrowth->setToolTip(QStringLiteral("默认 10%。相邻有效采样的单进程精确 PSS 增量达到物理内存此比例，且发送前复核压力仍较高时才尝试强制结束。首次出现的进程若可确认在上轮采集开始后、本轮采集结束前启动，也按当前精确 PSS 判断。保护启动或重置后的首轮，以及启动时间无法确认的旧进程，先建立基线。"));
    form->addRow(QStringLiteral("PSS 增量占物理内存"), abnormalGrowth);

    auto* protectionExplanation = new QLabel(
        QStringLiteral("需要同时满足：PSS 增量达到所设比例，以及系统内存压力较高（估算可用低于物理内存的 10%，或 PSI 达到压力阈值）。可确认的新进程按当前 PSS 判断。强制结束可能丢失未保存数据。"), content);
    protectionExplanation->setObjectName(QStringLiteral("abnormalProtectionExplanation"));
    protectionExplanation->setTextFormat(Qt::PlainText);
    protectionExplanation->setWordWrap(true);
    protectionExplanation->setTextInteractionFlags(Qt::TextSelectableByMouse);
    protectionExplanation->setForegroundRole(QPalette::PlaceholderText);
    form->addRow(protectionExplanation);

    auto* availableWarning = new QCheckBox(QStringLiteral("估算可用内存不足时通知"), content);
    availableWarning->setObjectName(QStringLiteral("availableMemoryWarningSetting"));
    availableWarning->setChecked(availableMemoryWarningEnabled_);
    form->addRow(availableWarning);

    auto* availableThreshold = new QWidget(content);
    auto* availableLayout = new QHBoxLayout(availableThreshold);
    availableLayout->setContentsMargins(0, 0, 0, 0);
    auto* availablePercent = new FocusedWheelControl<QSpinBox>(availableThreshold);
    availablePercent->setObjectName(QStringLiteral("availableMemoryWarningPercentSetting"));
    availablePercent->setAccessibleName(QStringLiteral("估算可用内存阈值（物理内存百分比）"));
    availablePercent->setAccessibleDescription(QStringLiteral("MemAvailable 严格低于物理总内存的所设百分比时通知；恢复到阈值后可重新触发。"));
    availablePercent->setRange(1, 100);
    availablePercent->setSuffix(QStringLiteral(" %"));
    availablePercent->setValue(availableMemoryWarningPercent_);
    auto* availableMiB = new FocusedWheelControl<QSpinBox>(availableThreshold);
    availableMiB->setObjectName(QStringLiteral("availableMemoryWarningMiBSetting"));
    availableMiB->setAccessibleName(QStringLiteral("估算可用内存阈值（MiB）"));
    availableMiB->setAccessibleDescription(QStringLiteral("MemAvailable 严格低于所设 MiB 数值时通知；恢复到阈值后可重新触发。"));
    availableMiB->setRange(1, 1048576);
    availableMiB->setSuffix(QStringLiteral(" MiB"));
    availableMiB->setValue(availableMemoryWarningMiB_);
    auto* availableMode = new FocusedWheelControl<QComboBox>(availableThreshold);
    availableMode->setObjectName(QStringLiteral("availableMemoryWarningModeSetting"));
    availableMode->setAccessibleName(QStringLiteral("估算可用内存阈值单位"));
    availableMode->setAccessibleDescription(QStringLiteral("选择按物理总内存的百分比或 MiB 数值设置估算可用内存告警阈值。"));
    availableMode->addItem(QStringLiteral("百分比"), 0);
    availableMode->addItem(QStringLiteral("MiB"), 1);
    availableMode->setCurrentIndex(availableMemoryWarningMode_);
    availableLayout->addWidget(availablePercent, 1);
    availableLayout->addWidget(availableMiB, 1);
    availableLayout->addWidget(availableMode);
    availableThreshold->setToolTip(QStringLiteral("有效完整采样的 MemAvailable 严格低于阈值时通知，不与 zram RAM 相加减；恢复到阈值后重新触发。"));
    form->addRow(QStringLiteral("估算可用低于"), availableThreshold);

    const auto updateWarningControls = [notifications, processWarning, availableWarning, availableThreshold,
                                        availableMode, availablePercent, availableMiB,
                                        abnormalProtection, abnormalGrowth, abnormalProtectionAvailable]() {
        processWarning->setEnabled(notifications->isChecked());
        abnormalProtection->setEnabled(abnormalProtectionAvailable);
        abnormalGrowth->setEnabled(abnormalProtectionAvailable && abnormalProtection->isChecked());
        availableWarning->setEnabled(notifications->isChecked());
        availableThreshold->setEnabled(notifications->isChecked() && availableWarning->isChecked());
        availablePercent->setVisible(availableMode->currentData().toInt() == 0);
        availableMiB->setVisible(availableMode->currentData().toInt() == 1);
    };
    connect(notifications, &QCheckBox::toggled, &dialog, updateWarningControls);
    connect(abnormalProtection, &QCheckBox::toggled, &dialog, updateWarningControls);
    connect(availableWarning, &QCheckBox::toggled, &dialog, updateWarningControls);
    connect(availableMode, &QComboBox::currentIndexChanged, &dialog, updateWarningControls);
    updateWarningControls();

    auto* closeToTray = new QCheckBox(QStringLiteral("关闭窗口时最小化到托盘"), content);
    closeToTray->setObjectName(QStringLiteral("closeToTraySetting"));
    closeToTray->setChecked(closeToTray_);
    closeToTray->setEnabled(trayIcon_ != nullptr);
    if (trayIcon_ == nullptr) {
        closeToTray->setToolTip(QStringLiteral("当前桌面环境未提供系统托盘"));
    }
    form->addRow(closeToTray);
    scroll->setWidget(content);
    layout->addWidget(scroll, 1);

    auto* buttons = new DialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->setButtonText(QDialogButtonBox::Ok, QStringLiteral("保存"));
    buttons->setButtonText(QDialogButtonBox::Cancel, QStringLiteral("取消"));
    auto* testNotification = buttons->addButton(QStringLiteral("测试通知"), QDialogButtonBox::ActionRole);
    testNotification->setObjectName(QStringLiteral("testNotificationButton"));
    connect(testNotification, &QPushButton::clicked, &dialog, [this]() {
        showWarningNotification(QStringLiteral("MemMonitor 测试通知"),
                                QStringLiteral("这是一条测试通知，用于确认桌面通知能否显示，不表示当前内存不足。"));
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    QSize initialSize = dialog.sizeHint().expandedTo(QSize(500, 420));
    if (const QScreen* screen = dialog.screen()) {
        initialSize = initialSize.boundedTo(screen->availableGeometry().size() - QSize(32, 64));
    }
    dialog.resize(initialSize);

    if (focusProtection) {
        QTimer::singleShot(0, &dialog, [scroll, abnormalProtection]() {
            scroll->ensureWidgetVisible(abnormalProtection, 0, 16);
            abnormalProtection->setFocus(Qt::OtherFocusReason);
        });
    }

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    if (!abnormalProcessTerminationEnabled_ && abnormalProtection->isChecked()) {
        QMessageBox confirmation(QMessageBox::Warning, QStringLiteral("启用自动结束进程"),
            QStringLiteral("开启后，MemMonitor 会在检测到进程 PSS 突增，或可确认的新进程首次占用达到阈值，并重读系统指标确认内存压力仍较高时，向该非 root 进程发送不可撤销的 SIGKILL。\n\n"
                           "未保存的数据可能丢失。仅处理当前用户的进程，排除 MemMonitor 自身；发送前复核身份，拒绝当时属于 root、其他用户及身份不可读或不匹配的进程。目标在复核后切换权限仍可能存在竞态。暂停采样时暂停保护；采样可能漏过突发分配，不能保证避免 OOM。\n\n"
                           "确定要启用吗？"),
            QMessageBox::Ok | QMessageBox::Cancel, this);
        confirmation.setDefaultButton(QMessageBox::Cancel);
        confirmation.setEscapeButton(QMessageBox::Cancel);
        if (confirmation.exec() != QMessageBox::Ok) {
            return;
        }
    }

    const bool refreshIntervalChanged = refreshIntervalMs_ != refreshInterval->value();
    refreshIntervalMs_ = refreshInterval->value();
    const bool scopeChanged = defaultProcessScope_ != processScope->currentData().toInt();
    defaultProcessScope_ = processScope->currentData().toInt();
    const bool processWarningChanged = processWarningPercent_ != processWarning->value();
    const bool abnormalProtectionChanged = abnormalProcessTerminationEnabled_ != abnormalProtection->isChecked();
    const bool abnormalGrowthChanged = abnormalGrowthPercent_ != abnormalGrowth->value();
    const bool notificationsChanged = notificationsEnabled_ != notifications->isChecked();
    const int nextAvailableWarningMode = availableMode->currentData().toInt();
    const bool availableWarningChanged = availableMemoryWarningEnabled_ != availableWarning->isChecked()
        || availableMemoryWarningMode_ != nextAvailableWarningMode
        || (nextAvailableWarningMode == 0
                ? availableMemoryWarningPercent_ != availablePercent->value()
                : availableMemoryWarningMiB_ != availableMiB->value());
    const bool warningSettingsChanged = notificationsChanged || processWarningChanged || availableWarningChanged;
    const bool protectionSettingsChanged = refreshIntervalChanged || abnormalProtectionChanged || abnormalGrowthChanged;
    if (notificationsChanged || processWarningChanged) {
        warnedProcesses_.clear();
        pendingProcessWarningTokens_.clear();
    }
    if (protectionSettingsChanged) {
        processGrowthSamples_.clear();
        lastProcessGrowthStartedAt_ = {};
        lastProcessGrowthBootTimeTicks_ = 0;
        if (refreshInFlight_ && !samplingPaused_) {
            discardRefreshResult_ = true;
        }
    }
    if (notificationsChanged || availableWarningChanged) {
        availableMemoryWarningActive_ = false;
        pendingAvailableWarningToken_.reset();
    }
    notificationsEnabled_ = notifications->isChecked();
    processWarningPercent_ = processWarning->value();
    abnormalProcessTerminationEnabled_ = abnormalProtection->isChecked();
    abnormalGrowthPercent_ = abnormalGrowth->value();
    availableMemoryWarningEnabled_ = availableWarning->isChecked();
    availableMemoryWarningMode_ = nextAvailableWarningMode;
    availableMemoryWarningPercent_ = availablePercent->value();
    availableMemoryWarningMiB_ = availableMiB->value();
    closeToTray_ = closeToTray->isChecked();
    refreshTimer_->setInterval(refreshIntervalMs_);
    updateSamplingControls();
    if (scopeChanged || processWarningChanged) {
        applyProcessFilter();
    }
    if (scopeChanged) {
        closeOutOfScopeProcessDetails(true);
    }
    saveSettings();
    if (warningSettingsChanged && hasSnapshot_) {
        checkWarnings(latestSnapshot_);
    }
    if (protectionSettingsChanged && abnormalProcessTerminationEnabled_ && !samplingPaused_) {
        requestRefresh();
    }
}

void MainWindow::loadSettings()
{
    QSettings settings(QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
    refreshIntervalMs_ = boundedSetting(settings, QStringLiteral("refreshIntervalMs"), 1500, 500, 10000);
    defaultProcessScope_ = settings.value(QStringLiteral("defaultProcessScope"), 0).toInt();
    if (defaultProcessScope_ < 0 || defaultProcessScope_ > 2) {
        defaultProcessScope_ = 0;
    }
    notificationsEnabled_ = settings.value(QStringLiteral("notificationsEnabled"), true).toBool();
    processWarningPercent_ = boundedSetting(settings, QStringLiteral("processWarningPercent"), 30, 1, 100);
    abnormalProcessTerminationEnabled_ = ::geteuid() != 0
        && settings.value(QStringLiteral("abnormalProcessTerminationEnabled"), false).toBool();
    abnormalGrowthPercent_ = boundedSetting(settings, QStringLiteral("abnormalGrowthPercent"), 10, 1, 100);
    availableMemoryWarningEnabled_ = settings.value(QStringLiteral("availableMemoryWarningEnabled"), false).toBool();
    availableMemoryWarningMode_ = boundedSetting(settings, QStringLiteral("availableMemoryWarningMode"), 0, 0, 1);
    availableMemoryWarningPercent_ = boundedSetting(settings, QStringLiteral("availableMemoryWarningPercent"), 10, 1, 100);
    availableMemoryWarningMiB_ = boundedSetting(settings, QStringLiteral("availableMemoryWarningMiB"), 1024, 1, 1048576);
    closeToTray_ = settings.value(QStringLiteral("closeToTray"), true).toBool();
    savedWindowGeometry_ = settings.value(QStringLiteral("windowGeometry")).toByteArray();
    savedSplitterState_ = settings.value(QStringLiteral("mainSplitterState")).toByteArray();
}

void MainWindow::saveSettings()
{
    QSettings settings(QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
    settings.setValue(QStringLiteral("refreshIntervalMs"), refreshIntervalMs_);
    settings.setValue(QStringLiteral("defaultProcessScope"), defaultProcessScope_);
    settings.setValue(QStringLiteral("notificationsEnabled"), notificationsEnabled_);
    settings.setValue(QStringLiteral("processWarningPercent"), processWarningPercent_);
    settings.setValue(QStringLiteral("abnormalProcessTerminationEnabled"), abnormalProcessTerminationEnabled_);
    settings.setValue(QStringLiteral("abnormalGrowthPercent"), abnormalGrowthPercent_);
    settings.setValue(QStringLiteral("availableMemoryWarningEnabled"), availableMemoryWarningEnabled_);
    settings.setValue(QStringLiteral("availableMemoryWarningMode"), availableMemoryWarningMode_);
    settings.setValue(QStringLiteral("availableMemoryWarningPercent"), availableMemoryWarningPercent_);
    settings.setValue(QStringLiteral("availableMemoryWarningMiB"), availableMemoryWarningMiB_);
    settings.setValue(QStringLiteral("closeToTray"), closeToTray_);
    settings.setValue(QStringLiteral("windowGeometry"), saveGeometry());
    if (auto* splitter = findChild<QSplitter*>(QStringLiteral("mainSplitter")); splitter != nullptr) {
        settings.setValue(QStringLiteral("mainSplitterState"), splitter->saveState());
    }
}

void MainWindow::changeEvent(QEvent* event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::ApplicationFontChange) {
        updateDynamicFonts();
    }
    if ((event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)
        && pauseButton_ != nullptr && samplingStateLabel_ != nullptr) {
        samplingControlStateKnown_ = false;
        updateSamplingControls();
    }
    if (event->type() == QEvent::PaletteChange && memoryNotice_ != nullptr && hasSnapshot_) {
        updateMemoryNotice(latestSnapshot_);
    }
}

void MainWindow::hideEvent(QHideEvent* event)
{
    QMainWindow::hideEvent(event);
    displayUpdatesDeferred_ = true;
    processTreeIdleTimer_->stop();
}

void MainWindow::showEvent(QShowEvent* event)
{
    QMainWindow::showEvent(event);
    displayUpdatesDeferred_ = false;
    if (hasSnapshot_) {
        updateCards(latestSnapshot_);
        scheduleProcessTreeUpdate();
        updateZramTable(latestSnapshot_);
        updateStatusLabel();
        updateSamplingControls();
    }
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (closeToTray_ && trayIcon_ != nullptr) {
        hide();
        event->ignore();
        return;
    }
    saveSettings();
    event->accept();
    qApp->quit();
}

void MainWindow::showAbout()
{
    QMessageBox::about(this, QStringLiteral("关于 MemMonitor"),
                       QStringLiteral("MemMonitor %1\n\n"
                                      "使用 Linux /proc 读取进程 PSS、RSS 和 SwapPss，使用 zram mm_stat 读取压缩前后和实际内存占用。\n\n"
                                      "PSS 按共享页比例分摊；zram 的 mem_used_total 已包含在物理内存使用量中，不会重复相加。")
                           .arg(QCoreApplication::applicationVersion()));
}

} // namespace memonitor
