#pragma once

#include <QColor>
#include <QFont>
#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QVector>
#include <QWidget>

#include <array>
#include <cstdint>

class GuiSmokeTest;
class QFocusEvent;
class QHideEvent;
class QKeyEvent;
class QMoveEvent;
class QResizeEvent;

namespace memonitor {

class MemoryPieChart final : public QWidget {
    Q_OBJECT

public:
    explicit MemoryPieChart(QWidget* parent = nullptr);

    void setMemory(std::uint64_t totalBytes,
                   std::uint64_t availableBytes,
                   std::uint64_t zramBytes,
                   std::uint64_t zramLogicalBytes,
                   std::uint64_t zramCapacityBytes,
                   bool zramStatisticsComplete = true);
    void setAvailableHeight(int availableHeight);
    void setOverviewMode(bool enabled);
    [[nodiscard]] QString detailsText() const;

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;
    [[nodiscard]] bool hasHeightForWidth() const override;
    [[nodiscard]] int heightForWidth(int availableWidth) const override;
    [[nodiscard]] int heightForWidth(int availableWidth, int availableHeight) const;

signals:
    void detailsRequested();

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    friend class ::GuiSmokeTest;

    static constexpr qreal kLegendSpacing = 8.0;
    static constexpr qreal kCaptionSpacing = 4.0;

    enum class Segment {
        None,
        Available,
        Regular,
        Zram,
        ZramLogical
    };

    [[nodiscard]] QRectF chartRect() const;
    [[nodiscard]] QRectF centerRect() const;
    struct CenterTextLayout {
        QString value;
        QFont valueFont;
        QFont labelFont;
        QRectF valueRect;
        QRectF labelRect;
    };
    [[nodiscard]] CenterTextLayout centerTextLayout() const;
    struct LegendLayout {
        QRectF bounds;
        std::array<QRectF, 4> items;
        std::array<QRectF, 4> names;
        std::array<QRectF, 4> amounts;
        QRectF caption;
        int minimumColumnWidth = 0;
    };
    struct ChartLayout {
        QRectF ring;
        LegendLayout legend;
    };
    [[nodiscard]] ChartLayout chartLayout(int availableWidth, int renderedHeight = -1) const;
    [[nodiscard]] ChartLayout chartLayout(int availableWidth, int renderedHeight, int availableHeight) const;
    [[nodiscard]] LegendLayout legendLayout(int availableWidth, bool singleColumn = false) const;
    [[nodiscard]] QFont legendFont() const;
    [[nodiscard]] QRectF legendRect() const;
    [[nodiscard]] QRectF legendItemRect(int index) const;
    [[nodiscard]] qreal captionHeight() const;
    [[nodiscard]] QString captionText() const;
    [[nodiscard]] QString captionDisplayText(int availableWidth) const;
    [[nodiscard]] QString legendNameText(int row) const;
    [[nodiscard]] QString legendAmountText(int row) const;
    [[nodiscard]] QString zramLogicalPercentText() const;
    [[nodiscard]] Segment segmentAt(const QPointF& point) const;
    [[nodiscard]] Segment hoveredSegmentAt(const QPointF& point) const;
    [[nodiscard]] QColor segmentColor(Segment segment) const;
    [[nodiscard]] QString segmentName(Segment segment) const;
    [[nodiscard]] QString tooltipFor(Segment segment) const;
    void bindAncestorFilters();
    void updateHoverFromPointer(bool checkVisibleRegion = true);
    void hideTooltipIfOwned(const QString& description) const;
    void updateTooltip();

    std::uint64_t totalBytes_ = 0;
    std::uint64_t availableBytes_ = 0;
    std::uint64_t zramRamBytes_ = 0;
    std::uint64_t zramReportedBytes_ = 0;
    std::uint64_t zramLogicalBytes_ = 0;
    std::uint64_t zramCapacityBytes_ = 0;
    std::uint64_t regularBytes_ = 0;
    std::uint64_t usedBytes_ = 0;
    bool samplingAttempted_ = false;
    bool hasSnapshot_ = false;
    bool zramValueClamped_ = false;
    bool zramStatisticsComplete_ = true;
    bool pointerInside_ = false;
    bool keyboardSelection_ = false;
    bool keyboardTooltipSuppressed_ = false;
    bool overviewMode_ = false;
    int availableHeight_ = -1;
    QPoint pointerGlobalPosition_;
    Segment hoveredSegment_ = Segment::None;
    QVector<QPointer<QWidget>> ancestorWidgets_;
};

} // namespace memonitor
