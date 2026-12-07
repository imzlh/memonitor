#include "memory_pie_chart.h"

#include <QEvent>
#include <QFocusEvent>
#include <QFontMetrics>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QPainter>
#include <QPalette>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QStyle>
#include <QStyleOptionFocusRect>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <utility>

namespace memonitor {
namespace {

constexpr qreal kPhysicalRingInnerInset = 0.11;
constexpr qreal kLogicalRingOuterInset = 0.16;
constexpr qreal kLogicalRingInnerInset = 0.21;
constexpr qreal kPhysicalRingInnerRadius = 1.0 - 2.0 * kPhysicalRingInnerInset;
constexpr qreal kLogicalRingOuterRadius = 1.0 - 2.0 * kLogicalRingOuterInset;
constexpr qreal kLogicalRingInnerRadius = 1.0 - 2.0 * kLogicalRingInnerInset;
constexpr qreal kMinimumChartDiameter = 144.0;
constexpr qreal kMaximumChartDiameter = 210.0;

QString formatBytes(std::uint64_t bytes)
{
    static const QStringList units{
        QStringLiteral("B"), QStringLiteral("KiB"), QStringLiteral("MiB"),
        QStringLiteral("GiB"), QStringLiteral("TiB")};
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

} // namespace

MemoryPieChart::MemoryPieChart(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setAttribute(Qt::WA_Hover, true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(280, heightForWidth(280));
    QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
    setAccessibleName(QStringLiteral("整体内存分布"));
    bindAncestorFilters();
    updateTooltip();
}

bool MemoryPieChart::event(QEvent* event)
{
    const bool parentChanged = event->type() == QEvent::ParentChange;
    const bool handled = QWidget::event(event);
    if (parentChanged) {
        bindAncestorFilters();
        updateHoverFromPointer(true);
    }
    return handled;
}

bool MemoryPieChart::eventFilter(QObject* watched, QEvent* event)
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

void MemoryPieChart::bindAncestorFilters()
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

void MemoryPieChart::setMemory(std::uint64_t totalBytes,
                               std::uint64_t availableBytes,
                               std::uint64_t zramBytes,
                               std::uint64_t zramLogicalBytes,
                               std::uint64_t zramCapacityBytes,
                               bool zramStatisticsComplete)
{
    const Segment previousHoveredSegment = hoveredSegment_;
    const QString previousTooltip = previousHoveredSegment != Segment::None
        ? tooltipFor(previousHoveredSegment) : QString();
    samplingAttempted_ = true;
    totalBytes_ = totalBytes;
    availableBytes_ = std::min(availableBytes, totalBytes);
    usedBytes_ = totalBytes_ - availableBytes_;
    zramStatisticsComplete_ = zramStatisticsComplete;
    zramReportedBytes_ = zramBytes;
    zramValueClamped_ = zramStatisticsComplete_ && zramBytes > usedBytes_;
    zramRamBytes_ = zramStatisticsComplete_ ? std::min(zramBytes, usedBytes_) : 0;
    zramLogicalBytes_ = zramLogicalBytes;
    zramCapacityBytes_ = zramStatisticsComplete_ ? zramCapacityBytes : 0;
    regularBytes_ = usedBytes_ - zramRamBytes_;
    hasSnapshot_ = totalBytes_ > 0;
    setMinimumHeight(heightForWidth(width()));
    updateGeometry();
    if (!hasSnapshot_) {
        keyboardSelection_ = false;
        keyboardTooltipSuppressed_ = false;
    }
    if (!keyboardSelection_) {
        const QPoint localPointer = mapFromGlobal(pointerGlobalPosition_);
        const bool pointerVisible = !isVisible() || visibleRegion().contains(localPointer);
        hoveredSegment_ = pointerInside_ && pointerVisible
            ? hoveredSegmentAt(localPointer) : Segment::None;
    }
    const QPoint keyboardAnchor = chartRect().center().toPoint();
    if (keyboardSelection_ && (!isVisible() || !visibleRegion().contains(keyboardAnchor))) {
        keyboardTooltipSuppressed_ = true;
    }
    if (hoveredSegment_ != Segment::None && (!keyboardSelection_ || !keyboardTooltipSuppressed_)) {
        const QString description = tooltipFor(hoveredSegment_);
        if (hoveredSegment_ != previousHoveredSegment || !QToolTip::isVisible()
            || QToolTip::text() != description) {
            const QPoint tipPosition = keyboardSelection_
                ? mapToGlobal(keyboardAnchor)
                : pointerGlobalPosition_;
            QToolTip::showText(tipPosition, description, keyboardSelection_ ? nullptr : this);
        }
    } else if (previousHoveredSegment != Segment::None) {
        hideTooltipIfOwned(previousTooltip);
    }
    updateTooltip();
    update();
}

QSize MemoryPieChart::sizeHint() const
{
    return {320, heightForWidth(320)};
}

QSize MemoryPieChart::minimumSizeHint() const
{
    return {280, heightForWidth(280)};
}

bool MemoryPieChart::hasHeightForWidth() const
{
    return true;
}

int MemoryPieChart::heightForWidth(int availableWidth) const
{
    return heightForWidth(availableWidth, availableHeight_);
}

int MemoryPieChart::heightForWidth(int availableWidth, int availableHeight) const
{
    const ChartLayout layout = chartLayout(availableWidth, -1, availableHeight);
    if (overviewMode_) {
        return static_cast<int>(std::ceil(layout.ring.bottom() + 8.0));
    }
    return static_cast<int>(std::ceil(layout.legend.caption.bottom()));
}

void MemoryPieChart::setOverviewMode(bool enabled)
{
    if (overviewMode_ == enabled) {
        return;
    }
    overviewMode_ = enabled;
    setCursor(enabled ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setMinimumHeight(heightForWidth(width()));
    updateGeometry();
    updateHoverFromPointer(true);
    updateTooltip();
    update();
}

QString MemoryPieChart::detailsText() const
{
    QStringList details{tooltipFor(Segment::None)};
    if (hasSnapshot_) {
        for (const Segment segment : {Segment::Available, Segment::Regular, Segment::Zram, Segment::ZramLogical}) {
            details.append(tooltipFor(segment));
        }
    }
    return details.join(QStringLiteral("\n\n"));
}

void MemoryPieChart::setAvailableHeight(int availableHeight)
{
    if (availableHeight_ == availableHeight) {
        return;
    }
    availableHeight_ = availableHeight;
    setMinimumHeight(heightForWidth(width()));
    updateGeometry();
    updateHoverFromPointer(true);
    update();
}

void MemoryPieChart::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::ApplicationFontChange) {
        setMinimumHeight(heightForWidth(width()));
        updateGeometry();
        updateHoverFromPointer();
    }
}

void MemoryPieChart::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    setMinimumHeight(heightForWidth(event->size().width()));
    updateHoverFromPointer();
}

void MemoryPieChart::moveEvent(QMoveEvent* event)
{
    QWidget::moveEvent(event);
    updateHoverFromPointer(true);
}

void MemoryPieChart::updateHoverFromPointer(bool checkVisibleRegion)
{
    if (keyboardSelection_) {
        keyboardTooltipSuppressed_ = true;
        hideTooltipIfOwned(tooltipFor(hoveredSegment_));
        return;
    }
    if (!pointerInside_) {
        return;
    }
    const QPoint localPointer = mapFromGlobal(pointerGlobalPosition_);
    const Segment segment = checkVisibleRegion && isVisible()
        && !visibleRegion().contains(localPointer) ? Segment::None : hoveredSegmentAt(localPointer);
    if (segment == hoveredSegment_) {
        return;
    }
    const QString previousTooltip = hoveredSegment_ != Segment::None
        ? tooltipFor(hoveredSegment_) : QString();
    hoveredSegment_ = segment;
    if (segment == Segment::None) {
        hideTooltipIfOwned(previousTooltip);
    } else {
        QToolTip::showText(pointerGlobalPosition_, tooltipFor(segment), this);
    }
    updateTooltip();
    update();
}

void MemoryPieChart::hideEvent(QHideEvent* event)
{
    const QString ownedTooltip = hoveredSegment_ != Segment::None
        ? tooltipFor(hoveredSegment_) : QString();
    QWidget::hideEvent(event);
    pointerInside_ = false;
    keyboardSelection_ = false;
    keyboardTooltipSuppressed_ = false;
    hoveredSegment_ = Segment::None;
    hideTooltipIfOwned(ownedTooltip);
    updateTooltip();
    update();
}

void MemoryPieChart::focusInEvent(QFocusEvent* event)
{
    QWidget::focusInEvent(event);
    updateTooltip();
    update();
}

void MemoryPieChart::focusOutEvent(QFocusEvent* event)
{
    QWidget::focusOutEvent(event);
    if (keyboardSelection_) {
        const QString previousDescription = tooltipFor(hoveredSegment_);
        keyboardSelection_ = false;
        keyboardTooltipSuppressed_ = false;
        const QPoint localPointer = mapFromGlobal(pointerGlobalPosition_);
        const bool pointerVisible = !isVisible() || visibleRegion().contains(localPointer);
        hoveredSegment_ = pointerInside_ && pointerVisible
            ? hoveredSegmentAt(localPointer) : Segment::None;
        if (hoveredSegment_ == Segment::None) {
            hideTooltipIfOwned(previousDescription);
        } else {
            const QString description = tooltipFor(hoveredSegment_);
            QToolTip::showText(pointerGlobalPosition_, description, this);
        }
    }
    updateTooltip();
    update();
}

void MemoryPieChart::keyPressEvent(QKeyEvent* event)
{
    if (overviewMode_ && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter
                          || event->key() == Qt::Key_Space)) {
        event->accept();
        emit detailsRequested();
        return;
    }
    if (!hasSnapshot_) {
        QWidget::keyPressEvent(event);
        return;
    }

    static constexpr Segment segments[]{Segment::Available, Segment::Regular,
                                        Segment::Zram, Segment::ZramLogical};
    int selected = keyboardSelection_ ? static_cast<int>(hoveredSegment_) - 1 : -1;
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Up:
        selected = selected < 0 ? 0 : std::max(0, selected - 1);
        break;
    case Qt::Key_Right:
    case Qt::Key_Down:
        selected = selected < 0 ? 0 : std::min(3, selected + 1);
        break;
    case Qt::Key_Home:
        selected = 0;
        break;
    case Qt::Key_End:
        selected = 3;
        break;
    default:
        QWidget::keyPressEvent(event);
        return;
    }

    const QString previousDescription = tooltipFor(hoveredSegment_);
    keyboardSelection_ = true;
    hoveredSegment_ = segments[selected];
    const QString description = tooltipFor(hoveredSegment_);
    const QPoint anchor = chartRect().center().toPoint();
    keyboardTooltipSuppressed_ = !isVisible() || !visibleRegion().contains(anchor);
    if (!keyboardTooltipSuppressed_) {
        if (QToolTip::isVisible() && QToolTip::text() == description) {
            QToolTip::showText(mapToGlobal(anchor), description, this);
        }
        QToolTip::showText(mapToGlobal(anchor), description);
    } else {
        hideTooltipIfOwned(previousDescription);
    }
    updateTooltip();
    update();
    event->accept();
}

QRectF MemoryPieChart::chartRect() const
{
    return chartLayout(width(), height()).ring;
}

QRectF MemoryPieChart::centerRect() const
{
    const QRectF bounds = chartRect();
    return bounds.adjusted(bounds.width() * kLogicalRingInnerInset,
                           bounds.height() * kLogicalRingInnerInset,
                           -bounds.width() * kLogicalRingInnerInset,
                           -bounds.height() * kLogicalRingInnerInset);
}

MemoryPieChart::CenterTextLayout MemoryPieChart::centerTextLayout() const
{
    const double usedPercent = totalBytes_ == 0 ? 0.0
        : static_cast<double>(usedBytes_) * 100.0 / static_cast<double>(totalBytes_);
    CenterTextLayout layout;
    layout.value = QStringLiteral("%1%").arg(QString::number(usedPercent, 'f', 1));
    layout.valueFont = font();
    layout.valueFont.setPointSizeF(std::max(11.0, layout.valueFont.pointSizeF() + 6.0));
    layout.valueFont.setWeight(QFont::DemiBold);
    layout.labelFont = font();
    layout.labelFont.setPointSizeF(std::max(8.0, layout.labelFont.pointSizeF() - 1.0));

    const QRectF available = centerRect().adjusted(2.0, 2.0, -2.0, -2.0);
    constexpr qreal labelGap = 6.0;
    const auto fits = [&]() {
        const QFontMetrics valueMetrics(layout.valueFont);
        const QFontMetrics labelMetrics(layout.labelFont);
        return valueMetrics.horizontalAdvance(layout.value) <= available.width()
            && labelMetrics.horizontalAdvance(QStringLiteral("物理已用")) <= available.width()
            && valueMetrics.height() + labelMetrics.height() + labelGap <= available.height();
    };
    while (!fits() && layout.valueFont.pointSizeF() > 8.0) {
        layout.valueFont.setPointSizeF(std::max(8.0, layout.valueFont.pointSizeF() - 1.0));
    }
    while (!fits() && layout.labelFont.pointSizeF() > 7.0) {
        layout.labelFont.setPointSizeF(std::max(7.0, layout.labelFont.pointSizeF() - 1.0));
    }

    const QFontMetrics valueMetrics(layout.valueFont);
    const QFontMetrics labelMetrics(layout.labelFont);
    const qreal contentHeight = valueMetrics.height() + labelMetrics.height() + labelGap;
    const qreal textTop = centerRect().center().y() - contentHeight / 2.0;
    layout.valueRect = QRectF(available.left(), textTop, available.width(), valueMetrics.height());
    layout.labelRect = QRectF(available.left(), textTop + valueMetrics.height() + labelGap,
                              available.width(), labelMetrics.height());
    return layout;
}

QFont MemoryPieChart::legendFont() const
{
    QFont result = font();
    result.setPointSizeF(std::max(8.0, result.pointSizeF() - 2.0));
    return result;
}

QRectF MemoryPieChart::legendRect() const
{
    return chartLayout(width(), height()).legend.bounds;
}

QRectF MemoryPieChart::legendItemRect(int index) const
{
    return chartLayout(width(), height()).legend.items.at(static_cast<std::size_t>(index));
}

qreal MemoryPieChart::captionHeight() const
{
    return chartLayout(width(), height()).legend.caption.height() + kCaptionSpacing;
}

MemoryPieChart::ChartLayout MemoryPieChart::chartLayout(int availableWidth, int renderedHeight) const
{
    return chartLayout(availableWidth, renderedHeight, availableHeight_);
}

MemoryPieChart::ChartLayout MemoryPieChart::chartLayout(int availableWidth, int renderedHeight, int availableHeight) const
{
    ChartLayout layout;
    if (overviewMode_) {
        const qreal heightBudget = availableHeight < 0 ? kMaximumChartDiameter : availableHeight - 16.0;
        const qreal diameter = std::clamp(std::min(availableWidth - 16.0, heightBudget),
                                          180.0, kMaximumChartDiameter);
        const qreal top = renderedHeight < 0 ? 8.0 : (renderedHeight - diameter) / 2.0;
        layout.ring = QRectF((availableWidth - diameter) / 2.0, top, diameter, diameter);
        return layout;
    }
    layout.legend = legendLayout(availableWidth);
    const qreal legendHeight = layout.legend.caption.bottom() + kLegendSpacing;
    const qreal diameterBudget = availableHeight < 0 ? kMaximumChartDiameter
        : availableHeight - legendHeight;
    const qreal stackedDiameter = std::clamp(std::min(availableWidth - 12.0, diameterBudget),
                                             kMinimumChartDiameter, kMaximumChartDiameter);
    layout.ring = QRectF((availableWidth - stackedDiameter) / 2.0, 0.0, stackedDiameter, stackedDiameter);
    QPointF legendOffset(0.0, stackedDiameter + kLegendSpacing);
    if (availableHeight >= 0 && stackedDiameter < kMaximumChartDiameter) {
        LegendLayout column = legendLayout(availableWidth - static_cast<int>(kMinimumChartDiameter + kLegendSpacing), true);
        const qreal captionHeight = layout.legend.caption.height();
        const qreal sideDiameter = std::min({kMaximumChartDiameter,
            availableWidth - column.bounds.width() - kLegendSpacing,
            std::max(kMinimumChartDiameter, availableHeight - captionHeight - kCaptionSpacing)});
        const qreal sideHeight = std::max(sideDiameter, column.bounds.height())
            + kCaptionSpacing + captionHeight;
        if (column.bounds.width() >= column.minimumColumnWidth
            && sideDiameter >= stackedDiameter && sideHeight < stackedDiameter + legendHeight) {
            const qreal rowHeight = std::max(sideDiameter, column.bounds.height());
            const qreal rowWidth = sideDiameter + kLegendSpacing + column.bounds.width();
            const qreal rowLeft = (availableWidth - rowWidth) / 2.0;
            layout.ring = QRectF(rowLeft, (rowHeight - sideDiameter) / 2.0, sideDiameter, sideDiameter);
            legendOffset = QPointF(layout.ring.right() + kLegendSpacing - column.bounds.left(),
                                    (rowHeight - column.bounds.height()) / 2.0);
            layout.legend = column;
            layout.legend.caption = QRectF(-legendOffset.x(), rowHeight + kCaptionSpacing - legendOffset.y(),
                                            availableWidth, captionHeight);
        }
    }
    if (renderedHeight >= 0) {
        const qreal naturalHeight = layout.legend.caption.translated(legendOffset).bottom();
        const qreal top = (renderedHeight - naturalHeight) / 2.0;
        layout.ring.translate(0.0, top);
        legendOffset.ry() += top;
    }
    layout.legend.bounds.translate(legendOffset);
    layout.legend.caption.translate(legendOffset);
    for (QRectF& bounds : layout.legend.items) {
        bounds.translate(legendOffset);
    }
    for (QRectF& bounds : layout.legend.names) {
        bounds.translate(legendOffset);
    }
    for (QRectF& bounds : layout.legend.amounts) {
        bounds.translate(legendOffset);
    }
    return layout;
}

MemoryPieChart::LegendLayout MemoryPieChart::legendLayout(int availableWidth, bool singleColumn) const
{
    LegendLayout layout;
    QFont nameFont = legendFont();
    nameFont.setWeight(QFont::DemiBold);
    const QFontMetrics nameMetrics(nameFont);
    const QFontMetrics amountMetrics(legendFont());
    int idealItemWidth = 0;
    for (int row = 0; row < 4; ++row) {
        const QRect textBounds(0, 0, 10000, 10000);
        idealItemWidth = std::max({idealItemWidth,
            nameMetrics.horizontalAdvance(legendNameText(row)) + 13,
            amountMetrics.horizontalAdvance(legendAmountText(row)) + 13,
            nameMetrics.boundingRect(textBounds, Qt::TextWordWrap, legendNameText(row)).width() + 14,
            amountMetrics.boundingRect(textBounds, Qt::TextWordWrap, legendAmountText(row)).width() + 14});
    }
    layout.minimumColumnWidth = idealItemWidth;
    const int legendWidth = singleColumn ? std::min(idealItemWidth, std::max(1, availableWidth))
        : std::min(std::max(280, 2 * idealItemWidth + 12), std::max(1, availableWidth - 12));
    const int columns = !singleColumn && (legendWidth - 12) / 2 >= idealItemWidth ? 2 : 1;
    const int itemWidth = (legendWidth - (columns - 1) * 12) / columns;
    const int textWidth = std::max(1, itemWidth - 13);
    const int legendLeft = (availableWidth - legendWidth) / 2;
    int rowTop = 0;
    for (int first = 0; first < 4; first += columns) {
        int rowHeight = 0;
        for (int column = 0; column < columns; ++column) {
            const int index = first + column;
            const auto itemIndex = static_cast<std::size_t>(index);
            const int itemLeft = legendLeft + column * (itemWidth + 12);
            const QRect textBounds(0, 0, textWidth, 10000);
            const int nameHeight = nameMetrics.boundingRect(textBounds, Qt::TextWordWrap,
                                                             legendNameText(index)).height();
            const int amountHeight = amountMetrics.boundingRect(textBounds, Qt::TextWordWrap,
                                                                 legendAmountText(index)).height();
            layout.names[itemIndex] = QRectF(itemLeft + 13, rowTop, textWidth, nameHeight);
            layout.amounts[itemIndex] = QRectF(itemLeft + 13, rowTop + nameHeight + 1, textWidth, amountHeight);
            rowHeight = std::max(rowHeight, nameHeight + 1 + amountHeight + 1);
        }
        for (int column = 0; column < columns; ++column) {
            layout.items[static_cast<std::size_t>(first + column)] = QRectF(
                legendLeft + column * (itemWidth + 12), rowTop, itemWidth, rowHeight);
        }
        rowTop += rowHeight + 4;
    }
    layout.bounds = QRectF(legendLeft, 0, legendWidth, rowTop - 4);
    const int captionWidth = std::max(1, availableWidth);
    const int textHeight = amountMetrics.boundingRect(QRect(0, 0, captionWidth, 10000),
                                                       Qt::TextWordWrap, captionDisplayText(captionWidth)).height();
    layout.caption = QRectF(0, layout.bounds.bottom() + kCaptionSpacing, captionWidth, textHeight);
    return layout;
}

QString MemoryPieChart::captionText() const
{
    if (!hasSnapshot_) {
        return samplingAttempted_ ? QStringLiteral("物理内存统计不可读")
                                  : QStringLiteral("等待有效的物理内存采样");
    }
    if (!zramStatisticsComplete_) {
        return QStringLiteral("zram 统计不完整 · 无法单独分摊");
    }
    if (zramCapacityBytes_ == 0) {
        return QStringLiteral("外圈 RAM · zram 容量未启用或不可读");
    }
    return QStringLiteral("外圈 RAM · 内圈 zram 逻辑使用率");
}

QString MemoryPieChart::captionDisplayText(int availableWidth) const
{
    QString text = captionText();
    if (text.contains(QStringLiteral(" · "))
        && QFontMetrics(legendFont()).horizontalAdvance(text) > std::max(1, availableWidth)) {
        text.replace(QStringLiteral(" · "), QStringLiteral("\n"));
    }
    return text;
}

QString MemoryPieChart::legendNameText(int row) const
{
    const QString names[]{
        QStringLiteral("估算可用"), zramStatisticsComplete_ ? QStringLiteral("其他已用") : QStringLiteral("物理已用"),
        QStringLiteral("zram 实际"), QStringLiteral("zram 逻辑")};
    return names[row];
}

QString MemoryPieChart::legendAmountText(int row) const
{
    if (!hasSnapshot_) {
        return QStringLiteral("--");
    }
    if (!zramStatisticsComplete_ && row >= 2) {
        return QStringLiteral("统计不完整");
    }
    if (row == 2 && zramValueClamped_) {
        return QStringLiteral("%1 · 图形封顶").arg(formatBytes(zramReportedBytes_));
    }
    if (row == 3) {
        const QString amount = formatBytes(zramLogicalBytes_);
        return zramCapacityBytes_ > 0
            ? QStringLiteral("%1 · %2").arg(amount, zramLogicalPercentText())
            : QStringLiteral("%1 · 容量不可用").arg(amount);
    }
    const std::uint64_t values[] = {availableBytes_, regularBytes_, zramRamBytes_, zramLogicalBytes_};
    return QStringLiteral("%1 · %2").arg(formatBytes(values[row]), formatPercent(values[row], totalBytes_));
}

QString MemoryPieChart::zramLogicalPercentText() const
{
    QString result = formatPercent(zramLogicalBytes_, zramCapacityBytes_);
    if (zramCapacityBytes_ > 0 && zramLogicalBytes_ > zramCapacityBytes_) {
        result += QStringLiteral(" · 图形封顶");
    }
    return result;
}

QColor MemoryPieChart::segmentColor(Segment segment) const
{
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    switch (segment) {
    case Segment::Available:
        return dark ? QColor(QStringLiteral("#576574")) : QColor(QStringLiteral("#8b98a5"));
    case Segment::Regular:
        return dark ? QColor(QStringLiteral("#46a6bd")) : QColor(QStringLiteral("#2786a1"));
    case Segment::Zram:
        return dark ? QColor(QStringLiteral("#e6a84a")) : QColor(QStringLiteral("#c47a12"));
    case Segment::ZramLogical:
        return dark ? QColor(QStringLiteral("#b58ac7")) : QColor(QStringLiteral("#8757a1"));
    case Segment::None:
        break;
    }
    return palette().color(QPalette::WindowText);
}

QString MemoryPieChart::segmentName(Segment segment) const
{
    switch (segment) {
    case Segment::Available: return QStringLiteral("估算可用内存");
    case Segment::Regular: return zramStatisticsComplete_ ? QStringLiteral("其他已用内存")
                                                         : QStringLiteral("物理已用（包含 zram）");
    case Segment::Zram: return QStringLiteral("zram 实际 RAM");
    case Segment::ZramLogical: return QStringLiteral("zram 逻辑数据");
    case Segment::None: break;
    }
    return QString();
}

QString MemoryPieChart::tooltipFor(Segment segment) const
{
    if (!hasSnapshot_ || totalBytes_ == 0) {
        return captionText();
    }

    std::uint64_t bytes = 0;
    QString explanation;
    const QString capacityText = zramCapacityBytes_ > 0 ? formatBytes(zramCapacityBytes_)
                                                       : QStringLiteral("未启用或容量不可读");
    switch (segment) {
    case Segment::Available:
        bytes = availableBytes_;
        explanation = QStringLiteral("MemAvailable：内核估算无需交换即可供新应用使用的物理内存，包含部分可回收缓存。zram 的 RAM 分配已经反映在该值中；它不是分配成功或不会 OOM 的保证。");
        break;
    case Segment::Regular:
        bytes = regularBytes_;
        explanation = zramStatisticsComplete_
            ? QStringLiteral("物理已用量中扣除 zram 实际 RAM 后的其他部分；zram 实际 RAM 仍包含在整体物理已用中。")
            : QStringLiteral("zram 统计未完整读到，无法单独分摊；此块包含 zram 在内的全部物理已用量。");
        break;
    case Segment::Zram:
        if (!zramStatisticsComplete_) {
            return QStringLiteral("zram 实际 RAM：统计不完整，未单独绘制。已读设备占用 %1；不能当作全部设备的实际值。")
                .arg(formatBytes(zramReportedBytes_));
        }
        bytes = zramRamBytes_;
        explanation = QStringLiteral("zram 实际 RAM；它已经包含在 MemTotal 的物理已用量中，本图将其从普通物理已用中单独标出，不会重复相加。逻辑数据为 %1。")
            .arg(formatBytes(zramLogicalBytes_));
        break;
    case Segment::ZramLogical:
        if (!zramStatisticsComplete_) {
            return QStringLiteral("zram 逻辑数据：统计不完整，无法计算完整的逻辑使用率。");
        }
        bytes = zramLogicalBytes_;
        return QStringLiteral("zram 逻辑数据（内圈）\n%1 / %2（%3）\n压缩前的数据量 / zram 设备逻辑容量。与外圈分别计算，不作为额外物理 RAM；实际 RAM 为 %4。交换槽位的余量另见交换区指标。")
            .arg(formatBytes(bytes), capacityText,
                 zramLogicalPercentText(), formatBytes(zramReportedBytes_));
    case Segment::None:
        if (!zramStatisticsComplete_) {
            return QStringLiteral("物理已用 %1 / %2（%3）\nzram 统计不完整，无法单独分摊。外圈显示估算可用和包含 zram 的物理已用，内圈未绘制。")
                .arg(formatBytes(usedBytes_), formatBytes(totalBytes_), formatPercent(usedBytes_, totalBytes_));
        }
        return QStringLiteral("物理已用 %1 / %2（%3）\n外圈：估算可用、其他已用和 zram 实际 RAM，相加等于物理总量。\n内圈：zram 逻辑数据 %4 / %5（%6），不与物理容量相加。\n估算可用不保证后续分配成功，需结合交换区余量和 PSI 判断压力。")
            .arg(formatBytes(usedBytes_), formatBytes(totalBytes_),
                 formatPercent(usedBytes_, totalBytes_), formatBytes(zramLogicalBytes_),
                 capacityText, zramLogicalPercentText());
    }

    QString result = QStringLiteral("%1\n%2 / %3 (%4)\n%5")
        .arg(segmentName(segment), formatBytes(bytes), formatBytes(totalBytes_),
             formatPercent(bytes, totalBytes_), explanation);
    if (segment == Segment::Zram && zramValueClamped_) {
        result += QStringLiteral("\n设备采样实际值 %1 超出本次物理已用估算；读数并非同一时刻，图形按已用量封顶。")
                      .arg(formatBytes(zramReportedBytes_));
    }
    return result;
}

void MemoryPieChart::hideTooltipIfOwned(const QString& description) const
{
    if (!description.isEmpty() && QToolTip::isVisible() && QToolTip::text() == description) {
        QToolTip::hideText();
    }
}

MemoryPieChart::Segment MemoryPieChart::segmentAt(const QPointF& point) const
{
    const QRectF bounds = chartRect();
    const QPointF center = bounds.center();
    const qreal outerRadius = bounds.width() / 2.0;
    const qreal dx = point.x() - center.x();
    const qreal dy = point.y() - center.y();
    const qreal distance = std::hypot(dx, dy);
    if (distance > outerRadius || totalBytes_ == 0) {
        return Segment::None;
    }
    if (zramCapacityBytes_ > 0
        && distance >= outerRadius * kLogicalRingInnerRadius
        && distance <= outerRadius * kLogicalRingOuterRadius) {
        const double ratio = static_cast<double>(std::min(zramLogicalBytes_, zramCapacityBytes_))
            / static_cast<double>(zramCapacityBytes_);
        if (ratio <= 0.0) {
            return Segment::None;
        }
        double angle = std::atan2(dy, dx) * 180.0 / 3.14159265358979323846;
        angle = std::fmod(angle + 90.0 + 360.0, 360.0);
        return angle <= ratio * 360.0 ? Segment::ZramLogical : Segment::None;
    }
    if (distance < outerRadius * kPhysicalRingInnerRadius) {
        return Segment::None;
    }

    double angle = std::atan2(dy, dx) * 180.0 / 3.14159265358979323846;
    if (angle < 0.0) {
        angle += 360.0;
    }
    const double availableAngle = static_cast<double>(availableBytes_) * 360.0 / static_cast<double>(totalBytes_);
    const double regularAngle = static_cast<double>(regularBytes_) * 360.0 / static_cast<double>(totalBytes_);
    if (angle < availableAngle) {
        return Segment::Available;
    }
    if (angle < availableAngle + regularAngle) {
        return Segment::Regular;
    }
    return Segment::Zram;
}

MemoryPieChart::Segment MemoryPieChart::hoveredSegmentAt(const QPointF& point) const
{
    if (!hasSnapshot_) {
        return Segment::None;
    }
    Segment segment = segmentAt(point);
    if (overviewMode_) {
        return segment;
    }
    const Segment legendSegments[] = {
        Segment::Available, Segment::Regular, Segment::Zram, Segment::ZramLogical};
    for (int row = 0; row < 4; ++row) {
        if (legendItemRect(row).contains(point)) {
            return legendSegments[row];
        }
    }
    return segment;
}

void MemoryPieChart::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event)
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);

    const QColor textColor = palette().color(QPalette::WindowText);
    const QColor mutedColor = palette().color(QPalette::PlaceholderText);
    const QRectF bounds = chartRect();
    if (hasSnapshot_ && totalBytes_ > 0) {
        const Segment segments[] = {
            Segment::Available, Segment::Regular, Segment::Zram};
        const std::uint64_t values[] = {
            availableBytes_, regularBytes_, zramRamBytes_};
        std::size_t lastNonzero = 0;
        for (std::size_t index = 0; index < 3; ++index) {
            if (values[index] > 0) {
                lastNonzero = index;
            }
        }
        int startAngle = 0;
        int drawnAngle = 0;
        for (std::size_t index = 0; index < 3; ++index) {
            if (values[index] == 0) {
                continue;
            }
            const int spanAngle = index == lastNonzero
                ? 360 * 16 - drawnAngle
                : static_cast<int>(std::llround(static_cast<double>(values[index]) * 360.0 * 16.0
                                                 / static_cast<double>(totalBytes_)));
            const QColor base = segmentColor(segments[index]);
            const QColor fill = hoveredSegment_ == segments[index] ? base.lighter(118) : base;
            painter.setPen(Qt::NoPen);
            painter.setBrush(fill);
            painter.drawPie(bounds, startAngle, -spanAngle);
            startAngle -= spanAngle;
            drawnAngle += spanAngle;
        }

        painter.setPen(Qt::NoPen);
        painter.setBrush(palette().color(QPalette::Window));
        painter.drawEllipse(bounds.adjusted(bounds.width() * kPhysicalRingInnerInset,
                                            bounds.height() * kPhysicalRingInnerInset,
                                            -bounds.width() * kPhysicalRingInnerInset,
                                            -bounds.height() * kPhysicalRingInnerInset));
        if (zramCapacityBytes_ > 0) {
            const QRectF innerRing = bounds.adjusted(bounds.width() * kLogicalRingOuterInset,
                                                     bounds.height() * kLogicalRingOuterInset,
                                                     -bounds.width() * kLogicalRingOuterInset,
                                                     -bounds.height() * kLogicalRingOuterInset);
            QColor trackColor = palette().color(QPalette::Mid);
            trackColor.setAlpha(90);
            painter.setBrush(trackColor);
            painter.drawEllipse(innerRing);
            const double ratio = static_cast<double>(std::min(zramLogicalBytes_, zramCapacityBytes_))
                / static_cast<double>(zramCapacityBytes_);
            const QColor logicalColor = segmentColor(Segment::ZramLogical);
            painter.setBrush(hoveredSegment_ == Segment::ZramLogical ? logicalColor.lighter(118) : logicalColor);
            painter.drawPie(innerRing, 90 * 16, -static_cast<int>(std::llround(ratio * 360.0 * 16.0)));
        }
        painter.setBrush(palette().color(QPalette::Window));
        painter.drawEllipse(centerRect());

        const CenterTextLayout textLayout = centerTextLayout();
        painter.setFont(textLayout.valueFont);
        painter.setPen(textColor);
        painter.drawText(textLayout.valueRect, Qt::AlignCenter, textLayout.value);
        painter.setFont(textLayout.labelFont);
        painter.setPen(mutedColor);
        painter.drawText(textLayout.labelRect, Qt::AlignCenter, QStringLiteral("物理已用"));
    } else {
        painter.setPen(QPen(palette().color(QPalette::Mid), 8.0, Qt::SolidLine, Qt::RoundCap));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(bounds.adjusted(5, 5, -5, -5));
        painter.setPen(mutedColor);
        painter.drawText(bounds, Qt::AlignCenter, samplingAttempted_ ? QStringLiteral("采样不可读")
                                                                   : QStringLiteral("等待采样"));
    }

    const Segment legendSegments[] = {
        Segment::Available, Segment::Regular, Segment::Zram, Segment::ZramLogical};
    const LegendLayout layout = chartLayout(width(), height()).legend;
    for (int row = 0; !overviewMode_ && row < 4; ++row) {
        const Segment segment = legendSegments[row];
        const auto itemIndex = static_cast<std::size_t>(row);
        const QRectF itemRect = layout.items[itemIndex];
        const bool hovered = hoveredSegment_ == segment;
        constexpr qreal markerSize = 7.0;
        QFont nameFont = legendFont();
        nameFont.setWeight(hovered ? QFont::DemiBold : QFont::Normal);
        const QFontMetrics nameMetrics(nameFont);
        const qreal lineHeight = nameMetrics.height();
        painter.setPen(Qt::NoPen);
        painter.setBrush(segmentColor(segment));
        painter.drawRoundedRect(QRectF(itemRect.left(), itemRect.top() + (lineHeight - markerSize) / 2.0,
                                      markerSize, markerSize), 1.5, 1.5);
        painter.setFont(nameFont);
        painter.setPen(textColor);
        painter.drawText(layout.names[itemIndex],
                         Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, legendNameText(row));

        const QFont amountFont = legendFont();
        painter.setFont(amountFont);
        painter.setPen(mutedColor);
        painter.drawText(layout.amounts[itemIndex],
                         Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, legendAmountText(row));
        if (keyboardSelection_ && hoveredSegment_ == segment) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(segmentColor(segment), 1.2));
            painter.drawRoundedRect(itemRect.adjusted(1.0, 1.0, -1.0, -1.0), 2.0, 2.0);
        }
    }
    if (!overviewMode_) {
        painter.setFont(legendFont());
        painter.setPen(mutedColor);
        painter.drawText(layout.caption, Qt::AlignCenter | Qt::TextWordWrap,
                         captionDisplayText(width()));
    }
    if (hasFocus()) {
        QStyleOptionFocusRect option;
        option.initFrom(this);
        option.rect = rect().adjusted(2, 2, -2, -2);
        option.backgroundColor = palette().color(QPalette::Base);
        style()->drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, this);
    }
}

void MemoryPieChart::mouseReleaseEvent(QMouseEvent* event)
{
    if (overviewMode_ && event->button() == Qt::LeftButton && chartRect().contains(event->position())) {
        event->accept();
        emit detailsRequested();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void MemoryPieChart::mouseMoveEvent(QMouseEvent* event)
{
    const bool wasKeyboardSelection = keyboardSelection_;
    keyboardSelection_ = false;
    keyboardTooltipSuppressed_ = false;
    const Segment previousHoveredSegment = hoveredSegment_;
    pointerInside_ = true;
    pointerGlobalPosition_ = event->globalPosition().toPoint();
    const Segment segment = hoveredSegmentAt(mapFromGlobal(pointerGlobalPosition_));
    if (segment != hoveredSegment_) {
        hoveredSegment_ = segment;
        if (segment == Segment::None) {
            hideTooltipIfOwned(tooltipFor(previousHoveredSegment));
        } else {
            QToolTip::showText(event->globalPosition().toPoint(), tooltipFor(segment), this);
        }
        update();
        updateTooltip();
    } else if (segment != Segment::None) {
        const QString description = tooltipFor(segment);
        if (wasKeyboardSelection || !QToolTip::isVisible() || QToolTip::text() != description) {
            QToolTip::showText(event->globalPosition().toPoint(), description, this);
        }
    }
    if (wasKeyboardSelection) {
        updateTooltip();
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void MemoryPieChart::leaveEvent(QEvent* event)
{
    const Segment previousHoveredSegment = hoveredSegment_;
    pointerInside_ = false;
    if (keyboardSelection_ && hasFocus()) {
        QWidget::leaveEvent(event);
        return;
    }
    hoveredSegment_ = Segment::None;
    hideTooltipIfOwned(tooltipFor(previousHoveredSegment));
    updateTooltip();
    update();
    QWidget::leaveEvent(event);
}

void MemoryPieChart::updateTooltip()
{
    QString description;
    if (hoveredSegment_ != Segment::None) {
        description = tooltipFor(hoveredSegment_);
    } else if (hasSnapshot_) {
        description = tooltipFor(Segment::None);
    } else {
        description = captionText();
    }
    if (overviewMode_) {
        description += QStringLiteral("\n点击环图或按 Enter / 空格查看完整内存详情。");
    }
    setToolTip(description);
    if (hasSnapshot_ && (hasFocus() || keyboardSelection_)) {
        description += QStringLiteral("\n使用方向键浏览分区，Home 和 End 跳至首项或末项。");
    }
    setAccessibleDescription(description);
}

} // namespace memonitor
