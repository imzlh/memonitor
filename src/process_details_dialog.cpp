#include "process_details_dialog.h"
#include "dialog_button_box.h"

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextOption>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace memonitor {
namespace {

QString formatBytes(std::uint64_t bytes)
{
    static const QStringList units{QStringLiteral("B"), QStringLiteral("KiB"), QStringLiteral("MiB"),
                                   QStringLiteral("GiB"), QStringLiteral("TiB")};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit + 1 < units.size()) {
        value /= 1024.0;
        ++unit;
    }
    return QStringLiteral("%1 %2").arg(QString::number(value, 'f', unit == 0 ? 0 : value >= 10.0 ? 1 : 2), units.at(unit));
}

QString memoryValue(std::uint64_t bytes, bool exact)
{
    return exact ? formatBytes(bytes) : QStringLiteral("≈ %1").arg(formatBytes(bytes));
}

QString userIdentity(const ProcessMemory& process)
{
    return process.uid == std::numeric_limits<std::uint64_t>::max()
        ? QStringLiteral("不可读")
        : QStringLiteral("%1 · UID %2")
              .arg(process.userName.isEmpty() ? QStringLiteral("未知用户") : process.userName,
                   QString::number(process.uid));
}

QString tooltipText(const QString& text)
{
    const QString escaped = text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br/>"));
    return QStringLiteral("<qt>%1</qt>").arg(escaped);
}

QLabel* selectableLabel(QWidget* parent, const QString& objectName)
{
    auto* label = new QLabel(parent);
    label->setObjectName(objectName);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    label->setWordWrap(true);
    return label;
}

void setLabelText(QLabel* label, const QString& text)
{
    if (label->text() != text) {
        label->setText(text);
    }
}

class WrappingDetailsText final : public QTextEdit {
public:
    WrappingDetailsText(QWidget* parent, const QString& objectName)
        : QTextEdit(parent)
    {
        setObjectName(objectName);
        setReadOnly(true);
        setAcceptRichText(false);
        setUndoRedoEnabled(false);
        setTabChangesFocus(true);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        document()->setDocumentMargin(0);
        setBackgroundRole(QPalette::Window);
        viewport()->setBackgroundRole(QPalette::Window);
        QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        connect(this, &QTextEdit::textChanged, this, [this]() { updateGeometry(); });
    }

    QSize sizeHint() const override
    {
        return {240, heightForWidth(240)};
    }

    QSize minimumSizeHint() const override
    {
        return {240, fontMetrics().lineSpacing()};
    }

    int heightForWidth(int width) const override
    {
        QTextDocument measurement;
        measurement.setDocumentMargin(0);
        measurement.setDefaultFont(font());
        measurement.setDefaultTextOption(document()->defaultTextOption());
        measurement.setPlainText(toPlainText());
        measurement.setTextWidth(std::max(1, width));
        return static_cast<int>(std::ceil(measurement.size().height()));
    }
};

class DetailsTextField final : public QPlainTextEdit {
public:
    DetailsTextField(int lines, QWidget* parent)
        : QPlainTextEdit(parent)
        , lines_(lines)
    {
        updateHeightConstraints();
    }

protected:
    void changeEvent(QEvent* event) override
    {
        QPlainTextEdit::changeEvent(event);
        if (event->type() == QEvent::FontChange || event->type() == QEvent::ApplicationFontChange) {
            updateHeightConstraints();
        }
    }

private:
    void updateHeightConstraints()
    {
        const int lineHeight = fontMetrics().lineSpacing();
        setMinimumHeight(lineHeight * lines_ + 16);
        setMaximumHeight(lineHeight * (lines_ + 2) + 16);
    }

    const int lines_;
};

class MetricGroup final : public QWidget {
public:
    explicit MetricGroup(QWidget* parent)
        : QWidget(parent)
        , layout_(new QBoxLayout(QBoxLayout::LeftToRight, this))
    {
        layout_->setContentsMargins(0, 0, 0, 0);
        layout_->setSpacing(10);
    }

    void addMetric(QWidget* tile, QLabel* caption, QLabel* value)
    {
        metrics_.push_back({caption, value});
        layout_->addWidget(tile, 1);
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        updateDirection();
    }

    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::LayoutRequest) {
            updateDirection();
        }
        return QWidget::event(event);
    }

private:
    void updateDirection()
    {
        int metricWidth = 0;
        for (const Metric& metric : std::as_const(metrics_)) {
            const QMargins margins = metric.value->parentWidget()->layout()->contentsMargins();
            const int textWidth = std::max(metric.caption->fontMetrics().horizontalAdvance(metric.caption->text()),
                                           metric.value->fontMetrics().horizontalAdvance(metric.value->text()));
            metricWidth = std::max(metricWidth, textWidth + margins.left() + margins.right());
        }
        const int preferredWidth = layout_->count() * metricWidth + (layout_->count() - 1) * layout_->spacing();
        const auto direction = width() < preferredWidth ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
        if (layout_->direction() != direction) {
            layout_->setDirection(direction);
        }
    }

    struct Metric {
        QLabel* caption;
        QLabel* value;
    };
    QBoxLayout* layout_;
    QVector<Metric> metrics_;
};

} // namespace

ProcessDetailsDialog::ProcessDetailsDialog(const ProcessMemory& process, bool applicationOwner, QWidget* parent)
    : QDialog(parent)
    , process_(process)
{
    setObjectName(QStringLiteral("processDetailsDialog"));
    setWindowTitle(QStringLiteral("进程详情 · PID %1").arg(process.pid));
    setAttribute(Qt::WA_DeleteOnClose);
    setMinimumSize(400, 320);
    resize(560, 600);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 12, 16, 12);
    root->setSpacing(12);
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("processDetailsScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget(scroll);
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(12);

    nameLabel_ = new WrappingDetailsText(content, QStringLiteral("processDetailsName"));
    nameLabel_->setAccessibleName(QStringLiteral("进程名称"));
    nameLabel_->setPlainText(process.name);
    layout->addWidget(nameLabel_);
    auto* identity = selectableLabel(content, QStringLiteral("processDetailsIdentity"));
    identity->setText(QStringLiteral("PID %1").arg(process.pid));
    layout->addWidget(identity);
    statusLabel_ = selectableLabel(content, QStringLiteral("processDetailsStatus"));
    layout->addWidget(statusLabel_);

    if (applicationOwner) {
        markAsApplicationOwner();
    }

    auto* metrics = new MetricGroup(content);
    const auto addMetric = [metrics](const QString& caption, const QString& objectName, const QString& explanation) {
        auto* tile = new QWidget(metrics);
        tile->setAutoFillBackground(true);
        tile->setBackgroundRole(QPalette::Base);
        auto* tileLayout = new QVBoxLayout(tile);
        tileLayout->setContentsMargins(12, 10, 12, 10);
        tileLayout->setSpacing(6);
        auto* title = new QLabel(caption, tile);
        title->setWordWrap(true);
        tileLayout->addWidget(title);
        auto* value = selectableLabel(tile, objectName);
        value->setToolTip(explanation);
        tileLayout->addWidget(value);
        metrics->addMetric(tile, title, value);
        return value;
    };
    memoryValue_ = addMetric(QStringLiteral("内存 · PSS"), QStringLiteral("processDetailsMemory"),
                            QStringLiteral("按共享页比例分摊的驻留物理内存；≈ 表示使用 RSS 近似值。"));
    swapValue_ = addMetric(QStringLiteral("交换 · SwapPss"), QStringLiteral("processDetailsSwap"),
                          QStringLiteral("归属该进程的逻辑交换量，包含 zram 中的数据；不是压缩后 RAM。"));
    footprintValue_ = addMetric(QStringLiteral("总足迹"), QStringLiteral("processDetailsFootprint"),
                               QStringLiteral("PSS + SwapPss，驻留内存与逻辑交换量之和。"));
    layout->addWidget(metrics);
    sampleQualityLabel_ = selectableLabel(content, QStringLiteral("processDetailsQuality"));
    layout->addWidget(sampleQualityLabel_);

    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(10);
    parentPidValue_ = selectableLabel(content, QStringLiteral("processDetailsParentPid"));
    form->addRow(QStringLiteral("父进程 PID"), parentPidValue_);
    userValue_ = new WrappingDetailsText(content, QStringLiteral("processDetailsUser"));
    userValue_->setAccessibleName(QStringLiteral("用户"));
    userValue_->setPlainText(userIdentity(process_));
    form->addRow(QStringLiteral("用户"), userValue_);
    rssValue_ = selectableLabel(content, QStringLiteral("processDetailsRss"));
    rssValue_->setToolTip(QStringLiteral("RSS 未分摊共享页，多进程相加会重复计数；告警使用精确 PSS。"));
    form->addRow(QStringLiteral("驻留 RSS"), rssValue_);
    executableValue_ = new QLineEdit(content);
    executableValue_->setObjectName(QStringLiteral("processDetailsExecutable"));
    executableValue_->setAccessibleName(QStringLiteral("可执行文件"));
    executableValue_->setReadOnly(true);
    form->addRow(QStringLiteral("可执行文件"), executableValue_);

    const auto addTextField = [content, form](const QString& caption, const QString& objectName, int lines) {
        auto* field = new DetailsTextField(lines, content);
        field->setObjectName(objectName);
        field->setAccessibleName(caption);
        field->setReadOnly(true);
        field->setTabChangesFocus(true);
        form->addRow(caption, field);
        return field;
    };
    commandValue_ = addTextField(QStringLiteral("命令行"), QStringLiteral("processDetailsCommand"), 3);
    const QString commandExplanation = QStringLiteral("参数以空格连接，未重建 shell 引号；复制结果不保证可直接执行。为控制资源占用，超长命令行限制为 4 KiB 并显示截断标记。命令行不可读时可能回退为可执行路径或进程名。");
    commandValue_->setToolTip(commandExplanation);
    commandValue_->setAccessibleDescription(commandExplanation);
    commandValue_->setPlainText(process_.command);
    windowsValue_ = addTextField(QStringLiteral("窗口"), QStringLiteral("processDetailsWindows"), 2);
    layout->addLayout(form);
    layout->addStretch(1);
    scroll->setWidget(content);
    root->addWidget(scroll, 1);

    auto* buttons = new DialogButtonBox(QDialogButtonBox::Close, this);
    buttons->setButtonText(QDialogButtonBox::Close, QStringLiteral("关闭"));
    auto* copy = buttons->addButton(QStringLiteral("复制详情"), QDialogButtonBox::ActionRole);
    copy->setObjectName(QStringLiteral("copyProcessDetailsButton"));
    connect(copy, &QPushButton::clicked, this, [this]() { QApplication::clipboard()->setText(summary()); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    root->addWidget(buttons);

    updateEmphasisFonts();
    MemorySnapshot initial;
    initial.processes = {process};
    updateSnapshot(initial, {}, false);
}

void ProcessDetailsDialog::changeEvent(QEvent* event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::ApplicationFontChange) {
        updateEmphasisFonts();
    }
}

void ProcessDetailsDialog::updateEmphasisFonts()
{
    if (nameLabel_ != nullptr) {
        QFont titleFont = font();
        titleFont.setPointSizeF(std::max(14.0, titleFont.pointSizeF() + 4.0));
        titleFont.setWeight(QFont::DemiBold);
        nameLabel_->setFont(titleFont);
    }
    QFont valueFont = font();
    valueFont.setPointSizeF(valueFont.pointSizeF() + 2.0);
    valueFont.setWeight(QFont::DemiBold);
    for (QLabel* value : {memoryValue_, swapValue_, footprintValue_}) {
        if (value != nullptr) {
            value->setFont(valueFont);
        }
    }
}

bool ProcessDetailsDialog::matchesProcess(const ProcessMemory& process) const
{
    return process.pid == process_.pid && process.startTimeTicks == process_.startTimeTicks;
}

void ProcessDetailsDialog::markAsApplicationOwner()
{
    if (ownerNote_ != nullptr) {
        return;
    }
    QWidget* content = statusLabel_->parentWidget();
    auto* layout = qobject_cast<QVBoxLayout*>(content->layout());
    ownerNote_ = selectableLabel(content, QStringLiteral("processDetailsOwnerNote"));
    ownerNote_->setText(QStringLiteral("以下为应用所属进程本身的占用；进程列表中的应用汇总还包含子进程。"));
    layout->insertWidget(layout->indexOf(statusLabel_) + 1, ownerNote_);
}

void ProcessDetailsDialog::updateSnapshot(const MemorySnapshot& snapshot, const QVector<WindowInfo>& windows, bool paused)
{
    const ProcessMemory* current = nullptr;
    bool pidFound = false;
    for (const ProcessMemory& candidate : snapshot.processes) {
        if (candidate.pid != process_.pid) {
            continue;
        }
        pidFound = true;
        if (matchesProcess(candidate)) {
            current = &candidate;
        }
        break;
    }
    pidReused_ = pidReused_ || (pidFound && current == nullptr);
    available_ = current != nullptr && !pidReused_;
    if (available_) {
        const bool nameChanged = process_.name != current->name;
        const bool userChanged = userIdentity(process_) != userIdentity(*current);
        const bool commandChanged = process_.command != current->command;
        process_ = *current;
        sampledAt_ = snapshot.timestamp;
        if (nameChanged) {
            nameLabel_->setPlainText(process_.name);
        }
        setLabelText(memoryValue_, memoryValue(process_.pssBytes, process_.pssExact));
        setLabelText(swapValue_, memoryValue(process_.swapPssBytes, process_.swapPssExact));
        setLabelText(footprintValue_, memoryValue(process_.footprintBytes(), process_.pssExact && process_.swapPssExact));
        memoryValue_->setAccessibleName(QStringLiteral("内存 · PSS：%1").arg(memoryValue_->text()));
        swapValue_->setAccessibleName(QStringLiteral("交换 · SwapPss：%1").arg(swapValue_->text()));
        footprintValue_->setAccessibleName(QStringLiteral("总足迹：%1").arg(footprintValue_->text()));
        setLabelText(sampleQualityLabel_, QStringLiteral("PSS：%1；SwapPss：%2。%3")
            .arg(process_.pssExact ? QStringLiteral("精确采样") : QStringLiteral("≈ RSS 近似值"),
                 process_.swapPssExact ? QStringLiteral("精确采样") : QStringLiteral("≈ Swap / VmSwap 近似值"),
                 process_.pssExact && process_.swapPssExact
                     ? QStringLiteral("共享页按比例分摊。")
                     : QStringLiteral("≈ 项共享页可能重复；只有精确 PSS 参与驻留内存告警。")));
        setLabelText(parentPidValue_, process_.ppid >= 0 ? QString::number(process_.ppid) : QStringLiteral("不可读"));
        if (userChanged) {
            userValue_->setPlainText(userIdentity(process_));
        }
        setLabelText(rssValue_, formatBytes(process_.rssBytes));
        if (executableValue_->text() != process_.executable) {
            executableValue_->setText(process_.executable);
            executableValue_->setCursorPosition(0);
            executableValue_->setToolTip(process_.executable.isEmpty() ? QString() : tooltipText(process_.executable));
        }
        executableValue_->setPlaceholderText(QStringLiteral("路径不可读"));
        if (commandChanged) {
            commandValue_->setPlainText(process_.command);
        }
        commandValue_->setPlaceholderText(QStringLiteral("命令行不可读"));
        QStringList windowTitles;
        for (const WindowInfo& window : windows) {
            if (window.pid == process_.pid) {
                markAsApplicationOwner();
                if (!window.title.trimmed().isEmpty()) {
                    windowTitles.push_back(window.title);
                }
            }
        }
        const QString titles = windowTitles.join(QLatin1Char('\n'));
        if (windowTitles_ != titles) {
            windowTitles_ = titles;
            windowsValue_->setPlainText(titles);
        }
        windowsValue_->setPlaceholderText(QStringLiteral("未关联到窗口，或窗口标题不可用"));
    }
    QString status = pidReused_ ? QStringLiteral("原进程已变化，PID 已被复用 · 保留最后一次读数")
        : !available_ ? QStringLiteral("本次采样未读到该进程 · 保留最后一次读数")
        : paused ? QStringLiteral("自动采样已暂停") : QStringLiteral("随采样自动更新");
    if (sampledAt_.isValid()) {
        status += QStringLiteral(" · 采样于 %1").arg(sampledAt_.toLocalTime().toString(QStringLiteral("HH:mm:ss.zzz")));
    }
    setLabelText(statusLabel_, status);
    statusLabel_->setToolTip(QStringLiteral("未读到可能表示进程已退出或权限发生变化。详情以 PID 与进程启动时间绑定，不跟随复用同一 PID 的新进程。"));
}

QString ProcessDetailsDialog::summary() const
{
    const QString executable = executableValue_->text().isEmpty()
        ? executableValue_->placeholderText() : executableValue_->text();
    const QString command = process_.command.isEmpty()
        ? commandValue_->placeholderText() : process_.command;
    const QString windows = windowTitles_.isEmpty()
        ? windowsValue_->placeholderText() : windowTitles_;
    QStringList lines{
        process_.name,
        QStringLiteral("PID: %1").arg(process_.pid),
        statusLabel_->text(),
    };
    if (ownerNote_ != nullptr) {
        lines.push_back(ownerNote_->text());
    }
    lines.append({
        QStringLiteral("PSS: %1").arg(memoryValue_->text()),
        QStringLiteral("SwapPss: %1").arg(swapValue_->text()),
        QStringLiteral("总足迹: %1").arg(footprintValue_->text()),
        sampleQualityLabel_->text(),
        QStringLiteral("父进程 PID: %1").arg(parentPidValue_->text()),
        QStringLiteral("用户: %1").arg(userIdentity(process_)),
        QStringLiteral("RSS: %1").arg(rssValue_->text()),
        QStringLiteral("可执行文件: ") + executable,
        QStringLiteral("命令行: ") + command,
        QStringLiteral("窗口: ") + windows,
    });
    return lines.join(QLatin1Char('\n'));
}

} // namespace memonitor
