#pragma once

#include "memory_sampler.h"

#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QVector>
#include <QWidget>

#include <array>

class GuiSmokeTest;
class QFocusEvent;
class QHideEvent;
class QKeyEvent;
class QEvent;
class QMoveEvent;
class QResizeEvent;

namespace memonitor {

class MemoryHistoryChart final : public QWidget {
public:
    explicit MemoryHistoryChart(QWidget* parent = nullptr);

    void appendSnapshot(const MemorySnapshot& snapshot, int intervalMs);
    void setPaused(bool paused);

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;
    [[nodiscard]] bool hasHeightForWidth() const override;
    [[nodiscard]] int heightForWidth(int availableWidth) const override;

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    friend class ::GuiSmokeTest;

    struct Sample {
        QDateTime timestamp;
        std::uint64_t memoryUsed = 0;
        std::uint64_t memoryTotal = 0;
        std::uint64_t swapUsed = 0;
        std::uint64_t swapTotal = 0;
        std::uint64_t tmpUsed = 0;
        std::uint64_t tmpTotal = 0;
        int intervalMs = 1500;
        bool memoryValid = false;
        bool swapValid = false;
        bool tmpValid = false;
        bool swapDisabled = false;
        bool tmpReadable = false;
        bool tmpNonTmpfs = false;
        bool startsSegment = false;
    };

    struct SummarySeries {
        QString title;
        QString value;
        QString detail;
        QRectF titleBounds;
        QRectF valueBounds;
        QRectF detailBounds;
    };

    struct SummaryLayout {
        std::array<SummarySeries, 3> series;
        qreal height = 0.0;
    };

    struct TimeAxisLabel {
        QString text;
        QRectF bounds;
    };

    [[nodiscard]] SummaryLayout summaryLayout(int availableWidth) const;
    [[nodiscard]] std::array<TimeAxisLabel, 3> timeAxisLabels() const;
    [[nodiscard]] int minimumHeightForWidth(int availableWidth) const;
    [[nodiscard]] QRectF plotRect() const;
    [[nodiscard]] qreal axisLabelWidth() const;
    [[nodiscard]] qreal headerHeight() const;
    [[nodiscard]] qreal footerHeight() const;
    [[nodiscard]] qint64 visibleDurationMs() const;
    [[nodiscard]] qsizetype sampleAt(const QPointF& position) const;
    [[nodiscard]] QString sampleDescription(const Sample& sample) const;
    void bindAncestorFilters();
    void updateHoverFromPointer(bool checkVisibleRegion = true);
    void hideTooltipIfOwned(const QString& description) const;
    void updateAccessibleDescription();

    QVector<Sample> samples_;
    qsizetype hoveredSample_ = -1;
    QPoint pointerGlobalPosition_;
    bool paused_ = false;
    bool breakBeforeNext_ = false;
    bool keyboardSelection_ = false;
    bool keyboardTooltipSuppressed_ = false;
    bool pointerInside_ = false;
    QVector<QPointer<QWidget>> ancestorWidgets_;
};

} // namespace memonitor
