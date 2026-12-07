#include "memory_history_chart.h"

#include <QCursor>
#include <QEvent>
#include <QFocusEvent>
#include <QFontMetrics>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QResizeEvent>
#include <QStyle>
#include <QStyleOptionFocusRect>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace memonitor {
namespace {

constexpr qint64 kHistoryDurationMs = 5 * 60 * 1000;
constexpr qsizetype kMaximumSamples = 1024;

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
    return QStringLiteral("%1 %2").arg(QString::number(value, 'f', unit == 0 ? 0 : 1), units.at(unit));
}

QString formatPercent(std::uint64_t used, std::uint64_t total)
{
    return QStringLiteral("%1%").arg(QString::number(static_cast<double>(used) * 100.0
                                                       / static_cast<double>(total), 'f', 1));
}

} // namespace

MemoryHistoryChart::MemoryHistoryChart(QWidget* parent)
    : QWidget(parent)
{
    setMinimumSize(minimumSizeHint());
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::Base);
    setAccessibleName(QStringLiteral("最近五分钟的内存趋势"));
    bindAncestorFilters();
    updateAccessibleDescription();
}

bool MemoryHistoryChart::event(QEvent* event)
{
    const bool parentChanged = event->type() == QEvent::ParentChange;
    const bool handled = QWidget::event(event);
    if (parentChanged) {
        bindAncestorFilters();
        updateHoverFromPointer(true);
    }
    return handled;
}

bool MemoryHistoryChart::eventFilter(QObject* watched, QEvent* event)
{
    if ((event->type() == QEvent::Move || event->type() == QEvent::Resize
         || event->type() == QEvent::ParentChange)
        && ancestorWidgets_.contains(qobject_cast<QWidget*>(watched))) {
        if (event->type() == QEvent::ParentChange) {
            bindAncestorFilters();
        }
        updateHoverFromPointer(true);
    }
    return QWidget::eventFilter(watched, event);
}

void MemoryHistoryChart::bindAncestorFilters()
{
    for (const QPointer<QWidget>& ancestor : std::as_const(ancestorWidgets_)) {
        if (ancestor != nullptr) {
            ancestor->removeEventFilter(this);
        }
    }
    ancestorWidgets_.clear();
    for (QWidget* ancestor = parentWidget(); ancestor != nullptr; ancestor = ancestor->parentWidget()) {
        ancestor->installEventFilter(this);
        ancestorWidgets_.append(ancestor);
    }
}

void MemoryHistoryChart::appendSnapshot(const MemorySnapshot& snapshot, int intervalMs)
{
    if (!snapshot.timestamp.isValid()) {
        return;
    }
    const QString previousHoveredDescription = hoveredSample_ >= 0 && hoveredSample_ < samples_.size()
        ? sampleDescription(samples_.at(hoveredSample_)) : QString();
    const QDateTime keyboardTimestamp = keyboardSelection_ && hoveredSample_ >= 0 && hoveredSample_ < samples_.size()
        ? samples_.at(hoveredSample_).timestamp : QDateTime();
    if (!samples_.isEmpty() && snapshot.timestamp < samples_.constLast().timestamp) {
        samples_.clear();
        breakBeforeNext_ = true;
    }

    Sample sample;
    sample.timestamp = snapshot.timestamp;
    sample.memoryUsed = snapshot.memoryUsedBytes;
    sample.memoryTotal = snapshot.memoryTotalBytes;
    sample.swapUsed = snapshot.swapUsedBytes;
    sample.swapTotal = snapshot.swapTotalBytes;
    sample.tmpUsed = snapshot.tmpPathUsage.usedBytes;
    sample.tmpTotal = snapshot.tmpPathUsage.totalBytes;
    sample.intervalMs = std::clamp(intervalMs, 500, 10000);
    sample.memoryValid = snapshot.memoryInfoComplete && sample.memoryTotal > 0
        && sample.memoryUsed <= sample.memoryTotal;
    sample.swapDisabled = snapshot.swapInfoComplete && sample.swapTotal == 0;
    sample.swapValid = snapshot.swapInfoComplete && sample.swapTotal > 0
        && sample.swapUsed <= sample.swapTotal;
    sample.tmpNonTmpfs = snapshot.memoryDiskTmpPathReadable && !snapshot.tmpPathUsage.tmpfs;
    sample.tmpReadable = snapshot.memoryDiskTmpPathReadable;
    sample.tmpValid = snapshot.memoryDiskTmpPathReadable && snapshot.tmpPathUsage.tmpfs
        && snapshot.tmpPathUsage.readable && sample.tmpTotal > 0 && sample.tmpUsed <= sample.tmpTotal;
    sample.startsSegment = breakBeforeNext_;
    if (!samples_.isEmpty()) {
        const Sample& previous = samples_.constLast();
        sample.startsSegment = sample.startsSegment
            || previous.timestamp.msecsTo(sample.timestamp)
                > static_cast<qint64>(std::max(previous.intervalMs, sample.intervalMs)) * 3;
    }
    if (!samples_.isEmpty() && sample.timestamp == samples_.constLast().timestamp) {
        sample.startsSegment = sample.startsSegment || samples_.constLast().startsSegment;
        samples_.last() = sample;
    } else {
        samples_.push_back(sample);
    }
    const QDateTime cutoff = sample.timestamp.addMSecs(-kHistoryDurationMs);
    qsizetype expired = 0;
    while (expired < samples_.size() && samples_.at(expired).timestamp < cutoff) {
        ++expired;
    }
    expired = std::max(expired, samples_.size() - kMaximumSamples);
    if (expired > 0) {
        samples_.remove(0, expired);
    }
    breakBeforeNext_ = paused_;
    const int requiredHeight = minimumHeightForWidth(width());
    if (minimumHeight() != requiredHeight) {
        setMinimumHeight(requiredHeight);
        updateGeometry();
    }
    hoveredSample_ = -1;
    if (keyboardTimestamp.isValid()) {
        for (qsizetype index = 0; index < samples_.size(); ++index) {
            if (samples_.at(index).timestamp == keyboardTimestamp) {
                hoveredSample_ = index;
                break;
            }
        }
    }
    if (hoveredSample_ < 0 && keyboardSelection_ && !samples_.isEmpty()) {
        hoveredSample_ = 0;
    } else if (!keyboardSelection_ && pointerInside_) {
        const QPoint localPointer = mapFromGlobal(pointerGlobalPosition_);
        const bool pointerVisible = !isVisible() || visibleRegion().contains(localPointer);
        hoveredSample_ = pointerVisible ? sampleAt(localPointer) : -1;
    }
    const QPoint keyboardAnchor(width() / 2, static_cast<int>(plotRect().center().y()));
    if (keyboardSelection_ && (!isVisible() || !visibleRegion().contains(keyboardAnchor))) {
        keyboardTooltipSuppressed_ = true;
    }
    if (hoveredSample_ >= 0 && (!keyboardSelection_ || !keyboardTooltipSuppressed_)) {
        const QPoint tipPosition = keyboardSelection_
            ? mapToGlobal(keyboardAnchor) : QCursor::pos();
        const QString description = sampleDescription(samples_.at(hoveredSample_));
        if (description != previousHoveredDescription || !QToolTip::isVisible()
            || QToolTip::text() != description) {
            QToolTip::showText(tipPosition, description, keyboardSelection_ ? nullptr : this);
        }
    } else {
        hideTooltipIfOwned(previousHoveredDescription);
    }
    updateAccessibleDescription();
    update();
}

void MemoryHistoryChart::setPaused(bool paused)
{
    if (paused_ == paused) {
        return;
    }
    paused_ = paused;
    if (paused) {
        breakBeforeNext_ = true;
    }
    updateAccessibleDescription();
    update();
}

QSize MemoryHistoryChart::sizeHint() const
{
    return {640, std::max(400, minimumHeightForWidth(640))};
}

QSize MemoryHistoryChart::minimumSizeHint() const
{
    QFont valueFont = font();
    valueFont.setPointSizeF(std::max(14.0, valueFont.pointSizeF() + 6.0));
    valueFont.setWeight(QFont::DemiBold);
    const QFontMetrics labelMetrics(font());
    const QFontMetrics valueMetrics(valueFont);
    const qreal labelWidth = std::max(labelMetrics.horizontalAdvance(QStringLiteral("物理内存")),
                                      labelMetrics.horizontalAdvance(QStringLiteral("交换区")));
    const qreal valueWidth = valueMetrics.horizontalAdvance(QStringLiteral("100.0%"));
    const qreal plotLeft = axisLabelWidth() + 12.0;
    const int minimumWidth = std::max(320,
        static_cast<int>(std::ceil(plotLeft + 2.0 * std::max(labelWidth + 24.0, valueWidth))));
    return {minimumWidth, minimumHeightForWidth(minimumWidth)};
}

bool MemoryHistoryChart::hasHeightForWidth() const
{
    return true;
}

int MemoryHistoryChart::heightForWidth(int availableWidth) const
{
    return minimumHeightForWidth(availableWidth);
}

int MemoryHistoryChart::minimumHeightForWidth(int availableWidth) const
{
    QFont detailFont = font();
    detailFont.setPointSizeF(std::max(8.0, detailFont.pointSizeF() - 1.0));
    const qreal tickHeight = QFontMetrics(detailFont).height();
    const qreal minimumPlotHeight = std::max(120.0, tickHeight * 4.0 + 8.0);
    const int minimumHeight = static_cast<int>(std::ceil(
        summaryLayout(availableWidth).height + minimumPlotHeight + footerHeight()));
    return std::max(280, minimumHeight);
}

void MemoryHistoryChart::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::ApplicationFontChange) {
        setMinimumSize(minimumSizeHint().width(), minimumHeightForWidth(width()));
        updateGeometry();
        updateHoverFromPointer();
    }
}

void MemoryHistoryChart::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    setMinimumHeight(minimumHeightForWidth(event->size().width()));
    updateHoverFromPointer();
}

void MemoryHistoryChart::updateHoverFromPointer(bool checkVisibleRegion)
{
    if (keyboardSelection_) {
        keyboardTooltipSuppressed_ = true;
        if (hoveredSample_ >= 0 && hoveredSample_ < samples_.size()) {
            hideTooltipIfOwned(sampleDescription(samples_.at(hoveredSample_)));
        }
        return;
    }
    if (!pointerInside_) {
        return;
    }
    const QPoint localPointer = mapFromGlobal(pointerGlobalPosition_);
    const qsizetype nearest = checkVisibleRegion && isVisible()
        && !visibleRegion().contains(localPointer) ? -1 : sampleAt(localPointer);
    if (nearest == hoveredSample_) {
        return;
    }
    const QString previousDescription = hoveredSample_ >= 0 && hoveredSample_ < samples_.size()
        ? sampleDescription(samples_.at(hoveredSample_)) : QString();
    hoveredSample_ = nearest;
    if (hoveredSample_ >= 0) {
        QToolTip::showText(pointerGlobalPosition_, sampleDescription(samples_.at(hoveredSample_)), this);
    } else {
        hideTooltipIfOwned(previousDescription);
    }
    updateAccessibleDescription();
    update();
}

void MemoryHistoryChart::moveEvent(QMoveEvent* event)
{
    QWidget::moveEvent(event);
    updateHoverFromPointer(true);
}

QRectF MemoryHistoryChart::plotRect() const
{
    const qreal top = headerHeight();
    const qreal left = axisLabelWidth() + 12.0;
    return QRectF(left, top, std::max<qreal>(0.0, width() - left - 20.0),
                  std::max<qreal>(0.0, height() - top - footerHeight()));
}

qreal MemoryHistoryChart::axisLabelWidth() const
{
    QFont detailFont = font();
    detailFont.setPointSizeF(std::max(8.0, detailFont.pointSizeF() - 1.0));
    return std::max<qreal>(36.0, QFontMetrics(detailFont).horizontalAdvance(QStringLiteral("100%")));
}

MemoryHistoryChart::SummaryLayout MemoryHistoryChart::summaryLayout(int availableWidth) const
{
    SummaryLayout layout;
    QFont valueFont = font();
    valueFont.setPointSizeF(std::max(14.0, valueFont.pointSizeF() + 6.0));
    valueFont.setWeight(QFont::DemiBold);
    QFont detailFont = font();
    detailFont.setPointSizeF(std::max(8.0, detailFont.pointSizeF() - 1.0));
    const QFontMetrics detailMetrics(detailFont);
    const int labelHeight = fontMetrics().height();
    const int valueHeight = QFontMetrics(valueFont).height();
    const QFontMetrics titleMetrics(font());
    const qreal widestTitle = std::max({
        titleMetrics.horizontalAdvance(QStringLiteral("物理内存")),
        titleMetrics.horizontalAdvance(QStringLiteral("交换区")),
        titleMetrics.horizontalAdvance(QStringLiteral("/tmp 内存盘")),
    });
    const qreal threeColumnWidth = std::max<qreal>(1.0, (availableWidth - 48.0) / 3.0);
    const bool tmpSummaryUsesSecondRow = threeColumnWidth < widestTitle + 24.0;
    const qreal columnWidth = std::max(1.0,
        (availableWidth - 48.0) / (tmpSummaryUsesSecondRow ? 2.0 : 3.0));
    const Sample* current = samples_.isEmpty() ? nullptr : &samples_.constLast();
    layout.height = labelHeight * 3.0 + 52.0;
    for (std::size_t series = 0; series < layout.series.size(); ++series) {
        SummarySeries& summary = layout.series.at(series);
        const bool tmpOnSecondRow = tmpSummaryUsesSecondRow && series == 2;
        const qreal itemWidth = tmpOnSecondRow ? std::max(1, availableWidth - 32)
                                               : columnWidth;
        const qreal left = tmpOnSecondRow ? 16.0
            : 16.0 + static_cast<qreal>(series) * (columnWidth + 8.0);
        const qreal rowTop = tmpOnSecondRow
            ? std::max(layout.series.at(0).detailBounds.bottom(), layout.series.at(1).detailBounds.bottom()) + 12.0
            : 0.0;
        summary.title = series == 0 ? QStringLiteral("物理内存")
            : series == 1 ? QStringLiteral("交换区") : QStringLiteral("/tmp 内存盘");
        const bool valid = current != nullptr && (series == 0 ? current->memoryValid
            : series == 1 ? current->swapValid : current->tmpValid);
        const std::uint64_t used = current == nullptr ? 0 : series == 0 ? current->memoryUsed
            : series == 1 ? current->swapUsed : current->tmpUsed;
        const std::uint64_t total = current == nullptr ? 0 : series == 0 ? current->memoryTotal
            : series == 1 ? current->swapTotal : current->tmpTotal;
        summary.value = valid ? formatPercent(used, total)
            : current == nullptr ? QStringLiteral("--")
            : series == 1 && current->swapDisabled ? QStringLiteral("未启用")
            : series == 2 && current->tmpNonTmpfs ? QStringLiteral("--") : QStringLiteral("不可读");
        summary.detail = valid ? QStringLiteral("%1 / %2")
            .arg(formatBytes(used).replace(QLatin1Char(' '), QChar::Nbsp),
                 formatBytes(total).replace(QLatin1Char(' '), QChar::Nbsp))
            : series == 1 && current != nullptr && current->swapDisabled
                ? QStringLiteral("未启用交换区，不计算使用率")
            : series == 2 && current != nullptr && current->tmpNonTmpfs
                ? QStringLiteral("/tmp 不是 tmpfs 内存盘")
            : series == 2 && current != nullptr && !current->tmpReadable
                ? QStringLiteral("无法确认 /tmp 所在挂载")
            : series == 2 && current != nullptr
                ? QStringLiteral("tmpfs 容量或用量不可读") : QStringLiteral("使用率按各自总容量计算");
        if (valid && detailMetrics.horizontalAdvance(summary.detail) > itemWidth) {
            summary.detail.replace(QStringLiteral(" / "), QStringLiteral(" /\n"));
        }
        const int detailHeight = detailMetrics.boundingRect(
            QRect(0, 0, static_cast<int>(std::floor(itemWidth)), 10000),
            Qt::TextWordWrap, summary.detail).height();
        summary.titleBounds = QRectF(left + 24.0, rowTop + 20.0,
                                     std::max(1.0, itemWidth - 24.0), labelHeight);
        summary.valueBounds = QRectF(left, rowTop + 26.0 + labelHeight, itemWidth, valueHeight);
        summary.detailBounds = QRectF(left, rowTop + 30.0 + labelHeight + valueHeight,
                                      itemWidth, detailHeight);
        layout.height = std::max(layout.height,
            summary.detailBounds.bottom() + std::max(12.0, detailMetrics.height() / 2.0 + 8.0));
    }
    return layout;
}

qreal MemoryHistoryChart::headerHeight() const
{
    return summaryLayout(width()).height;
}

qreal MemoryHistoryChart::footerHeight() const
{
    QFont detailFont = font();
    detailFont.setPointSizeF(std::max(8.0, detailFont.pointSizeF() - 1.0));
    return std::max<qreal>(38.0, QFontMetrics(detailFont).height() + 20.0);
}

std::array<MemoryHistoryChart::TimeAxisLabel, 3> MemoryHistoryChart::timeAxisLabels() const
{
    QFont detailFont = font();
    detailFont.setPointSizeF(std::max(8.0, detailFont.pointSizeF() - 1.0));
    const QFontMetrics metrics(detailFont);
    const QRectF plot = plotRect();
    const qint64 durationMs = visibleDurationMs();
    const auto durationText = [](qint64 milliseconds, bool compact) {
        const qint64 minutes = milliseconds / 60000;
        const qint64 seconds = milliseconds % 60000 / 1000;
        return minutes == 0 ? (compact ? QStringLiteral("%1秒前") : QStringLiteral("%1 秒前")).arg(seconds)
            : seconds == 0 ? (compact ? QStringLiteral("%1分钟前") : QStringLiteral("%1 分钟前")).arg(minutes)
                           : (compact ? QStringLiteral("%1分%2秒前") : QStringLiteral("%1 分 %2 秒前"))
                               .arg(minutes).arg(seconds);
    };
    const auto makeLabels = [&](bool compact) {
        std::array<TimeAxisLabel, 3> labels;
        labels.at(0).text = durationText(durationMs, compact);
        labels.at(1).text = durationText(durationMs / 2, compact);
        labels.at(2).text = paused_ ? QStringLiteral("暂停于此") : QStringLiteral("最新采样");
        for (std::size_t index = 0; index < labels.size(); ++index) {
            TimeAxisLabel& label = labels.at(index);
            const qreal textWidth = metrics.horizontalAdvance(label.text);
            const qreal left = index == 0 ? plot.left()
                : index == 1 ? plot.center().x() - textWidth / 2.0 : plot.right() - textWidth;
            label.bounds = QRectF(left, plot.bottom() + 10.0, textWidth, metrics.height());
        }
        return labels;
    };
    const auto fits = [](const std::array<TimeAxisLabel, 3>& labels) {
        return labels.at(0).bounds.right() + 8.0 <= labels.at(1).bounds.left()
            && labels.at(1).bounds.right() + 8.0 <= labels.at(2).bounds.left();
    };
    auto labels = makeLabels(false);
    if (!fits(labels)) {
        labels = makeLabels(true);
        if (!fits(labels)) {
            labels.at(1) = {};
        }
    }
    return labels;
}

qint64 MemoryHistoryChart::visibleDurationMs() const
{
    const qint64 span = samples_.size() < 2 ? 0
        : samples_.constFirst().timestamp.msecsTo(samples_.constLast().timestamp);
    return std::clamp(((span + 59999) / 60000) * 60000, qint64{60000}, kHistoryDurationMs);
}

qsizetype MemoryHistoryChart::sampleAt(const QPointF& position) const
{
    const QRectF plot = plotRect();
    if (samples_.isEmpty() || !plot.contains(position)) {
        return -1;
    }

    const qint64 latestMs = samples_.constLast().timestamp.toMSecsSinceEpoch();
    const double targetMs = static_cast<double>(latestMs)
        - (plot.right() - position.x()) / plot.width() * static_cast<double>(visibleDurationMs());
    double nearestDistance = std::numeric_limits<double>::max();
    qsizetype nearest = -1;
    for (qsizetype index = 0; index < samples_.size(); ++index) {
        const double distance = std::abs(static_cast<double>(samples_.at(index).timestamp.toMSecsSinceEpoch()) - targetMs);
        if (distance < nearestDistance) {
            nearestDistance = distance;
            nearest = index;
        }
    }
    if (nearestDistance / static_cast<double>(visibleDurationMs()) * plot.width() > 12.0) {
        return -1;
    }
    return nearest;
}

QString MemoryHistoryChart::sampleDescription(const Sample& sample) const
{
    const QString memory = sample.memoryValid
        ? QStringLiteral("%1 / %2（%3）").arg(formatBytes(sample.memoryUsed), formatBytes(sample.memoryTotal),
                                            formatPercent(sample.memoryUsed, sample.memoryTotal))
        : QStringLiteral("不可读");
    const QString swap = sample.swapValid
        ? QStringLiteral("%1 / %2（%3）").arg(formatBytes(sample.swapUsed), formatBytes(sample.swapTotal),
                                            formatPercent(sample.swapUsed, sample.swapTotal))
        : sample.swapDisabled ? QStringLiteral("未启用") : QStringLiteral("不可读");
    const QString tmp = sample.tmpValid
        ? QStringLiteral("%1 / %2（%3）").arg(formatBytes(sample.tmpUsed), formatBytes(sample.tmpTotal),
                                            formatPercent(sample.tmpUsed, sample.tmpTotal))
        : sample.tmpNonTmpfs ? QStringLiteral("不是 tmpfs")
        : sample.tmpReadable ? QStringLiteral("不可读") : QStringLiteral("未确认");
    return QStringLiteral("%1\n物理内存：%2\n交换区：%3\n/tmp：%4")
        .arg(sample.timestamp.toLocalTime().toString(QStringLiteral("HH:mm:ss.zzz")), memory, swap, tmp);
}

void MemoryHistoryChart::hideTooltipIfOwned(const QString& description) const
{
    if (!description.isEmpty() && QToolTip::isVisible() && QToolTip::text() == description) {
        QToolTip::hideText();
    }
}

void MemoryHistoryChart::updateAccessibleDescription()
{
    const QString usageExplanation = !samples_.isEmpty() && samples_.constLast().swapDisabled
        ? QStringLiteral("物理内存使用率按物理容量计算；交换区未启用，因此不计算交换区使用率")
        : QStringLiteral("物理内存与交换区使用率分别以各自容量计算；/tmp 仅在确认 tmpfs 且容量可读时绘制");
    QString description = QStringLiteral("%1；缺失采样和暂停期间不连接曲线。\n%2")
                              .arg(usageExplanation, paused_ ? QStringLiteral("自动采样已暂停。")
                                                            : QStringLiteral("自动采样正在运行。"));
    description += QStringLiteral(" 使用左右方向键浏览采样，Home 和 End 跳至最早或最新采样。");
    if (!samples_.isEmpty()) {
        description += QStringLiteral("\n最新采样：%1").arg(sampleDescription(samples_.constLast()));
    }
    if (hoveredSample_ >= 0 && hoveredSample_ < samples_.size()) {
        description += QStringLiteral("\n选中采样 %1 / %2：%3")
                           .arg(hoveredSample_ + 1)
                           .arg(samples_.size())
                           .arg(sampleDescription(samples_.at(hoveredSample_)));
    }
    setAccessibleDescription(description);
}

void MemoryHistoryChart::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event)
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    const QColor text = palette().color(QPalette::Text);
    const QColor muted = palette().color(QPalette::PlaceholderText);
    const QColor memoryColor = palette().color(QPalette::Highlight);
    const QColor swapColor = palette().color(QPalette::Window).lightness() < 128
        ? QColor(QStringLiteral("#c49ade")) : QColor(QStringLiteral("#8757a1"));
    const QColor tmpColor = palette().color(QPalette::Window).lightness() < 128
        ? QColor(QStringLiteral("#e6ad5c")) : QColor(QStringLiteral("#b06b00"));
    QFont valueFont = font();
    valueFont.setPointSizeF(std::max(14.0, valueFont.pointSizeF() + 6.0));
    valueFont.setWeight(QFont::DemiBold);
    QFont detailFont = font();
    detailFont.setPointSizeF(std::max(8.0, detailFont.pointSizeF() - 1.0));
    const QFontMetrics detailMetrics(detailFont);
    const Sample* current = samples_.isEmpty() ? nullptr : &samples_.constLast();

    const SummaryLayout summary = summaryLayout(width());
    for (std::size_t series = 0; series < summary.series.size(); ++series) {
        const SummarySeries& reading = summary.series.at(series);
        const qreal left = reading.valueBounds.left();
        const qreal markerY = reading.titleBounds.center().y();
        const QColor color = series == 0 ? memoryColor : series == 1 ? swapColor : tmpColor;
        painter.setPen(QPen(color, 2.0, series == 0 ? Qt::SolidLine : series == 1 ? Qt::DashLine : Qt::DotLine));
        painter.drawLine(QPointF(left, markerY), QPointF(left + 16.0, markerY));
        painter.setPen(text);
        painter.setFont(font());
        painter.drawText(reading.titleBounds, Qt::AlignLeft | Qt::AlignVCenter, reading.title);
        painter.setFont(valueFont);
        painter.drawText(reading.valueBounds, Qt::AlignLeft | Qt::AlignVCenter, reading.value);
        painter.setPen(muted);
        painter.setFont(detailFont);
        painter.drawText(reading.detailBounds, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, reading.detail);
    }

    const QRectF plot = plotRect();
    painter.setFont(detailFont);
    for (int tick = 0; tick <= 4; ++tick) {
        const qreal vertical = plot.bottom() - plot.height() * tick / 4.0;
        QColor grid = palette().color(QPalette::Mid);
        grid.setAlpha(75);
        painter.setPen(QPen(grid, 1.0, Qt::DotLine));
        painter.drawLine(QPointF(plot.left(), vertical), QPointF(plot.right(), vertical));
        painter.setPen(muted);
        painter.drawText(QRectF(2.0, vertical - detailMetrics.height() / 2.0,
                                plot.left() - 10.0, detailMetrics.height()),
                         Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("%1%").arg(tick * 25));
    }
    const qint64 durationMs = visibleDurationMs();
    for (const TimeAxisLabel& label : timeAxisLabels()) {
        if (!label.text.isEmpty()) {
            painter.drawText(label.bounds, Qt::AlignLeft | Qt::AlignVCenter, label.text);
        }
    }

    bool hasValidData = false;
    if (current != nullptr) {
        const qint64 latestMs = current->timestamp.toMSecsSinceEpoch();
        const auto horizontalPosition = [&plot, latestMs, durationMs](const Sample& sample) {
            return plot.right() - static_cast<double>(latestMs - sample.timestamp.toMSecsSinceEpoch())
                / static_cast<double>(durationMs) * plot.width();
        };
        painter.save();
        painter.setClipRect(plot.adjusted(-4.0, -4.0, 4.0, 4.0));
        for (int series = 0; series < 3; ++series) {
            QVector<QPolygonF> segments;
            bool connected = false;
            for (const Sample& sample : samples_) {
                const bool valid = series == 0 ? sample.memoryValid
                    : series == 1 ? sample.swapValid : sample.tmpValid;
                if (!valid) {
                    connected = false;
                    continue;
                }
                hasValidData = true;
                if (!connected || sample.startsSegment) {
                    segments.push_back(QPolygonF());
                }
                const double ratio = static_cast<double>(series == 0 ? sample.memoryUsed
                    : series == 1 ? sample.swapUsed : sample.tmpUsed)
                    / static_cast<double>(series == 0 ? sample.memoryTotal
                        : series == 1 ? sample.swapTotal : sample.tmpTotal);
                segments.last().push_back(QPointF(horizontalPosition(sample), plot.bottom() - plot.height() * ratio));
                connected = true;
            }
            const QColor color = series == 0 ? memoryColor : series == 1 ? swapColor : tmpColor;
            const Qt::PenStyle lineStyle = series == 0 ? Qt::SolidLine
                : series == 1 ? Qt::DashLine : Qt::DotLine;
            for (const QPolygonF& segment : segments) {
                if (series == 0 && segment.size() > 1) {
                    QPainterPath area;
                    area.addPolygon(segment);
                    area.lineTo(segment.constLast().x(), plot.bottom());
                    area.lineTo(segment.constFirst().x(), plot.bottom());
                    area.closeSubpath();
                    QColor fill = color;
                    fill.setAlpha(22);
                    painter.fillPath(area, fill);
                }
                painter.setPen(QPen(color, 2.0, lineStyle,
                                    Qt::RoundCap, Qt::RoundJoin));
                painter.setBrush(Qt::NoBrush);
                painter.drawPolyline(segment);
                painter.setBrush(color);
                painter.setPen(Qt::NoPen);
                painter.drawEllipse(segment.constLast(), 3.0, 3.0);
            }
        }
        if (hoveredSample_ >= 0 && hoveredSample_ < samples_.size()) {
            const qreal horizontal = horizontalPosition(samples_.at(hoveredSample_));
            painter.setPen(QPen(muted, 1.0, Qt::DashLine));
            painter.drawLine(QPointF(horizontal, plot.top()), QPointF(horizontal, plot.bottom()));
        }
        painter.restore();
    }
    if (!hasValidData) {
        painter.setPen(muted);
        painter.setFont(font());
        painter.drawText(plot.adjusted(12.0, 12.0, -12.0, -12.0), Qt::AlignCenter | Qt::TextWordWrap,
                         current == nullptr ? QStringLiteral("等待第一次采样\n开始记录后，内存变化将显示在这里")
                                            : QStringLiteral("暂无可绘制的有效采样\n无法读取的数据会保留为空白"));
    }
    if (hasFocus()) {
        QStyleOptionFocusRect option;
        option.initFrom(this);
        option.rect = rect().adjusted(2, 2, -2, -2);
        option.backgroundColor = palette().color(QPalette::Base);
        style()->drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, this);
    }
}

void MemoryHistoryChart::mouseMoveEvent(QMouseEvent* event)
{
    const QRectF plot = plotRect();
    if (!plot.contains(event->position())) {
        pointerInside_ = false;
        leaveEvent(nullptr);
        return;
    }
    pointerInside_ = true;
    pointerGlobalPosition_ = event->globalPosition().toPoint();
    const qsizetype nearest = sampleAt(mapFromGlobal(pointerGlobalPosition_));
    if (nearest < 0) {
        const bool selectionChanged = hoveredSample_ >= 0 || keyboardSelection_;
        const QString description = hoveredSample_ >= 0 && hoveredSample_ < samples_.size()
            ? sampleDescription(samples_.at(hoveredSample_)) : QString();
        hoveredSample_ = -1;
        keyboardSelection_ = false;
        keyboardTooltipSuppressed_ = false;
        hideTooltipIfOwned(description);
        if (selectionChanged) {
            updateAccessibleDescription();
            update();
        }
        return;
    }
    const bool selectionChanged = nearest != hoveredSample_ || keyboardSelection_;
    hoveredSample_ = nearest;
    keyboardSelection_ = false;
    keyboardTooltipSuppressed_ = false;
    const QString description = sampleDescription(samples_.at(nearest));
    if (selectionChanged || !QToolTip::isVisible() || QToolTip::text() != description) {
        QToolTip::showText(event->globalPosition().toPoint(), description, this);
    }
    if (selectionChanged) {
        updateAccessibleDescription();
        update();
    }
}

void MemoryHistoryChart::keyPressEvent(QKeyEvent* event)
{
    if (samples_.isEmpty()) {
        QWidget::keyPressEvent(event);
        return;
    }

    qsizetype next = hoveredSample_;
    switch (event->key()) {
    case Qt::Key_Left:
        next = hoveredSample_ < 0 ? samples_.size() - 1 : hoveredSample_ - 1;
        break;
    case Qt::Key_Right:
        next = hoveredSample_ < 0 ? samples_.size() - 1 : hoveredSample_ + 1;
        break;
    case Qt::Key_Home:
        next = 0;
        break;
    case Qt::Key_End:
        next = samples_.size() - 1;
        break;
    default:
        QWidget::keyPressEvent(event);
        return;
    }

    const QString previousDescription = hoveredSample_ >= 0 && hoveredSample_ < samples_.size()
        ? sampleDescription(samples_.at(hoveredSample_)) : QString();
    hoveredSample_ = std::clamp(next, qsizetype{0}, samples_.size() - 1);
    keyboardSelection_ = true;
    const QRectF plot = plotRect();
    const QPoint anchor(width() / 2, static_cast<int>(plot.center().y()));
    keyboardTooltipSuppressed_ = !isVisible() || !visibleRegion().contains(anchor);
    if (!keyboardTooltipSuppressed_) {
        const QString description = sampleDescription(samples_.at(hoveredSample_));
        if (QToolTip::isVisible() && QToolTip::text() == description) {
            QToolTip::showText(mapToGlobal(anchor), description, this);
        }
        QToolTip::showText(mapToGlobal(anchor), description);
    } else {
        hideTooltipIfOwned(previousDescription);
    }
    updateAccessibleDescription();
    update();
    event->accept();
}

void MemoryHistoryChart::focusInEvent(QFocusEvent* event)
{
    QWidget::focusInEvent(event);
    update();
}

void MemoryHistoryChart::focusOutEvent(QFocusEvent* event)
{
    QWidget::focusOutEvent(event);
    if (keyboardSelection_) {
        const QString description = hoveredSample_ >= 0 && hoveredSample_ < samples_.size()
            ? sampleDescription(samples_.at(hoveredSample_)) : QString();
        const QPoint localPointer = mapFromGlobal(pointerGlobalPosition_);
        const bool pointerVisible = !isVisible() || visibleRegion().contains(localPointer);
        hoveredSample_ = pointerInside_ && pointerVisible ? sampleAt(localPointer) : -1;
        keyboardSelection_ = false;
        keyboardTooltipSuppressed_ = false;
        if (hoveredSample_ >= 0) {
            QToolTip::showText(pointerGlobalPosition_, sampleDescription(samples_.at(hoveredSample_)), this);
        } else {
            hideTooltipIfOwned(description);
        }
        updateAccessibleDescription();
    }
    update();
}

void MemoryHistoryChart::hideEvent(QHideEvent* event)
{
    const QString ownedTooltip = hoveredSample_ >= 0 && hoveredSample_ < samples_.size()
        ? sampleDescription(samples_.at(hoveredSample_)) : QString();
    QWidget::hideEvent(event);
    pointerInside_ = false;
    hoveredSample_ = -1;
    keyboardSelection_ = false;
    keyboardTooltipSuppressed_ = false;
    hideTooltipIfOwned(ownedTooltip);
    updateAccessibleDescription();
    update();
}

void MemoryHistoryChart::leaveEvent(QEvent* event)
{
    Q_UNUSED(event)
    pointerInside_ = false;
    if (keyboardSelection_ && hasFocus()) {
        update();
        return;
    }
    const QString description = hoveredSample_ >= 0 && hoveredSample_ < samples_.size()
        ? sampleDescription(samples_.at(hoveredSample_)) : QString();
    hoveredSample_ = -1;
    keyboardSelection_ = false;
    keyboardTooltipSuppressed_ = false;
    hideTooltipIfOwned(description);
    updateAccessibleDescription();
    update();
}

} // namespace memonitor
