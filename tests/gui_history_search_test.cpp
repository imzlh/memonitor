#include "gui_test_support.h"
#include "window_list_parser.h"

#include <QCursor>
#include <QEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPromise>
#include <QToolTip>

namespace {

class SamplingButtonPaintCounter final : public QObject {
public:
    int paintCount = 0;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Paint) {
            ++paintCount;
        }
        return QObject::eventFilter(watched, event);
    }
};

} // namespace

void GuiSmokeTest::historyTracksTimeFailuresAndPauses()
{
    memonitor::MemoryHistoryChart chart;
    chart.resize(640, 360);
    const auto swapDetailImage = [&chart]() {
        const QImage image = chart.grab().toImage();
        const qreal devicePixelRatio = image.devicePixelRatio();
        const QRectF logicalRect = chart.summaryLayout(chart.width()).series.at(1).detailBounds;
        const QRect scaledRect(qRound(logicalRect.left() * devicePixelRatio),
                               qRound(logicalRect.top() * devicePixelRatio),
                               qRound(logicalRect.width() * devicePixelRatio),
                               qRound(logicalRect.height() * devicePixelRatio));
        return image.copy(scaledRect.intersected(image.rect()));
    };
    auto snapshot = syntheticSnapshot(0);
    const QDateTime start = snapshot.timestamp;
    chart.appendSnapshot(snapshot, 1500);
    QCOMPARE(chart.samples_.size(), 1);
    QVERIFY(chart.samples_.constLast().memoryValid);
    QVERIFY(chart.samples_.constLast().swapValid);
    QVERIFY(chart.sampleDescription(chart.samples_.constLast()).contains(QStringLiteral("25.0%")));
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("暂停期间不连接曲线")));
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("自动采样正在运行")));
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("最新采样：")));
    QCOMPARE(chart.visibleDurationMs(), 60000);

    snapshot.memoryUsedBytes = 5 * kGiB;
    chart.appendSnapshot(snapshot, 1500);
    QCOMPARE(chart.samples_.size(), 1);
    QCOMPARE(chart.samples_.constLast().memoryUsed, 5 * kGiB);

    snapshot.timestamp = start.addMSecs(1500);
    snapshot.memoryInfoComplete = false;
    snapshot.swapInfoComplete = false;
    chart.appendSnapshot(snapshot, 1500);
    QVERIFY(!chart.samples_.constLast().memoryValid);
    QVERIFY(!chart.samples_.constLast().swapValid);
    QVERIFY(!chart.samples_.constLast().swapDisabled);
    QVERIFY(chart.sampleDescription(chart.samples_.constLast()).contains(QStringLiteral("不可读")));
    const QImage unreadableSwapDetail = swapDetailImage();

    snapshot.timestamp = start.addMSecs(3000);
    snapshot.memoryInfoComplete = true;
    snapshot.swapInfoComplete = true;
    snapshot.swapTotalBytes = 0;
    snapshot.swapUsedBytes = 0;
    chart.appendSnapshot(snapshot, 1500);
    QVERIFY(chart.samples_.constLast().memoryValid);
    QVERIFY(chart.samples_.constLast().swapDisabled);
    QVERIFY(!chart.samples_.constLast().swapValid);
    QVERIFY(chart.sampleDescription(chart.samples_.constLast()).contains(QStringLiteral("未启用")));
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("交换区未启用，因此不计算交换区使用率")));
    QVERIFY2(swapDetailImage() != unreadableSwapDetail,
             "A confirmed disabled swap needs its own detail instead of the unavailable-data explanation.");
    const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
    if (!screenshotRoot.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshotRoot));
        QVERIFY(chart.grab().save(QDir(screenshotRoot).filePath(QStringLiteral("history-disabled-swap.png"))));
    }

    chart.setPaused(true);
    QVERIFY(chart.paused_);
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("自动采样已暂停")));
    chart.setPaused(false);
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("自动采样正在运行")));
    snapshot.timestamp = start.addMSecs(3500);
    chart.appendSnapshot(snapshot, 1500);
    QVERIFY(chart.samples_.constLast().startsSegment);
    snapshot.timestamp = start.addMSecs(5000);
    chart.appendSnapshot(snapshot, 1500);
    QVERIFY(!chart.samples_.constLast().startsSegment);
    snapshot.timestamp = start.addSecs(90);
    chart.appendSnapshot(snapshot, 1500);
    QVERIFY(chart.samples_.constLast().startsSegment);
    QCOMPARE(chart.visibleDurationMs(), 120000);

    chart.setPaused(true);
    snapshot.timestamp = start.addSecs(91);
    chart.appendSnapshot(snapshot, 1500);
    QVERIFY(chart.samples_.constLast().startsSegment);
    snapshot.timestamp = start.addSecs(92);
    chart.appendSnapshot(snapshot, 1500);
    QVERIFY(chart.samples_.constLast().startsSegment);
    chart.setPaused(false);
    snapshot.timestamp = start.addSecs(93);
    chart.appendSnapshot(snapshot, 1500);
    QVERIFY(chart.samples_.constLast().startsSegment);

    snapshot.timestamp = start.addSecs(94);
    snapshot.memoryUsedBytes = snapshot.memoryTotalBytes + 1;
    chart.appendSnapshot(snapshot, 1500);
    QVERIFY(!chart.samples_.constLast().memoryValid);
    snapshot.timestamp = {};
    const qsizetype beforeInvalid = chart.samples_.size();
    chart.appendSnapshot(snapshot, 1500);
    QCOMPARE(chart.samples_.size(), beforeInvalid);
    snapshot.timestamp = start.addSecs(-1);
    chart.appendSnapshot(snapshot, 1500);
    QCOMPARE(chart.samples_.size(), 1);
    QCOMPARE(chart.samples_.constFirst().timestamp, snapshot.timestamp);
}

void GuiSmokeTest::historyHoverTracksPointerAsSamplesAdvance()
{
    memonitor::MemoryHistoryChart chart;
    chart.resize(640, 360);
    auto snapshot = syntheticSnapshot(0);
    const QDateTime start = snapshot.timestamp;
    const QPointF pointerPosition(chart.plotRect().right(), chart.plotRect().center().y());
    QMouseEvent hoverEvent(QEvent::MouseMove, pointerPosition,
                           chart.mapToGlobal(pointerPosition.toPoint()), Qt::NoButton,
                           Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &hoverEvent);
    QCOMPARE(chart.hoveredSample_, qsizetype{-1});
    QVERIFY(chart.pointerInside_);
    for (int index = 0; index < 3; ++index) {
        snapshot.timestamp = start.addMSecs(index * 1500);
        chart.appendSnapshot(snapshot, 1500);
        QCOMPARE(chart.hoveredSample_, chart.samples_.size() - 1);
        QVERIFY(chart.pointerInside_);
    }
    QCOMPARE(chart.hoveredSample_, qsizetype{2});
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("选中采样 3 / 3")));

    chart.move(chart.pos() + QPoint(30, 0));
    snapshot.timestamp = start.addMSecs(4500);
    chart.appendSnapshot(snapshot, 1500);
    QCOMPARE(chart.hoveredSample_, qsizetype{1});
    QCOMPARE(chart.samples_.at(chart.hoveredSample_).timestamp, start.addMSecs(1500));
    QVERIFY(!chart.keyboardSelection_);

    QKeyEvent keyboardEvent(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier);
    chart.keyPressEvent(&keyboardEvent);
    QCOMPARE(chart.hoveredSample_, qsizetype{0});
    QVERIFY(chart.keyboardSelection_);
    const QDateTime selectedTimestamp = chart.samples_.at(chart.hoveredSample_).timestamp;
    snapshot.timestamp = start.addMSecs(6000);
    chart.appendSnapshot(snapshot, 1500);
    QCOMPARE(chart.samples_.at(chart.hoveredSample_).timestamp, selectedTimestamp);
    QCOMPARE(chart.hoveredSample_, qsizetype{0});

    QHideEvent hideEvent;
    chart.hideEvent(&hideEvent);
    QCOMPARE(chart.hoveredSample_, qsizetype{-1});
    QVERIFY(!chart.pointerInside_);
    QVERIFY(!chart.keyboardSelection_);
    QVERIFY(!chart.accessibleDescription().contains(QStringLiteral("选中采样")));

    memonitor::MemoryHistoryChart sparseChart;
    sparseChart.resize(640, 360);
    snapshot.timestamp = start;
    sparseChart.appendSnapshot(snapshot, 1500);
    snapshot.timestamp = start.addMSecs(1500);
    sparseChart.appendSnapshot(snapshot, 1500);
    const QPointF gapPosition(sparseChart.plotRect().right() - 30.0, sparseChart.plotRect().center().y());
    QMouseEvent gapEvent(QEvent::MouseMove, gapPosition,
                         sparseChart.mapToGlobal(gapPosition.toPoint()), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&sparseChart, &gapEvent);
    QCOMPARE(sparseChart.hoveredSample_, qsizetype{-1});
    QVERIFY(sparseChart.pointerInside_);

    snapshot.timestamp = start.addMSecs(4500);
    sparseChart.appendSnapshot(snapshot, 1500);
    QCOMPARE(sparseChart.hoveredSample_, qsizetype{1});
    QCOMPARE(sparseChart.samples_.at(sparseChart.hoveredSample_).timestamp, start.addMSecs(1500));
}

void GuiSmokeTest::historyHoverTracksPointerAfterResize()
{
    memonitor::MemoryHistoryChart chart;
    chart.resize(640, 360);
    auto snapshot = syntheticSnapshot(0);
    const QDateTime start = snapshot.timestamp;
    for (int index = 0; index < 3; ++index) {
        snapshot.timestamp = start.addMSecs(index * 1500);
        chart.appendSnapshot(snapshot, 1500);
    }
    chart.setPaused(true);
    const QPointF pointerPosition(chart.plotRect().right(), chart.plotRect().center().y());
    QMouseEvent hoverEvent(QEvent::MouseMove, pointerPosition,
                           chart.mapToGlobal(pointerPosition.toPoint()), Qt::NoButton,
                           Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &hoverEvent);
    QCOMPARE(chart.hoveredSample_, qsizetype{2});

    const auto resizeChart = [&chart](int width) {
        const QSize previousSize = chart.size();
        chart.resize(width, chart.height());
        QResizeEvent resizeEvent(chart.size(), previousSize);
        QApplication::sendEvent(&chart, &resizeEvent);
    };
    resizeChart(670);
    QCOMPARE(chart.hoveredSample_, qsizetype{0});
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("选中采样 1 / 3")));
    resizeChart(800);
    QCOMPARE(chart.hoveredSample_, qsizetype{-1});
    QVERIFY(!chart.accessibleDescription().contains(QStringLiteral("选中采样")));
    resizeChart(640);
    QCOMPARE(chart.hoveredSample_, qsizetype{2});

    QKeyEvent homeEvent(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier);
    chart.keyPressEvent(&homeEvent);
    resizeChart(800);
    QCOMPARE(chart.hoveredSample_, qsizetype{0});
    QVERIFY(chart.keyboardSelection_);
    QVERIFY(chart.paused_);
    QCOMPARE(chart.samples_.size(), 3);

    QScrollArea scroll;
    scroll.resize(360, 420);
    auto* content = new QWidget;
    content->setFixedSize(320, 800);
    auto* scrollingChart = new memonitor::MemoryHistoryChart(content);
    scrollingChart->setFixedSize(320, 360);
    for (int index = 0; index < 3; ++index) {
        snapshot.timestamp = start.addMSecs(index * 1500);
        scrollingChart->appendSnapshot(snapshot, 1500);
    }
    scrollingChart->setPaused(true);
    scroll.setWidget(content);
    scroll.show();
    QCoreApplication::processEvents();
    scrollingChart->clearFocus();
    const QPoint originalCursor = QCursor::pos();
    const auto restoreCursor = qScopeGuard([originalCursor]() { QCursor::setPos(originalCursor); });
    const QPoint scrollingPointer(qRound(scrollingChart->plotRect().right()) - 1,
                                  qRound(scrollingChart->plotRect().bottom()) - 5);
    const QPoint globalPointer = scrollingChart->mapToGlobal(scrollingPointer);
    QCursor::setPos(globalPointer);
    QMouseEvent scrollingHoverEvent(QEvent::MouseMove, QPointF(scrollingPointer), globalPointer,
                                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(scrollingChart, &scrollingHoverEvent);
    QCoreApplication::processEvents();
    QCOMPARE(scrollingChart->hoveredSample_, qsizetype{2});

    scroll.verticalScrollBar()->setValue(20);
    QCoreApplication::processEvents();
    QVERIFY(scrollingChart->rect().contains(scrollingChart->mapFromGlobal(globalPointer)));
    QCOMPARE(scrollingChart->sampleAt(scrollingChart->mapFromGlobal(globalPointer)), qsizetype{-1});
    QCOMPARE(scrollingChart->hoveredSample_, qsizetype{-1});

    scroll.resize(360, 220);
    scroll.verticalScrollBar()->setValue(0);
    QCoreApplication::processEvents();
    const QPoint clippedPointer(scrollingPointer.x(), scroll.viewport()->height() - 5);
    const QPoint clippedGlobalPointer = scrollingChart->mapToGlobal(clippedPointer);
    QCursor::setPos(clippedGlobalPointer);
    QMouseEvent clippedHoverEvent(QEvent::MouseMove, QPointF(clippedPointer), clippedGlobalPointer,
                                   Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(scrollingChart, &clippedHoverEvent);
    QCOMPARE(scrollingChart->hoveredSample_, qsizetype{2});
    scroll.move(scroll.pos() - QPoint(0, 30));
    QCoreApplication::processEvents();
    const QPoint clippedLocalPointer = scrollingChart->mapFromGlobal(clippedGlobalPointer);
    QCOMPARE(scrollingChart->sampleAt(clippedLocalPointer), qsizetype{2});
    QVERIFY(!scrollingChart->visibleRegion().contains(clippedLocalPointer));
    QCOMPARE(scrollingChart->hoveredSample_, qsizetype{-1});
    QVERIFY(scrollingChart->pointerInside_);
    snapshot.timestamp = start.addMSecs(4500);
    scrollingChart->appendSnapshot(snapshot, 1500);
    QCOMPARE(scrollingChart->hoveredSample_, qsizetype{-1});
    scrollingChart->keyPressEvent(&homeEvent);
    QCOMPARE(scrollingChart->hoveredSample_, qsizetype{0});
    QVERIFY(scrollingChart->keyboardSelection_);
    QFocusEvent scrollingFocusOutEvent(QEvent::FocusOut);
    scrollingChart->focusOutEvent(&scrollingFocusOutEvent);
    QVERIFY(!scrollingChart->keyboardSelection_);
    QCOMPARE(scrollingChart->hoveredSample_, qsizetype{-1});
}

void GuiSmokeTest::historyHoverTracksPointerAfterFontChange()
{
    memonitor::MemoryHistoryChart chart;
    QFont originalFont = chart.font();
    originalFont.setPointSize(10);
    chart.setFont(originalFont);
    const QSize chartSize(900, 700);
    chart.resize(chartSize);
    auto snapshot = syntheticSnapshot(0);
    const QDateTime start = snapshot.timestamp;
    for (int index = 0; index < 3; ++index) {
        snapshot.timestamp = start.addMSecs(index * 1500);
        chart.appendSnapshot(snapshot, 1500);
    }
    chart.setPaused(true);
    const QPointF hoverPoint(chart.plotRect().right(), chart.plotRect().top() + 2.0);
    QMouseEvent hoverEvent(QEvent::MouseMove, hoverPoint,
                           chart.mapToGlobal(hoverPoint.toPoint()), Qt::NoButton,
                           Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &hoverEvent);
    QCOMPARE(chart.hoveredSample_, qsizetype{2});

    QFont enlargedFont = originalFont;
    enlargedFont.setPointSize(26);
    chart.setFont(enlargedFont);
    QCOMPARE(chart.size(), chartSize);
    QCOMPARE(chart.sampleAt(chart.mapFromGlobal(chart.pointerGlobalPosition_)), qsizetype{-1});
    QCOMPARE(chart.hoveredSample_, qsizetype{-1});
    QVERIFY(!chart.accessibleDescription().contains(QStringLiteral("选中采样")));

    snapshot.timestamp = start.addMSecs(4500);
    chart.appendSnapshot(snapshot, 1500);
    QCOMPARE(chart.hoveredSample_, qsizetype{-1});
    QVERIFY(chart.pointerInside_);

    chart.setFont(originalFont);
    QCOMPARE(chart.size(), chartSize);
    QCOMPARE(chart.hoveredSample_, qsizetype{3});
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("选中采样 4 / 4")));
    QKeyEvent homeEvent(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier);
    chart.keyPressEvent(&homeEvent);
    chart.setFont(enlargedFont);
    QCOMPARE(chart.hoveredSample_, qsizetype{0});
    QVERIFY(chart.keyboardSelection_);
    QVERIFY(chart.paused_);
    QCOMPARE(chart.samples_.size(), 4);
}

void GuiSmokeTest::historyKeyboardNavigationStartsAtLatestSample()
{
    memonitor::MemoryHistoryChart chart;
    chart.resize(640, 360);
    auto snapshot = syntheticSnapshot(0);
    const QDateTime start = snapshot.timestamp;
    for (int index = 0; index < 3; ++index) {
        snapshot.timestamp = start.addMSecs(index * 1500);
        chart.appendSnapshot(snapshot, 1500);
    }

    QKeyEvent leftEvent(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
    chart.keyPressEvent(&leftEvent);
    QCOMPARE(chart.hoveredSample_, chart.samples_.size() - 1);
    QVERIFY(chart.keyboardSelection_);

    chart.leaveEvent(nullptr);
    QCOMPARE(chart.hoveredSample_, qsizetype{-1});
    QVERIFY(!chart.keyboardSelection_);

    QKeyEvent rightEvent(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
    chart.keyPressEvent(&rightEvent);
    QCOMPARE(chart.hoveredSample_, chart.samples_.size() - 1);
    QVERIFY(chart.keyboardSelection_);

    const QPointF pointerPosition(chart.plotRect().right(), chart.plotRect().center().y());
    QMouseEvent hoverEvent(QEvent::MouseMove, pointerPosition,
                           chart.mapToGlobal(pointerPosition.toPoint()), Qt::NoButton,
                           Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &hoverEvent);
    QCOMPARE(chart.hoveredSample_, chart.samples_.size() - 1);
    QVERIFY(!chart.keyboardSelection_);
    QKeyEvent homeEvent(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier);
    chart.keyPressEvent(&homeEvent);
    QCOMPARE(chart.hoveredSample_, qsizetype{0});
    QVERIFY(chart.keyboardSelection_);
    QFocusEvent focusOutEvent(QEvent::FocusOut);
    chart.focusOutEvent(&focusOutEvent);
    QCOMPARE(chart.hoveredSample_, chart.samples_.size() - 1);
    QVERIFY(!chart.keyboardSelection_);

    chart.show();
    chart.activateWindow();
    chart.setFocus();
    QVERIFY(QTest::qWaitFor([&chart]() { return chart.hasFocus(); }, 1000));
    chart.keyPressEvent(&homeEvent);
    QCOMPARE(chart.hoveredSample_, qsizetype{0});
    const QPointF headerPosition(chart.plotRect().center().x(), 10.0);
    QMouseEvent headerEvent(QEvent::MouseMove, headerPosition,
                           chart.mapToGlobal(headerPosition.toPoint()), Qt::NoButton,
                           Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &headerEvent);
    QVERIFY(!chart.pointerInside_);
    QVERIFY(chart.keyboardSelection_);
    QCOMPARE(chart.hoveredSample_, qsizetype{0});
    chart.leaveEvent(nullptr);
    QVERIFY(chart.keyboardSelection_);
    QCOMPARE(chart.hoveredSample_, qsizetype{0});

    snapshot.timestamp = start.addSecs(10);
    chart.appendSnapshot(snapshot, 1500);
    QCOMPARE(chart.samples_.at(chart.hoveredSample_).timestamp, start);
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("选中采样 1 / 4")));
    chart.focusOutEvent(&focusOutEvent);
    QVERIFY(!chart.keyboardSelection_);
    QCOMPARE(chart.hoveredSample_, qsizetype{-1});
    QVERIFY(!chart.accessibleDescription().contains(QStringLiteral("选中采样")));

    const auto tooltipGeometry = []() {
        for (const QWidget* widget : QApplication::topLevelWidgets()) {
            if (widget->objectName() == QStringLiteral("qtooltip_label") && widget->isVisible()) {
                return widget->geometry();
            }
        }
        return QRect();
    };
    QTest::qWait(400);
    for (const auto key : {Qt::Key_Home, Qt::Key_Left, Qt::Key_End, Qt::Key_Right}) {
        QTest::keyClick(&chart, key);
        const auto selectedSample = chart.hoveredSample_;
        const QString description = chart.sampleDescription(chart.samples_.at(selectedSample));
        QTest::keyClick(&chart, key);
        QVERIFY(QToolTip::isVisible());
        QTest::qWait(500);
        QVERIFY2(QToolTip::isVisible(), "Repeating a navigation key must keep the tooltip visible.");
        QCOMPARE(QToolTip::text(), description);
        QCOMPARE(chart.hoveredSample_, selectedSample);
        QVERIFY(chart.keyboardSelection_);
        QVERIFY(chart.hasFocus());
    }
    QTest::keyClick(&chart, Qt::Key_End);
    QVERIFY(chart.keyboardSelection_);
    QVERIFY(!tooltipGeometry().isEmpty());
    const QPoint keyboardTooltipPosition = tooltipGeometry().topLeft();
    const QPointF latestPosition(chart.plotRect().right(), chart.plotRect().center().y());
    QMouseEvent latestHoverEvent(QEvent::MouseMove, latestPosition,
                                 chart.mapToGlobal(latestPosition.toPoint()), Qt::NoButton,
                                 Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &latestHoverEvent);
    QCOMPARE(chart.hoveredSample_, chart.samples_.size() - 1);
    QVERIFY(!chart.keyboardSelection_);
    QVERIFY(!tooltipGeometry().isEmpty());
    QVERIFY2(tooltipGeometry().topLeft() != keyboardTooltipPosition,
             "Switching to the same history sample must move the keyboard tooltip to the pointer.");
    const QPoint mouseTooltipPosition = tooltipGeometry().topLeft();
    QTest::keyClick(&chart, Qt::Key_End);
    QVERIFY(chart.keyboardSelection_);
    QVERIFY(!tooltipGeometry().isEmpty());
    QVERIFY2(tooltipGeometry().topLeft() != mouseTooltipPosition,
             "Keyboard browsing must restore its anchor even when the description is unchanged.");
    snapshot.memoryUsedBytes += kMiB;
    chart.appendSnapshot(snapshot, 1500);
    QCOMPARE(QToolTip::text(), chart.sampleDescription(chart.samples_.constLast()));
    const QPoint refreshedKeyboardPosition = tooltipGeometry().topLeft();
    QApplication::sendEvent(&chart, &latestHoverEvent);
    QVERIFY(!chart.keyboardSelection_);
    QVERIFY(!tooltipGeometry().isEmpty());
    QVERIFY(tooltipGeometry().topLeft() != refreshedKeyboardPosition);
    const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
    if (!screenshotRoot.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshotRoot));
        QVERIFY(chart.grab().save(QDir(screenshotRoot).filePath(QStringLiteral("history-after-keyboard-hover.png"))));
    }
    QTest::keyClick(&chart, Qt::Key_End);
    chart.hide();
    QVERIFY(QTest::qWaitFor([]() { return !QToolTip::isVisible(); }, 1000));
}

void GuiSmokeTest::historyRetainsFiveMinutesAndBoundsSamples()
{
    memonitor::MemoryHistoryChart chart;
    auto snapshot = syntheticSnapshot(0);
    const QDateTime start = snapshot.timestamp;
    for (int index = 0; index <= 650; ++index) {
        snapshot.timestamp = start.addMSecs(index * 500);
        chart.appendSnapshot(snapshot, 500);
    }
    QCOMPARE(chart.samples_.size(), 601);
    QCOMPARE(chart.samples_.constFirst().timestamp, start.addSecs(25));
    QCOMPARE(chart.samples_.constLast().timestamp, start.addSecs(325));
    QCOMPARE(chart.visibleDurationMs(), 300000);
    QVERIFY(chart.sampleDescription(chart.samples_.constLast()).contains(
        chart.samples_.constLast().timestamp.toLocalTime().toString(QStringLiteral("HH:mm:ss.zzz"))));
    chart.hoveredSample_ = 0;
    chart.keyboardSelection_ = true;
    snapshot.timestamp = start.addMSecs(325500);
    chart.appendSnapshot(snapshot, 500);
    QCOMPARE(chart.samples_.constFirst().timestamp, start.addMSecs(25500));
    QCOMPARE(chart.hoveredSample_, qsizetype{0});
    QVERIFY(chart.keyboardSelection_);
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("选中采样 1 / 601")));

    memonitor::MemoryHistoryChart rapidChart;
    for (int index = 0; index < 1200; ++index) {
        snapshot.timestamp = start.addMSecs(index);
        rapidChart.appendSnapshot(snapshot, 500);
    }
    QCOMPARE(rapidChart.samples_.size(), 1024);
    QCOMPARE(rapidChart.samples_.constLast().timestamp, start.addMSecs(1199));
}

void GuiSmokeTest::historyLeavesMissingSamplesUnpainted()
{
    memonitor::MemoryHistoryChart chart;
    chart.resize(640, 360);
    auto snapshot = syntheticSnapshot(0);
    snapshot.swapInfoComplete = false;
    const QDateTime start = snapshot.timestamp;
    const auto appendSequence = [&chart, &snapshot, start](bool missing) {
        for (int index = 0; index < 3; ++index) {
            snapshot.timestamp = start.addSecs(index * 10);
            snapshot.memoryUsedBytes = static_cast<std::uint64_t>((index + 1) * 4) * kGiB;
            snapshot.memoryInfoComplete = !missing || index != 1;
            chart.appendSnapshot(snapshot, 10000);
        }
    };
    appendSequence(true);
    const QRectF plot = chart.plotRect();
    const QPoint gapPoint(static_cast<int>(plot.right() - plot.width() / 6.0),
                          static_cast<int>(plot.bottom() - plot.height() * 0.4));
    const QColor background = chart.palette().color(QPalette::Base);
    const auto gapColor = [&chart, gapPoint]() {
        const QImage image = chart.grab().toImage();
        const qreal devicePixelRatio = image.devicePixelRatio();
        return image.pixelColor(qRound(gapPoint.x() * devicePixelRatio),
                                qRound(gapPoint.y() * devicePixelRatio));
    };
    QCOMPARE(gapColor(), background);
    appendSequence(false);
    QVERIFY(gapColor() != background);

    memonitor::MemoryHistoryChart tmpChart;
    tmpChart.resize(640, 360);
    auto tmpSnapshot = syntheticSnapshot(0);
    tmpSnapshot.memoryDiskTmpPathReadable = true;
    tmpSnapshot.tmpPathUsage.tmpfs = true;
    tmpSnapshot.tmpPathUsage.readable = true;
    tmpSnapshot.tmpPathUsage.totalBytes = 100 * kMiB;
    tmpSnapshot.tmpPathUsage.usedBytes = 40 * kMiB;
    tmpChart.appendSnapshot(tmpSnapshot, 10000);
    QVERIFY(tmpChart.samples_.constLast().tmpValid);
    QVERIFY(tmpChart.sampleDescription(tmpChart.samples_.constLast())
                .contains(QStringLiteral("/tmp：40.0 MiB / 100.0 MiB（40.0%）")));
    QCOMPARE(tmpChart.summaryLayout(tmpChart.width()).series.at(2).value, QStringLiteral("40.0%"));
    QVERIFY(tmpChart.accessibleDescription().contains(QStringLiteral("/tmp：40.0 MiB / 100.0 MiB（40.0%）")));

    tmpSnapshot.timestamp = tmpSnapshot.timestamp.addSecs(10);
    tmpSnapshot.tmpPathUsage.readable = false;
    tmpChart.appendSnapshot(tmpSnapshot, 10000);
    QVERIFY(!tmpChart.samples_.constLast().tmpValid);
    QVERIFY(tmpChart.sampleDescription(tmpChart.samples_.constLast()).contains(QStringLiteral("/tmp：不可读")));
    QCOMPARE(tmpChart.summaryLayout(tmpChart.width()).series.at(2).value, QStringLiteral("不可读"));

    tmpSnapshot.timestamp = tmpSnapshot.timestamp.addSecs(10);
    tmpSnapshot.tmpPathUsage.readable = true;
    tmpSnapshot.tmpPathUsage.tmpfs = false;
    tmpChart.appendSnapshot(tmpSnapshot, 10000);
    QVERIFY(!tmpChart.samples_.constLast().tmpValid);
    QVERIFY(tmpChart.sampleDescription(tmpChart.samples_.constLast()).contains(QStringLiteral("/tmp：不是 tmpfs")));
    QCOMPARE(tmpChart.summaryLayout(tmpChart.width()).series.at(2).value, QStringLiteral("--"));
    QVERIFY(tmpChart.summaryLayout(tmpChart.width()).series.at(2).detail.contains(QStringLiteral("不是 tmpfs")));

    tmpSnapshot.timestamp = tmpSnapshot.timestamp.addSecs(10);
    tmpSnapshot.memoryDiskTmpPathReadable = false;
    tmpChart.appendSnapshot(tmpSnapshot, 10000);
    QVERIFY(!tmpChart.samples_.constLast().tmpValid);
    QVERIFY(tmpChart.sampleDescription(tmpChart.samples_.constLast()).contains(QStringLiteral("/tmp：未确认")));
    QVERIFY(tmpChart.summaryLayout(tmpChart.width()).series.at(2).detail.contains(QStringLiteral("无法确认")));

    memonitor::MemoryHistoryChart tmpGapChart;
    tmpGapChart.resize(640, 360);
    auto gapSnapshot = syntheticSnapshot(0);
    gapSnapshot.swapInfoComplete = false;
    gapSnapshot.tmpPathUsage.tmpfs = true;
    gapSnapshot.tmpPathUsage.readable = true;
    gapSnapshot.tmpPathUsage.totalBytes = 100 * kMiB;
    gapSnapshot.tmpPathUsage.usedBytes = 40 * kMiB;
    const QDateTime gapStart = gapSnapshot.timestamp;
    tmpGapChart.appendSnapshot(gapSnapshot, 10000);
    gapSnapshot.timestamp = gapStart.addSecs(10);
    gapSnapshot.memoryDiskTmpPathReadable = false;
    tmpGapChart.appendSnapshot(gapSnapshot, 10000);
    gapSnapshot.timestamp = gapStart.addSecs(20);
    gapSnapshot.memoryDiskTmpPathReadable = true;
    tmpGapChart.appendSnapshot(gapSnapshot, 10000);
    const QRectF tmpPlot = tmpGapChart.plotRect();
    const QPoint missingTmpPoint(qRound(tmpPlot.right() - tmpPlot.width() / 6.0),
                                 qRound(tmpPlot.bottom() - tmpPlot.height() * 0.4));
    const QImage tmpGapImage = tmpGapChart.grab().toImage();
    const qreal devicePixelRatio = tmpGapImage.devicePixelRatio();
    QCOMPARE(tmpGapImage.pixelColor(qRound(missingTmpPoint.x() * devicePixelRatio),
                                    qRound(missingTmpPoint.y() * devicePixelRatio)),
             tmpGapChart.palette().color(QPalette::Base));
}

void GuiSmokeTest::historyLayoutAdaptsToLargeFonts()
{
    memonitor::MemoryHistoryChart chart;
    QFont enlargedFont = chart.font();
    enlargedFont.setPointSize(36);
    chart.setFont(enlargedFont);
    chart.resize(chart.minimumSizeHint());

    QFont valueFont = enlargedFont;
    valueFont.setPointSizeF(std::max(14.0, valueFont.pointSizeF() + 6.0));
    valueFont.setWeight(QFont::DemiBold);
    QVERIFY(chart.width() >= 48 + 2 * QFontMetrics(valueFont).horizontalAdvance(QStringLiteral("100.0%")));
    const QRectF plot = chart.plotRect();
    QFont detailFont = enlargedFont;
    detailFont.setPointSizeF(std::max(8.0, detailFont.pointSizeF() - 1.0));
    QVERIFY(chart.axisLabelWidth() >= QFontMetrics(detailFont).horizontalAdvance(QStringLiteral("100%")));
    QVERIFY(QFontMetrics(detailFont).horizontalAdvance(QStringLiteral("100%")) <= plot.left() - 10.0);
    QVERIFY(plot.top() >= 0.0);
    QVERIFY(plot.height() / 4.0 >= QFontMetrics(detailFont).height() + 2.0);
    QVERIFY(QRectF(chart.rect()).contains(plot));
    QVERIFY(plot.bottom() + chart.footerHeight() <= chart.height());
    QVERIFY(QFontMetrics(valueFont).height() < plot.top());
    QVERIFY(chart.height() >= chart.minimumSizeHint().height());
    QVERIFY(!chart.grab().isNull());

    chart.show();
    QCoreApplication::processEvents();
    auto snapshot = syntheticSnapshot(0);
    for (const int pointSize : {10, 18, 26, 36, 10}) {
        enlargedFont.setPointSize(pointSize);
        chart.setFont(enlargedFont);
        for (const int availableWidth : {420, 720, 420}) {
            chart.resize(availableWidth, 400);
            for (int state = 0; state < 3; ++state) {
                snapshot.timestamp = snapshot.timestamp.addSecs(2);
                snapshot.swapInfoComplete = state != 1;
                snapshot.swapTotalBytes = state == 2 ? 0 : 32 * kGiB;
                snapshot.swapUsedBytes = state == 2 ? 0 : 148 * kGiB / 10;
                chart.appendSnapshot(snapshot, 2000);
                const auto summary = chart.summaryLayout(chart.width());
                QFont currentDetailFont = chart.font();
                currentDetailFont.setPointSizeF(std::max(8.0, currentDetailFont.pointSizeF() - 1.0));
                const QFontMetrics detailMetrics(currentDetailFont);
                for (const auto& reading : summary.series) {
                    const QRect required = detailMetrics.boundingRect(
                        QRect(0, 0, static_cast<int>(std::floor(reading.detailBounds.width())), 10000),
                        Qt::TextWordWrap, reading.detail);
                    QVERIFY(required.width() <= reading.detailBounds.width());
                    QVERIFY(required.height() <= reading.detailBounds.height());
                    QVERIFY(!reading.titleBounds.intersects(reading.valueBounds));
                    QVERIFY(!reading.valueBounds.intersects(reading.detailBounds));
                    QVERIFY(chart.plotRect().top() >= reading.detailBounds.bottom()
                        + detailMetrics.height() / 2.0 + 8.0);
                    QVERIFY(QRectF(chart.rect()).contains(reading.detailBounds));
                }
                const QString expectedSwapDetail = state == 0 ? QStringLiteral("14.8 GiB / 32.0 GiB")
                    : state == 1 ? QStringLiteral("使用率按各自总容量计算")
                                 : QStringLiteral("未启用交换区，不计算使用率");
                QCOMPARE(QString(summary.series.at(1).detail)
                             .replace(QChar::Nbsp, QLatin1Char(' '))
                             .replace(QLatin1Char('\n'), QLatin1Char(' ')),
                         expectedSwapDetail);
                QCOMPARE(chart.minimumHeight(), chart.minimumHeightForWidth(chart.width()));
                QVERIFY(chart.plotRect().height() >= 120.0);
                if (pointSize == 18 && availableWidth == 420 && state == 0) {
                    QVERIFY(summary.series.at(1).detailBounds.height() > detailMetrics.height());
                }
            }
        }
    }

    enlargedFont.setPointSize(36);
    chart.setFont(enlargedFont);
    chart.resize(600, 400);
    snapshot.timestamp = snapshot.timestamp.addSecs(2);
    chart.appendSnapshot(snapshot, 2000);
    const auto largeFontSummary = chart.summaryLayout(chart.width());
    const QFontMetrics largeTitleMetrics(enlargedFont);
    QVERIFY(largeTitleMetrics.horizontalAdvance(largeFontSummary.series.at(2).title)
            <= largeFontSummary.series.at(2).titleBounds.width());
    QVERIFY(largeFontSummary.series.at(2).titleBounds.top()
            > largeFontSummary.series.at(1).detailBounds.bottom());

    enlargedFont.setPointSize(18);
    chart.setFont(enlargedFont);
    snapshot.swapInfoComplete = true;
    snapshot.swapTotalBytes = 32 * kGiB;
    snapshot.swapUsedBytes = 148 * kGiB / 10;
    snapshot.timestamp = snapshot.timestamp.addSecs(2);
    chart.appendSnapshot(snapshot, 2000);
    int narrowMinimumHeight = 0;
    for (const int availableWidth : {420, 720, 420}) {
        chart.resize(availableWidth, 400);
        QVERIFY(QTest::qWaitFor([&chart]() {
            return chart.minimumHeight() == chart.minimumHeightForWidth(chart.width());
        }, 1000));
        if (narrowMinimumHeight == 0) {
            narrowMinimumHeight = chart.minimumHeight();
        } else if (availableWidth == 720) {
            QVERIFY(chart.minimumHeight() < narrowMinimumHeight);
        } else {
            QCOMPARE(chart.minimumHeight(), narrowMinimumHeight);
        }
        const auto summary = chart.summaryLayout(chart.width());
        for (const auto& reading : summary.series) {
            QVERIFY(reading.detailBounds.bottom() < chart.plotRect().top());
        }
    }
    for (int state = 0; state < 3; ++state) {
        snapshot.timestamp = snapshot.timestamp.addSecs(2);
        snapshot.swapInfoComplete = state != 0;
        snapshot.swapTotalBytes = state == 1 ? 0 : 32 * kGiB;
        snapshot.swapUsedBytes = state == 1 ? 0 : 148 * kGiB / 10;
        chart.appendSnapshot(snapshot, 2000);
        QCOMPARE(chart.minimumHeight(), chart.minimumHeightForWidth(chart.width()));
        QVERIFY(chart.plotRect().height() >= 120.0);
    }
    QCOMPARE(chart.minimumHeight(), narrowMinimumHeight);
}

void GuiSmokeTest::historyTimeAxisKeepsFullLabels()
{
    memonitor::MemoryHistoryChart chart;
    chart.show();
    auto snapshot = syntheticSnapshot(0);
    const QDateTime start = snapshot.timestamp;
    bool compactLabelsSeen = false;
    bool twoLabelsSeen = false;
    for (const int pointSize : {10, 18, 26, 36}) {
        QFont font = chart.font();
        font.setPointSize(pointSize);
        chart.setFont(font);
        QFont detailFont = font;
        detailFont.setPointSizeF(std::max(8.0, detailFont.pointSizeF() - 1.0));
        const QFontMetrics metrics(detailFont);
        for (int minutes = 1; minutes <= 5; ++minutes) {
            snapshot.timestamp = start;
            chart.appendSnapshot(snapshot, 10000);
            snapshot.timestamp = start.addSecs(minutes * 60);
            chart.appendSnapshot(snapshot, 10000);
            QCOMPARE(chart.visibleDurationMs(), minutes * 60000);
            const QString firstText = QStringLiteral("%1 分钟前").arg(minutes);
            const QString middleText = minutes == 1 ? QStringLiteral("30 秒前")
                : minutes % 2 == 0 ? QStringLiteral("%1 分钟前").arg(minutes / 2)
                                   : QStringLiteral("%1 分 30 秒前").arg(minutes / 2);
            for (const bool paused : {false, true}) {
                chart.setPaused(paused);
                for (const int availableWidth : {320, 400, 420, 1120, 320}) {
                    chart.resize(availableWidth, 400);
                    QCoreApplication::processEvents();
                    const QRectF plot = chart.plotRect();
                    const auto labels = chart.timeAxisLabels();
                    const auto& first = labels.at(0);
                    const auto& middle = labels.at(1);
                    const auto& last = labels.at(2);
                    QVERIFY(first.text == firstText
                        || first.text == QString(firstText).remove(QLatin1Char(' ')));
                    QCOMPARE(last.text, paused ? QStringLiteral("暂停于此") : QStringLiteral("最新采样"));
                    QCOMPARE(first.bounds.left(), plot.left());
                    QCOMPARE(last.bounds.right(), plot.right());
                    QVERIFY(first.bounds.right() + 8.0 <= last.bounds.left());
                    for (const auto& label : labels) {
                        if (label.text.isEmpty()) {
                            continue;
                        }
                        QVERIFY(QRectF(chart.rect()).contains(label.bounds));
                        QVERIFY(label.bounds.width() >= metrics.horizontalAdvance(label.text));
                        QCOMPARE(label.bounds.height(), metrics.height());
                        QCOMPARE(label.bounds.top(), plot.bottom() + 10.0);
                    }
                    if (!middle.text.isEmpty()) {
                        QVERIFY(middle.text == middleText
                            || middle.text == QString(middleText).remove(QLatin1Char(' ')));
                        QVERIFY(std::abs(middle.bounds.center().x() - plot.center().x()) < 0.01);
                        QVERIFY(first.bounds.right() + 8.0 <= middle.bounds.left());
                        QVERIFY(middle.bounds.right() + 8.0 <= last.bounds.left());
                        compactLabelsSeen = compactLabelsSeen || middle.text != middleText;
                    } else {
                        twoLabelsSeen = true;
                        const qreal middleWidth = metrics.horizontalAdvance(
                            QString(middleText).remove(QLatin1Char(' ')));
                        QVERIFY(first.bounds.right() + 8.0 > plot.center().x() - middleWidth / 2.0
                            || plot.center().x() + middleWidth / 2.0 + 8.0 > last.bounds.left());
                    }
                    if (availableWidth == 1120) {
                        QCOMPARE(first.text, firstText);
                        QCOMPARE(middle.text, middleText);
                    }
                }
            }
        }
    }
    QVERIFY(compactLabelsSeen);
    QVERIFY(twoLabelsSeen);
}

void GuiSmokeTest::historyPageTracksFontAndSizeChanges_data()
{
    QTest::addColumn<bool>("applicationFont");
    QTest::newRow("window-font") << false;
    QTest::newRow("application-font") << true;
}

void GuiSmokeTest::historyPageTracksFontAndSizeChanges()
{
    QFETCH(bool, applicationFont);
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    QFont font = savedFont;
    font.setPointSize(10);
    qApp->setFont(font);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.applySnapshot(syntheticSnapshot(0));
    auto* tabs = window.findChild<QTabWidget*>();
    auto* historyScroll = window.findChild<QScrollArea*>(QStringLiteral("historyScroll"));
    auto* historyHeading = window.findChild<QLabel*>(QStringLiteral("historyHeading"));
    auto* historyNote = window.findChild<QLabel*>(QStringLiteral("historyNote"));
    QVERIFY(tabs != nullptr && historyScroll != nullptr && historyNote != nullptr);
    QVERIFY(historyHeading != nullptr);
    tabs->setCurrentWidget(historyScroll);
    window.resize(800, 600);
    window.show();
    int initialContentHeight = 0;
    const std::array<std::pair<int, QSize>, 5> changes{{
        {10, QSize(800, 600)},
        {18, QSize(800, 600)},
        {26, QSize(1120, 760)},
        {10, QSize(1120, 760)},
        {10, QSize(800, 600)},
    }};
    for (const auto& [pointSize, windowSize] : changes) {
        font.setPointSize(pointSize);
        if (applicationFont) {
            qApp->setFont(font);
        } else {
            window.setFont(font);
        }
        window.resize(windowSize);
        QCoreApplication::processEvents();
        QCOMPARE(window.size(), windowSize);
        QCOMPARE(window.historyChart_->font().pointSize(), pointSize);
        QVERIFY(QTest::qWaitFor([&window]() {
            return window.historyChart_->minimumHeight()
                == window.historyChart_->minimumHeightForWidth(window.historyChart_->width());
        }, 1000));
        QCOMPARE(historyNote->font().pointSizeF(), std::max(8.0, pointSize - 1.0));
        QCOMPARE(historyHeading->font().pointSize(), pointSize);
        QCOMPARE(historyHeading->font().weight(), QFont::DemiBold);
        QVERIFY2(QTest::qWaitFor([&window, historyNote, historyScroll]() {
                     const QRect chartBounds(window.historyChart_->mapTo(historyScroll->widget(), QPoint()),
                                             window.historyChart_->size());
                     const QRect noteBounds(historyNote->mapTo(historyScroll->widget(), QPoint()),
                                            historyNote->size());
                     return historyScroll->widget()->rect().contains(chartBounds)
                         && historyScroll->widget()->rect().contains(noteBounds)
                         && !chartBounds.intersects(noteBounds)
                         && historyNote->height() >= historyNote->heightForWidth(historyNote->width())
                         && historyScroll->widget()->width() <= historyScroll->viewport()->width();
                 }, 1000),
                 qPrintable(QStringLiteral("%1pt at %2x%3: content %4x%5, viewport %6x%7, chart %8,%9 %10x%11, minimum %12, note %13,%14 %15x%16 requires %17")
                                .arg(pointSize).arg(windowSize.width()).arg(windowSize.height())
                                .arg(historyScroll->widget()->width()).arg(historyScroll->widget()->height())
                                .arg(historyScroll->viewport()->width()).arg(historyScroll->viewport()->height())
                                .arg(window.historyChart_->x()).arg(window.historyChart_->y())
                                .arg(window.historyChart_->width()).arg(window.historyChart_->height())
                                .arg(window.historyChart_->minimumHeight())
                                .arg(historyNote->x()).arg(historyNote->y())
                                .arg(historyNote->width()).arg(historyNote->height())
                                .arg(historyNote->heightForWidth(historyNote->width()))));
        QCOMPARE(historyScroll->horizontalScrollBar()->maximum(), 0);
        QVERIFY2(historyHeading->geometry().top() >= 12, "The page heading needs space below the tabs.");
        QVERIFY2(window.historyChart_->geometry().top() - historyHeading->geometry().bottom() - 1 >= 10,
                 "The heading must not crowd the history chart.");
        QVERIFY2(historyNote->geometry().top() - window.historyChart_->geometry().bottom() - 1 >= 10,
                 "The chart and its instructions need a distinct gap.");
        if (pointSize == 10) {
            QVERIFY2(QTest::qWaitFor([historyScroll]() {
                return historyScroll->verticalScrollBar()->maximum() == 0;
            }, 1000), qPrintable(QStringLiteral("%1pt at %2x%3: overflow %4px, content %5x%6, viewport %7x%8, chart %9x%10, minimum %11, hint %12, heading %13, note %14")
                                    .arg(pointSize).arg(windowSize.width()).arg(windowSize.height())
                                    .arg(historyScroll->verticalScrollBar()->maximum())
                                    .arg(historyScroll->widget()->width()).arg(historyScroll->widget()->height())
                                    .arg(historyScroll->viewport()->width()).arg(historyScroll->viewport()->height())
                                    .arg(window.historyChart_->width()).arg(window.historyChart_->height())
                                    .arg(window.historyChart_->minimumHeight())
                                    .arg(window.historyChart_->minimumSizeHint().height())
                                    .arg(historyHeading->height()).arg(historyNote->height())));
        }
        historyScroll->ensureWidgetVisible(historyNote);
        QCoreApplication::processEvents();
        const bool noteReachable = QTest::qWaitFor([historyNote, historyScroll]() {
            historyScroll->ensureWidgetVisible(historyNote);
            const QRect currentBounds(historyNote->mapTo(historyScroll->viewport(), QPoint()), historyNote->size());
            return historyScroll->viewport()->rect().contains(currentBounds);
        }, 1000);
        const QRect noteBounds(historyNote->mapTo(historyScroll->viewport(), QPoint()), historyNote->size());
        QVERIFY2(noteReachable, qPrintable(QStringLiteral("%1pt: note %2,%3 %4x%5, viewport %6x%7, scroll %8/%9")
                                              .arg(pointSize).arg(noteBounds.x()).arg(noteBounds.y())
                                              .arg(noteBounds.width()).arg(noteBounds.height())
                                              .arg(historyScroll->viewport()->width())
                                              .arg(historyScroll->viewport()->height())
                                              .arg(historyScroll->verticalScrollBar()->value())
                                              .arg(historyScroll->verticalScrollBar()->maximum())));
        const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
        if (pointSize == 26 && !screenshotRoot.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshotRoot));
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("history-dynamic-note-%1.png")
                    .arg(applicationFont ? QStringLiteral("application") : QStringLiteral("window")))));
        }
        if (initialContentHeight == 0) {
            initialContentHeight = historyScroll->widget()->height();
        }
    }
    QVERIFY(QTest::qWaitFor([historyScroll, initialContentHeight]() {
        return historyScroll->widget()->height() == initialContentHeight;
    }, 1000));
    QCOMPARE(historyScroll->widget()->height(), initialContentHeight);
}

void GuiSmokeTest::windowListParserBoundsUntrustedInput()
{
    QVector<memonitor::WindowInfo> windows;
    QString error;
    QVERIFY(memonitor::parseWindowListJson(
        QByteArrayLiteral("[{\"pid\":123,\"title\":\"Editor\",\"appId\":\"legacy\"}]"), windows, error));
    QCOMPARE(windows.size(), 1);
    QCOMPARE(windows.constFirst().pid, qint64(123));
    QCOMPARE(windows.constFirst().resourceClass, QStringLiteral("legacy"));
    QVERIFY(error.isEmpty());

    QJsonArray tooManyEntries;
    for (int index = 0; index < 4097; ++index) {
        tooManyEntries.push_back(QJsonObject{});
    }
    const QByteArray tooManyEntriesJson = QJsonDocument(tooManyEntries).toJson(QJsonDocument::Compact);
    QVERIFY(!memonitor::parseWindowListJson(tooManyEntriesJson, windows, error));
    QVERIFY(error.contains(QStringLiteral("entry limit")));
    QCOMPARE(windows.size(), 1);

    const QJsonObject oversizedField{
        {QStringLiteral("pid"), 123},
        {QStringLiteral("title"), QString(4097, QLatin1Char('x'))},
    };
    const QByteArray oversizedFieldJson = QJsonDocument(QJsonArray{oversizedField}).toJson(QJsonDocument::Compact);
    QVERIFY(!memonitor::parseWindowListJson(oversizedFieldJson, windows, error));
    QVERIFY(error.contains(QStringLiteral("oversized field")));
    QCOMPARE(windows.size(), 1);

    QVERIFY(!memonitor::parseWindowListJson(QByteArray(1024 * 1024 + 1, ' '), windows, error));
    QVERIFY(error.contains(QStringLiteral("size limit")));
    QCOMPARE(windows.size(), 1);

    for (const QString& title : {QStringLiteral(""), QStringLiteral(" \t ")}) {
        const QJsonArray entries{
            QJsonObject{{QStringLiteral("pid"), 123}, {QStringLiteral("title"), title},
                        {QStringLiteral("appId"), QStringLiteral("untitled-app")}},
            QJsonObject{{QStringLiteral("pid"), 0}, {QStringLiteral("title"), title}},
            QJsonObject{{QStringLiteral("pid"), -1}, {QStringLiteral("title"), title}},
            QJsonObject{{QStringLiteral("title"), title}},
            QJsonObject{{QStringLiteral("pid"), 123}},
            QJsonObject{{QStringLiteral("pid"), 123}, {QStringLiteral("title"), QJsonValue::Null}},
            QJsonObject{{QStringLiteral("pid"), 123}, {QStringLiteral("title"), 42}},
        };
        QVERIFY(memonitor::parseWindowListJson(
            QJsonDocument(entries).toJson(QJsonDocument::Compact), windows, error));
        QCOMPARE(windows.size(), 1);
        QCOMPARE(windows.constFirst().pid, qint64(123));
        QVERIFY(windows.constFirst().title.isEmpty());
        QCOMPARE(windows.constFirst().appId, QStringLiteral("untitled-app"));
        QCOMPARE(windows.constFirst().resourceClass, QStringLiteral("untitled-app"));
        QVERIFY(error.isEmpty());
    }

    const QJsonObject oversizedWhitespaceTitle{
        {QStringLiteral("pid"), 123},
        {QStringLiteral("title"), QString(4097, QLatin1Char(' '))},
    };
    QVERIFY(!memonitor::parseWindowListJson(
        QJsonDocument(QJsonArray{oversizedWhitespaceTitle}).toJson(QJsonDocument::Compact), windows, error));
    QVERIFY(error.contains(QStringLiteral("oversized field")));
    QCOMPARE(windows.size(), 1);
    QCOMPARE(windows.constFirst().appId, QStringLiteral("untitled-app"));
}

void GuiSmokeTest::samplingPauseDiscardsPendingRefreshAndAllowsManualRefresh()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.show();
    window.activateWindow();
    auto snapshot = syntheticSnapshot(2);
    window.applySnapshot(snapshot);
    QVERIFY(window.samplingStateLabel_->isHidden());
    QVERIFY(window.samplingStateLabel_->accessibleName().isEmpty());
    QVERIFY(window.samplingStateLabel_->accessibleDescription().isEmpty());
    QVERIFY(window.pauseButton_->accessibleDescription().isEmpty());
    const QDateTime initialTimestamp = window.latestSnapshot_.timestamp;
    window.refreshTimer_->start(window.refreshIntervalMs_);
    window.requestRefresh();
    QVERIFY(window.refreshInFlight_);
    QVERIFY(window.refreshButton_->isEnabled());
    window.pauseButton_->click();
    QVERIFY(window.samplingPaused_);
    QVERIFY(window.pauseButton_->isChecked());
    QCOMPARE(window.pauseButton_->accessibleName(), QStringLiteral("继续采样"));
    QCOMPARE(window.samplingStateLabel_->text(), QStringLiteral("已暂停"));
    QCOMPARE(window.samplingStateLabel_->accessibleName(), QStringLiteral("采样状态：已暂停"));
    QCOMPARE(window.samplingStateLabel_->accessibleDescription(), QStringLiteral("自动采样已暂停；按 F5 可单次刷新"));
    QCOMPARE(window.pauseButton_->accessibleDescription(), window.samplingStateLabel_->accessibleDescription());
    QVERIFY(window.historyChart_->paused_);
    QVERIFY(!window.refreshTimer_->isActive());
    QVERIFY(window.discardRefreshResult_);
    QVERIFY(QTest::qWaitFor([&window]() { return !window.refreshInFlight_; }, 5000));
    QCOMPARE(window.latestSnapshot_.timestamp, initialTimestamp);
    QCOMPARE(window.historyChart_->samples_.size(), 1);
    QVERIFY(window.refreshButton_->isEnabled());
    QVERIFY(window.statusLabel_->text().startsWith(QStringLiteral("已暂停")));

    window.refreshButton_->click();
    QVERIFY(window.refreshInFlight_);
    QVERIFY(QTest::qWaitFor([&window]() { return !window.refreshInFlight_; }, 5000));
    QVERIFY(window.latestSnapshot_.timestamp != initialTimestamp);
    QVERIFY(window.samplingPaused_);
    QVERIFY(!window.refreshTimer_->isActive());
    QVERIFY(window.historyChart_->samples_.constLast().startsSegment);
    QVERIFY(window.statusLabel_->text().startsWith(QStringLiteral("已暂停")));

    QCoreApplication::processEvents();
    QTest::keyClick(&window, Qt::Key_P, Qt::ControlModifier);
    QVERIFY(QTest::qWaitFor([&window]() { return !window.samplingPaused_; }, 1000));
    QVERIFY(!window.pauseButton_->isChecked());
    QCOMPARE(window.pauseButton_->accessibleName(), QStringLiteral("暂停采样"));
    QVERIFY(window.pauseButton_->accessibleDescription().isEmpty());
    QVERIFY(window.samplingStateLabel_->isHidden());
    QVERIFY(window.samplingStateLabel_->accessibleName().isEmpty());
    QVERIFY(window.samplingStateLabel_->accessibleDescription().isEmpty());
    QVERIFY(window.refreshTimer_->isActive());
    QVERIFY(!window.historyChart_->paused_);
    QVERIFY(!window.statusLabel_->text().startsWith(QStringLiteral("已暂停")));
    QVERIFY(QTest::qWaitFor([&window]() { return !window.refreshInFlight_; }, 5000));
    window.refreshTimer_->stop();

    window.requestRefresh();
    window.setSamplingPaused(true);
    window.setSamplingPaused(false);
    QVERIFY(window.discardRefreshResult_);
    QVERIFY(QTest::qWaitFor([&window]() { return !window.refreshInFlight_; }, 5000));
    QVERIFY(!window.discardRefreshResult_);
    QVERIFY(window.refreshButton_->isEnabled());
    QVERIFY(!window.samplingPaused_);
    window.refreshTimer_->stop();
}

void GuiSmokeTest::samplingPausedRefreshWaitsForDiscardedSample_data()
{
    QTest::addColumn<bool>("keyboardRefresh");
    QTest::addColumn<bool>("resumeBeforeCompletion");
    QTest::addColumn<bool>("pauseAgainBeforeCompletion");
    QTest::newRow("button-paused") << false << false << false;
    QTest::newRow("shortcut-paused") << true << false << false;
    QTest::newRow("button-resumed") << false << true << false;
    QTest::newRow("shortcut-resumed") << true << true << false;
    QTest::newRow("button-paused-again") << false << true << true;
    QTest::newRow("shortcut-paused-again") << true << true << true;
}

void GuiSmokeTest::samplingPausedRefreshWaitsForDiscardedSample()
{
    QFETCH(bool, keyboardRefresh);
    QFETCH(bool, resumeBeforeCompletion);
    QFETCH(bool, pauseAgainBeforeCompletion);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.show();
    window.activateWindow();
    QCoreApplication::processEvents();
    auto snapshot = syntheticSnapshot(1);
    snapshot.timestamp = QDateTime::currentDateTime().addSecs(-10);
    window.applySnapshot(snapshot);
    const QDateTime initialTimestamp = snapshot.timestamp;
    snapshot.timestamp = initialTimestamp.addMSecs(1500);
    const QDateTime discardedTimestamp = snapshot.timestamp;

    QPromise<memonitor::MemorySnapshot> pending;
    pending.start();
    window.refreshInFlight_ = true;
    window.refreshWatcher_->setFuture(pending.future());
    window.setSamplingPaused(true);
    QVERIFY(window.discardRefreshResult_);
    int completedRefreshes = 0;
    bool discardedSampleAccepted = false;
    connect(window.refreshWatcher_, &QFutureWatcher<memonitor::MemorySnapshot>::finished, &window,
        [&window, discardedTimestamp, &completedRefreshes, &discardedSampleAccepted]() {
            ++completedRefreshes;
            discardedSampleAccepted = discardedSampleAccepted
                || window.latestSnapshot_.timestamp == discardedTimestamp;
        });

    const auto requestedAt = std::chrono::steady_clock::now();
    for (int request = 0; request < 2; ++request) {
        if (keyboardRefresh) {
            QTest::keyClick(&window, Qt::Key_F5);
        } else {
            window.refreshButton_->click();
        }
    }
    if (resumeBeforeCompletion) {
        window.setSamplingPaused(false);
        window.refreshTimer_->stop();
        if (pauseAgainBeforeCompletion) {
            window.setSamplingPaused(true);
        }
    }
    pending.addResult(snapshot);
    pending.finish();
    QVERIFY(QTest::qWaitFor([&window]() { return !window.refreshInFlight_; }, 5000));
    QCOMPARE(completedRefreshes, pauseAgainBeforeCompletion ? 1 : 2);
    QVERIFY(!discardedSampleAccepted);
    if (pauseAgainBeforeCompletion) {
        QCOMPARE(window.latestSnapshot_.timestamp, initialTimestamp);
    } else {
        QVERIFY(window.latestSnapshot_.timestamp != initialTimestamp);
        QVERIFY(window.latestSnapshot_.collectionStartedAt >= requestedAt);
        QVERIFY(window.historyChart_->samples_.constLast().startsSegment);
    }
    QCOMPARE(window.historyChart_->samples_.size(), pauseAgainBeforeCompletion ? 1 : 2);
    QCOMPARE(window.samplingPaused_, !resumeBeforeCompletion || pauseAgainBeforeCompletion);
    QVERIFY(!window.refreshTimer_->isActive());
    QVERIFY(!window.discardRefreshResult_);
    QVERIFY(!window.pausedRefreshPending_);
    QVERIFY(window.refreshButton_->isEnabled());
}

void GuiSmokeTest::samplingStatusDoesNotReinstallPauseIcon()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.show();
    QCoreApplication::processEvents();
    SamplingButtonPaintCounter buttonPaints;
    SamplingButtonPaintCounter refreshPaints;
    window.pauseButton_->installEventFilter(&buttonPaints);
    window.refreshButton_->installEventFilter(&refreshPaints);
    const QRect refreshGeometry = window.refreshButton_->geometry();
    const qint64 refreshIconKey = window.refreshButton_->icon().cacheKey();

    window.updateSamplingControls();
    QCoreApplication::processEvents();
    QCOMPARE(buttonPaints.paintCount, 0);
    QCOMPARE(refreshPaints.paintCount, 0);

    for (int interval = 0; interval < 3; ++interval) {
        QPromise<memonitor::MemorySnapshot> pending;
        pending.start();
        window.refreshInFlight_ = true;
        window.refreshWatcher_->setFuture(pending.future());
        window.updateSamplingControls();
        QCoreApplication::processEvents();
        QCOMPARE(window.refreshButton_->geometry(), refreshGeometry);
        QCOMPARE(window.refreshButton_->icon().cacheKey(), refreshIconKey);
        QVERIFY(window.refreshButton_->isEnabled());
        QCOMPARE(refreshPaints.paintCount, 0);
        auto snapshot = syntheticSnapshot(1);
        snapshot.timestamp = snapshot.timestamp.addMSecs(interval * 1500);
        pending.addResult(snapshot);
        pending.finish();
        QVERIFY(QTest::qWaitFor([&window]() { return !window.refreshInFlight_; }, 1000));
        QCoreApplication::processEvents();
        QCOMPARE(window.refreshButton_->geometry(), refreshGeometry);
        QCOMPARE(window.refreshButton_->icon().cacheKey(), refreshIconKey);
        QVERIFY(window.refreshButton_->isEnabled());
        QCOMPARE(refreshPaints.paintCount, 0);
        QCOMPARE(buttonPaints.paintCount, 0);
    }

    window.setSamplingPaused(true);
    QCoreApplication::processEvents();
    QVERIFY(buttonPaints.paintCount > 0);
    buttonPaints.paintCount = 0;
    window.updateSamplingControls();
    QCoreApplication::processEvents();
    QCOMPARE(buttonPaints.paintCount, 0);

    const QPalette savedPalette = qApp->palette();
    const auto restorePalette = qScopeGuard([savedPalette]() { qApp->setPalette(savedPalette); });
    for (const bool dark : {true, false, true}) {
        QPalette palette = savedPalette;
        const QColor foreground = dark ? QColor(239, 240, 241) : QColor(35, 38, 41);
        const QColor disabledForeground = dark ? QColor(137, 142, 148) : QColor(109, 115, 121);
        palette.setColor(QPalette::Window, dark ? QColor(35, 38, 41) : QColor(239, 240, 241));
        palette.setColor(QPalette::ButtonText, foreground);
        palette.setColor(QPalette::WindowText, foreground);
        palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabledForeground);
        qApp->setPalette(palette);
        QCoreApplication::processEvents();

        std::array<QImage, 2> stateIcons;
        const bool initialPaused = window.samplingPaused_;
        for (const bool paused : {initialPaused, !initialPaused}) {
            if (window.samplingPaused_ != paused) {
                window.samplingPaused_ = paused;
                window.updateSamplingControls();
            }
            const QIcon icon = window.pauseButton_->icon();
            stateIcons[paused ? 1 : 0] = icon.pixmap(16, 16).toImage();
            for (const QIcon::Mode mode : {QIcon::Normal, QIcon::Active, QIcon::Disabled}) {
                const QImage image = icon.pixmap(QSize(16, 16), mode).toImage();
                const QColor expected = mode == QIcon::Disabled ? disabledForeground : foreground;
                int foregroundPixels = 0;
                for (int pixelY = 0; pixelY < image.height(); ++pixelY) {
                    for (int pixelX = 0; pixelX < image.width(); ++pixelX) {
                        const QColor pixel = image.pixelColor(pixelX, pixelY);
                        if (pixel.alpha() < 240) {
                            continue;
                        }
                        ++foregroundPixels;
                        QVERIFY2(std::abs(pixel.red() - expected.red()) <= 1
                                     && std::abs(pixel.green() - expected.green()) <= 1
                                     && std::abs(pixel.blue() - expected.blue()) <= 1,
                                 qPrintable(QStringLiteral("Sampling icon color %1 must follow palette color %2")
                                                .arg(pixel.name(), expected.name())));
                    }
                }
                QVERIFY(foregroundPixels >= 8);
            }
            const qint64 samplingIconKey = window.pauseButton_->icon().cacheKey();
            window.updateSamplingControls();
            QCOMPARE(window.pauseButton_->icon().cacheKey(), samplingIconKey);
            QCOMPARE(window.refreshButton_->icon().cacheKey(), refreshIconKey);
            QCOMPARE(window.refreshButton_->geometry(), refreshGeometry);
        }
        QVERIFY(stateIcons[0] != stateIcons[1]);
    }
}

void GuiSmokeTest::samplingResumeDiscardsPendingManualRefresh()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.abnormalProcessTerminationEnabled_ = ::geteuid() != 0;
    auto snapshot = syntheticSnapshot(1);
    const qint64 pid = std::numeric_limits<qint64>::max();
    snapshot.processes[0].pid = pid;
    window.applySnapshot(snapshot);
    window.setSamplingPaused(true);
    QVERIFY(window.processGrowthSamples_.isEmpty());

    QPromise<memonitor::MemorySnapshot> pending;
    pending.start();
    window.refreshInFlight_ = true;
    window.refreshWatcher_->setFuture(pending.future());
    window.updateSamplingControls();
    QVERIFY(!window.discardRefreshResult_);
    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    const QDateTime pendingTimestamp = snapshot.timestamp;
    bool pendingSampleAccepted = false;
    connect(window.refreshWatcher_, &QFutureWatcher<memonitor::MemorySnapshot>::finished, &window,
        [&window, pendingTimestamp, &pendingSampleAccepted]() {
            pendingSampleAccepted = pendingSampleAccepted || window.latestSnapshot_.timestamp == pendingTimestamp;
        });

    const auto resumedAt = std::chrono::steady_clock::now();
    window.setSamplingPaused(false);
    window.refreshTimer_->stop();
    QVERIFY(window.discardRefreshResult_);
    QVERIFY(window.processGrowthSamples_.isEmpty());
    pending.addResult(snapshot);
    pending.finish();
    QVERIFY(QTest::qWaitFor([&window]() { return !window.refreshInFlight_; }, 5000));
    QVERIFY(!pendingSampleAccepted);
    QVERIFY(window.latestSnapshot_.collectionStartedAt >= resumedAt);
    QVERIFY(!window.processGrowthSamples_.contains(pid));
    QVERIFY(!window.samplingPaused_);
    QVERIFY(!window.discardRefreshResult_);
}

void GuiSmokeTest::historyFitsDarkAndLightPalettes_data()
{
    overviewFitsDarkAndLightPalettes_data();
}

void GuiSmokeTest::historyFitsDarkAndLightPalettes()
{
    QFETCH(bool, dark);
    QFETCH(QSize, windowSize);
    QFETCH(int, pointSize);
    const QString screenshotSuffix = pointSize > 12 ? QStringLiteral("-large-font")
        : pointSize == 10 ? QString() : QStringLiteral("-%1pt").arg(pointSize);
    const QPalette savedPalette = qApp->palette();
    const QFont savedFont = qApp->font();
    const auto restoreAppearance = qScopeGuard([savedPalette, savedFont]() {
        qApp->setPalette(savedPalette);
        qApp->setFont(savedFont);
    });
    QFont font = savedFont;
    font.setPointSize(pointSize);
    qApp->setFont(font);
    QPalette palette = savedPalette;
    const QColor background = dark ? QColor(35, 38, 41) : QColor(239, 240, 241);
    const QColor text = dark ? QColor(239, 240, 241) : QColor(35, 38, 41);
    palette.setColor(QPalette::Window, background);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::Button, background);
    palette.setColor(QPalette::Base, dark ? QColor(27, 30, 32) : QColor(252, 252, 252));
    palette.setColor(QPalette::AlternateBase, dark ? QColor(42, 46, 50) : QColor(247, 247, 247));
    palette.setColor(QPalette::PlaceholderText, dark ? QColor(161, 169, 177) : QColor(98, 104, 110));
    palette.setColor(QPalette::Mid, dark ? QColor(94, 101, 109) : QColor(188, 191, 196));
    palette.setColor(QPalette::Highlight, QColor(61, 174, 233));
    palette.setColor(QPalette::HighlightedText, QColor(Qt::white));
    qApp->setPalette(palette);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(3);
    const QDateTime start = snapshot.timestamp;
    for (int index = 0; index <= 150; ++index) {
        snapshot.timestamp = start.addSecs(index * 2);
        const double wave = std::sin(index / 12.0);
        snapshot.memoryUsedBytes = static_cast<std::uint64_t>((6.0 + wave * 1.3 + index / 40.0)
                                                             * static_cast<double>(kGiB));
        snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes - snapshot.memoryUsedBytes;
        snapshot.memoryInfoComplete = index < 65 || index > 73;
        snapshot.swapUsedBytes = static_cast<std::uint64_t>((8.0 + index / 22.0) * static_cast<double>(kGiB));
        snapshot.swapFreeBytes = snapshot.swapTotalBytes - snapshot.swapUsedBytes;
        window.applySnapshot(snapshot);
    }
    auto* tabs = window.findChild<QTabWidget*>();
    auto* historyScroll = window.findChild<QScrollArea*>(QStringLiteral("historyScroll"));
    QVERIFY(tabs != nullptr && historyScroll != nullptr);
    tabs->setCurrentWidget(historyScroll);
    window.resize(windowSize);
    window.show();
    QCoreApplication::processEvents();
    QCOMPARE(window.size(), windowSize);
    QCOMPARE(window.historyChart_->font().pointSize(), pointSize);
    QVERIFY(window.historyChart_->isVisible());
    auto* historyNote = window.findChild<QLabel*>(QStringLiteral("historyNote"));
    QVERIFY(historyNote != nullptr);
    QVERIFY2(QTest::qWaitFor([&window, historyNote, historyScroll]() {
                 const QRect currentChartBounds(
                     window.historyChart_->mapTo(historyScroll->widget(), QPoint()),
                     window.historyChart_->size());
                 const QRect currentNoteBounds(historyNote->mapTo(historyScroll->widget(), QPoint()),
                                               historyNote->size());
                 return historyScroll->widget()->rect().contains(currentChartBounds)
                     && historyScroll->widget()->rect().contains(currentNoteBounds)
                     && !currentChartBounds.intersects(currentNoteBounds)
                     && historyNote->height() >= historyNote->heightForWidth(historyNote->width());
             }, 1000),
             "The history chart and its complete instructions must fit the scrollable content without overlap.");
    QCOMPARE(historyScroll->horizontalScrollBar()->maximum(), 0);
    QVERIFY(historyScroll->widget()->width() <= historyScroll->viewport()->width());
    if (pointSize <= 12) {
        QVERIFY2(QTest::qWaitFor([historyScroll]() {
            return historyScroll->verticalScrollBar()->maximum() == 0;
        }, 1000), "The history chart must give the heading and complete instructions room without outer scrolling.");
    }
    historyScroll->ensureWidgetVisible(historyNote);
    QCoreApplication::processEvents();
    const QRect noteVisibleBounds(historyNote->mapTo(historyScroll->viewport(), QPoint()), historyNote->size());
    QVERIFY2(historyScroll->viewport()->rect().contains(noteVisibleBounds),
             "The complete history instructions must be reachable by scrolling.");
    historyScroll->verticalScrollBar()->setValue(0);
    QCoreApplication::processEvents();
    const QRectF plot = window.historyChart_->plotRect();
    QVERIFY(plot.width() > 200.0);
    QVERIFY(plot.height() > 100.0);
    QVERIFY(QRectF(window.historyChart_->rect()).contains(plot));
    const auto* current = &window.historyChart_->samples_.constLast();
    QVERIFY(current->memoryValid);
    QVERIFY(current->swapValid);
    const auto summary = window.historyChart_->summaryLayout(window.historyChart_->width());
    QCOMPARE(QString(summary.series.at(0).detail)
                 .replace(QChar::Nbsp, QLatin1Char(' '))
                 .replace(QLatin1Char('\n'), QLatin1Char(' ')),
             QStringLiteral("9.7 GiB / 16.0 GiB"));
    QCOMPARE(QString(summary.series.at(1).detail)
                 .replace(QChar::Nbsp, QLatin1Char(' '))
                 .replace(QLatin1Char('\n'), QLatin1Char(' ')),
             QStringLiteral("14.8 GiB / 32.0 GiB"));
    for (const auto& reading : summary.series) {
        QVERIFY(QRectF(window.historyChart_->rect()).contains(reading.detailBounds));
        QVERIFY(reading.detailBounds.bottom() < plot.top());
    }
    const QPointF hoverPoint(plot.right(), plot.center().y());
    const QPoint hoverPointInContent = window.historyChart_->mapTo(historyScroll->widget(), hoverPoint.toPoint());
    historyScroll->ensureVisible(hoverPointInContent.x(), hoverPointInContent.y());
    QCoreApplication::processEvents();
    QVERIFY(historyScroll->viewport()->rect().contains(
        window.historyChart_->mapTo(historyScroll->viewport(), hoverPoint.toPoint())));
    QMouseEvent hoverEvent(QEvent::MouseMove, hoverPoint, window.historyChart_->mapToGlobal(hoverPoint),
                           Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(window.historyChart_, &hoverEvent);
    QVERIFY(window.historyChart_->hoveredSample_ >= 0);
    QCOMPARE(window.historyChart_->samples_.at(window.historyChart_->hoveredSample_).timestamp, current->timestamp);
    window.historyChart_->leaveEvent(nullptr);
    window.historyChart_->setFocus();
    QCoreApplication::processEvents();
    QVERIFY(window.historyChart_->hasFocus());
    QCOMPARE(window.historyChart_->focusPolicy(), Qt::StrongFocus);
    QTest::keyClick(window.historyChart_, Qt::Key_Left);
    QCOMPARE(window.historyChart_->hoveredSample_, window.historyChart_->samples_.size() - 1);
    QTest::keyClick(window.historyChart_, Qt::Key_Right);
    QCOMPARE(window.historyChart_->hoveredSample_, window.historyChart_->samples_.size() - 1);
    QVERIFY(window.historyChart_->accessibleDescription().contains(QStringLiteral("选中采样")));
    window.historyChart_->leaveEvent(nullptr);
    QCOMPARE(window.historyChart_->hoveredSample_, window.historyChart_->samples_.size() - 1);
    QVERIFY(window.historyChart_->accessibleDescription().contains(QStringLiteral("选中采样")));
    QTest::keyClick(window.historyChart_, Qt::Key_Left);
    QCOMPARE(window.historyChart_->hoveredSample_, window.historyChart_->samples_.size() - 2);
    QTest::keyClick(window.historyChart_, Qt::Key_Home);
    QCOMPARE(window.historyChart_->hoveredSample_, qsizetype{0});
    QTest::keyClick(window.historyChart_, Qt::Key_End);
    QCOMPARE(window.historyChart_->hoveredSample_, window.historyChart_->samples_.size() - 1);
    const QDateTime selectedTimestamp = window.historyChart_->samples_.at(window.historyChart_->hoveredSample_).timestamp;
    snapshot.timestamp = selectedTimestamp.addSecs(2);
    window.historyChart_->appendSnapshot(snapshot, 2000);
    QCOMPARE(window.historyChart_->samples_.at(window.historyChart_->hoveredSample_).timestamp, selectedTimestamp);
    const QPixmap rendered = window.grab();
    QVERIFY(!rendered.isNull());
    const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
    if (!screenshotRoot.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshotRoot));
        const QString filename = QStringLiteral("history-%1-%2x%3%4.png")
                                     .arg(dark ? QStringLiteral("dark") : QStringLiteral("light"))
                                     .arg(windowSize.width()).arg(windowSize.height())
                                     .arg(screenshotSuffix);
        QVERIFY(rendered.save(QDir(screenshotRoot).filePath(filename)));
    }
    QVERIFY(QToolTip::isVisible());
    tabs->setCurrentIndex(0);
    QVERIFY(QTest::qWaitFor([]() { return !QToolTip::isVisible(); }, 1000));
    tabs->setCurrentWidget(historyScroll);
    window.historyChart_->setFocus();
    QTest::keyClick(window.historyChart_, Qt::Key_End);
    QVERIFY(QToolTip::isVisible());
    window.hide();
    QVERIFY(QTest::qWaitFor([]() { return !QToolTip::isVisible(); }, 1000));
}

void GuiSmokeTest::savedProcessScopeFiltersSnapshotAndKeepsSearch()
{
    QSettings savedSettings(QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
    savedSettings.setValue(QStringLiteral("defaultProcessScope"), 1);
    savedSettings.sync();
    QCOMPARE(savedSettings.status(), QSettings::NoError);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    QCOMPARE(window.defaultProcessScope_, 1);
    auto snapshot = syntheticSnapshot(3);
    for (auto& process : snapshot.processes) {
        process.ppid = -1;
    }
    snapshot.processes[0].name = QStringLiteral("fixture-owned-target");
    snapshot.processes[1].name = QStringLiteral("fixture-owned-other");
    snapshot.processes[2].name = QStringLiteral("fixture-foreign-user");
    snapshot.processes[2].uid = snapshot.processes.at(0).uid == 0 ? std::uint64_t{1} : std::uint64_t{0};
    snapshot.processes[2].userName = QStringLiteral("fixture-other-user");
    window.applySnapshot(snapshot);
    QTreeWidget* tree = window.processTree_;
    QCOMPARE(tree->topLevelItemCount(), 1);
    QVERIFY(findProcess(tree, snapshot.processes.at(2).pid) != nullptr);
    window.showProcessDetails(snapshot.processes.at(2).pid, snapshot.processes.at(2).startTimeTicks, false);
    QCOMPARE(window.processDetails_.size(), 1);
    const QString foreignIdentity = QStringLiteral("%1:%2")
        .arg(snapshot.processes.at(2).pid).arg(snapshot.processes.at(2).startTimeTicks);
    QPointer<memonitor::ProcessDetailsDialog> foreignDialog = window.processDetails_.value(foreignIdentity);
    QVERIFY(foreignDialog != nullptr);

    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    bool scopeSaved = false;
    QTimer::singleShot(0, &window, [&scopeSaved]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        auto* scope = dialog->findChild<QComboBox*>(QStringLiteral("defaultProcessScopeSetting"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        if (scope == nullptr || scope->findData(0) < 0 || buttons == nullptr
            || buttons->button(QDialogButtonBox::Ok) == nullptr) {
            dialog->reject();
            return;
        }
        scope->setCurrentIndex(scope->findData(0));
        scopeSaved = true;
        buttons->button(QDialogButtonBox::Ok)->click();
    });
    modalTimeout.start(2000);
    window.showSettings();
    modalTimeout.stop();
    QVERIFY(scopeSaved);
    QCOMPARE(window.defaultProcessScope_, 0);
    QVERIFY(window.processDetails_.isEmpty());
    QVERIFY(foreignDialog == nullptr);
    QCOMPARE(tree->topLevelItemCount(), 1);
    QVERIFY(findProcess(tree, snapshot.processes.at(2).pid) == nullptr);
    savedSettings.sync();
    QCOMPARE(savedSettings.status(), QSettings::NoError);
    QCOMPARE(savedSettings.value(QStringLiteral("defaultProcessScope")).toInt(), 0);

    QTreeWidgetItem* target = findProcess(tree, snapshot.processes.at(0).pid);
    QTreeWidgetItem* other = findProcess(tree, snapshot.processes.at(1).pid);
    QVERIFY(target != nullptr);
    QVERIFY(other != nullptr);
    window.processFilter_->setText(snapshot.processes.at(0).name);
    QVERIFY(!target->isHidden());
    QVERIFY(other->isHidden());
    window.processFilter_->setText(snapshot.processes.at(2).name);
    QVERIFY(target->isHidden());
    QVERIFY(other->isHidden());
    QVERIFY(findProcess(tree, snapshot.processes.at(2).pid) == nullptr);
    window.processFilter_->clear();
    QVERIFY(!target->isHidden());
    QVERIFY(!other->isHidden());
    QCOMPARE(tree->topLevelItemCount(), 1);
}

void GuiSmokeTest::filteredAncestorsAppearOnlyForBackgroundHierarchy()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.defaultProcessScope_ = 0;
    auto snapshot = syntheticSnapshot(2);
    auto& parent = snapshot.processes[0];
    auto& child = snapshot.processes[1];
    parent.uid = static_cast<std::uint64_t>(::getuid()) == 0 ? std::uint64_t{1} : std::uint64_t{0};
    parent.userName = QStringLiteral("fixture-other-user");
    parent.command = QStringLiteral("fixture --foreign-parent-search-marker");
    child.ppid = parent.pid;
    window.windows_ = {syntheticWindow(child.pid)};
    window.applySnapshot(snapshot);

    QCOMPARE(window.processTree_->topLevelItemCount(), 1);
    QCOMPARE(window.processTree_->topLevelItem(0)->text(0), syntheticWindow(child.pid).title);
    QVERIFY(findProcess(window.processTree_, parent.pid) == nullptr);

    window.windows_.clear();
    window.applySnapshot(snapshot);
    QCOMPARE(window.processTree_->topLevelItemCount(), 1);
    QTreeWidgetItem* backgroundGroup = window.processTree_->topLevelItem(0);
    QCOMPARE(backgroundGroup->text(0), QStringLiteral("后台与未关联应用进程"));
    QTreeWidgetItem* parentItem = findProcess(window.processTree_, parent.pid);
    QTreeWidgetItem* childItem = findProcess(window.processTree_, child.pid);
    QVERIFY(parentItem != nullptr);
    QVERIFY(childItem != nullptr);
    QCOMPARE(parentItem->parent(), backgroundGroup);
    QCOMPARE(childItem->parent(), parentItem);
    QCOMPARE(parentItem->text(0), QStringLiteral("范围外父进程"));
    QVERIFY(parentItem->icon(0).isNull());
    QVERIFY(parentItem->text(2).isEmpty());
    QVERIFY(!parentItem->data(2, Qt::UserRole).isValid());
    QVERIFY(!parentItem->data(3, Qt::UserRole).isValid());
    QVERIFY(!parentItem->data(4, Qt::UserRole).isValid());
    QCOMPARE(parentItem->text(5), QStringLiteral("范围外"));
    QVERIFY(parentItem->toolTip(5).isEmpty());

    window.show();
    QCoreApplication::processEvents();
    const QRect parentRect = window.processTree_->visualItemRect(parentItem);
    QVERIFY(!parentRect.isEmpty());
    bool filteredParentMenuOpened = false;
    QStringList filteredParentActions;
    QTimer menuTimeout;
    menuTimeout.setSingleShot(true);
    connect(&menuTimeout, &QTimer::timeout, &window, []() {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            menu->close();
        }
    });
    QTimer::singleShot(0, &window, [&]() {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu == nullptr) {
            return;
        }
        filteredParentMenuOpened = true;
        for (const QAction* action : menu->actions()) {
            if (!action->isSeparator()) {
                filteredParentActions.push_back(action->text());
            }
        }
        menu->close();
    });
    menuTimeout.start(2000);
    window.showProcessContextMenu(parentRect.center());
    menuTimeout.stop();
    QVERIFY(filteredParentMenuOpened);
    QCOMPARE(filteredParentActions, QStringList{QStringLiteral("复制 PID")});
    window.showProcessDetails(parent.pid, parent.startTimeTicks, false);
    QVERIFY(window.processDetails_.isEmpty());

    const QPersistentModelIndex parentIndex(window.processTree_->indexFromItem(parentItem));
    window.defaultProcessScope_ = 1;
    window.applyProcessFilter();
    window.processFilter_->setText(QStringLiteral("foreign-parent-search-marker"));
    QVERIFY(!parentItem->isHidden());
    QVERIFY(parentItem->toolTip(0).contains(QStringLiteral("foreign-parent-search-marker")));
    QVERIFY(parentItem->toolTip(5).contains(QStringLiteral("foreign-parent-search-marker")));
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 0 个应用"));
    window.defaultProcessScope_ = 0;
    window.applyProcessFilter();
    QVERIFY(parentIndex.isValid());
    QCOMPARE(QPersistentModelIndex(window.processTree_->indexFromItem(parentItem)), parentIndex);
    QVERIFY(parentItem->isHidden());
    QVERIFY(!parentItem->toolTip(0).contains(QStringLiteral("foreign-parent-search-marker")));
    QVERIFY(parentItem->toolTip(5).isEmpty());
    QVERIFY(backgroundGroup->isHidden());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 0 个进程 · 0 个应用"));
    window.defaultProcessScope_ = 1;
    window.applyProcessFilter();
    QVERIFY(!parentItem->isHidden());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 0 个应用"));
    window.defaultProcessScope_ = 0;
    window.processFilter_->clear();

    window.windows_ = {syntheticWindow(child.pid)};
    window.applySnapshot(snapshot);
    QCOMPARE(window.processTree_->topLevelItemCount(), 1);
    QCOMPARE(window.processTree_->topLevelItem(0)->text(0), syntheticWindow(child.pid).title);
    QVERIFY(findProcess(window.processTree_, parent.pid) == nullptr);
}

void GuiSmokeTest::processAccountingSummaryComparesScopesAndSystemUsage()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(3);
    for (auto& process : snapshot.processes) {
        process.ppid = -1;
    }
    snapshot.processes[0].pssBytes = 512 * kKiB;
    snapshot.processes[1].pssBytes = 1024 * kKiB;
    snapshot.processes[2].pssBytes = 2 * kMiB;
    snapshot.processes[2].uid = snapshot.processes.at(0).uid == 0 ? std::uint64_t{1} : std::uint64_t{0};
    snapshot.processes[2].pssExact = false;
    snapshot.processes[2].approximate = true;
    snapshot.processesSkipped = 1;
    snapshot.memoryUsedBytes = 512 * kKiB + 1024 * kKiB + 2 * kMiB + 10 * kMiB;
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes - snapshot.memoryUsedBytes;

    window.windows_ = {syntheticWindow(snapshot.processes.at(0).pid)};
    window.applySnapshot(snapshot);
    QCOMPARE(window.processAccountingLabel_->text(),
             QStringLiteral("范围 PSS 1.50 MiB · 系统 13.5 MiB"));
    QCOMPARE(window.processAccountingLabel_->accessibleDescription(),
             QStringLiteral("当前范围 PSS 1.50 MiB · 全部已读进程 PSS ≈ 3.50 MiB · 与系统估算占用差额 ≈ 10.0 MiB"));
    QVERIFY(window.processTree_->isColumnHidden(5));
    QVERIFY(window.processAccountingLabel_->toolTip().contains(QStringLiteral("口径不同")));
    QVERIFY(window.processAccountingLabel_->toolTip().contains(QStringLiteral("1 个进程的 PSS 使用 RSS 近似值")));
    QVERIFY(window.processAccountingLabel_->toolTip().contains(QStringLiteral("1 个进程在本轮读取时跳过")));
    QCOMPARE(window.processTree_->topLevelItemCount(), 2);
    std::uint64_t displayedScopePss = 0;
    for (int index = 0; index < window.processTree_->topLevelItemCount(); ++index) {
        displayedScopePss += window.processTree_->topLevelItem(index)->data(2, Qt::UserRole).toULongLong();
    }
    QCOMPARE(displayedScopePss, std::uint64_t(1536 * kKiB));

    window.defaultProcessScope_ = 1;
    window.applyProcessFilter();
    QCOMPARE(window.processAccountingLabel_->text(),
             QStringLiteral("范围 PSS ≈ 3.50 MiB · 系统 13.5 MiB"));
    QCOMPARE(window.processAccountingLabel_->accessibleDescription(),
             QStringLiteral("当前范围 PSS ≈ 3.50 MiB · 全部已读进程 PSS ≈ 3.50 MiB · 与系统估算占用差额 ≈ 10.0 MiB"));
    displayedScopePss = 0;
    for (int index = 0; index < window.processTree_->topLevelItemCount(); ++index) {
        displayedScopePss += window.processTree_->topLevelItem(index)->data(2, Qt::UserRole).toULongLong();
    }
    QCOMPARE(displayedScopePss, std::uint64_t(3584 * kKiB));

    snapshot.memoryUsedBytes = 1536 * kKiB;
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes - snapshot.memoryUsedBytes;
    window.applySnapshot(snapshot);
    QVERIFY(window.processAccountingLabel_->accessibleDescription().endsWith(QStringLiteral("进程 PSS 超出系统估算 ≈ 2.00 MiB")));
    window.show();
    window.resize(1120, 760);
    QCoreApplication::processEvents();
    QVERIFY(!window.processTree_->isColumnHidden(5));
    for (const int scope : {0, 2, 1}) {
        window.defaultProcessScope_ = scope;
        window.applyProcessFilter();
        QCOMPARE(window.processTree_->isColumnHidden(5), scope == 0);
        window.resize(800, 600);
        QCoreApplication::processEvents();
        QVERIFY(window.processTree_->isColumnHidden(5));
        window.resize(1120, 760);
        QCoreApplication::processEvents();
        QCOMPARE(window.processTree_->isColumnHidden(5), scope == 0);
    }
}

void GuiSmokeTest::processTreeDisplaysUnreadableUserIdentity()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.defaultProcessScope_ = 1;
    auto snapshot = syntheticSnapshot(1);
    auto& process = snapshot.processes[0];
    process.uid = std::numeric_limits<std::uint64_t>::max();
    process.userName = QStringLiteral("stale-user-name");
    process.ppid = -1;
    window.windows_ = {syntheticWindow(process.pid)};
    window.applySnapshot(snapshot);
    window.show();
    QCoreApplication::processEvents();

    QTreeWidgetItem* processItem = findProcess(window.processTree_, process.pid);
    QVERIFY(processItem != nullptr);
    QCOMPARE(processItem->text(5), QStringLiteral("UID 不可读"));
    QVERIFY(processItem->toolTip(5).contains(QStringLiteral("UID 不可读")));
    QVERIFY(!processItem->toolTip(5).contains(QStringLiteral("stale-user-name")));
    QCOMPARE(processItem->parent()->text(5), QStringLiteral("UID 不可读"));
    QVERIFY(processItem->parent()->toolTip(5).contains(QStringLiteral("1 个进程的 UID 不可读")));

    window.processFilter_->setText(QStringLiteral("UID 不可读"));
    QVERIFY(!processItem->isHidden());
    QVERIFY(!processItem->parent()->isHidden());
    QVERIFY(!window.processEmptyLabel_->isVisible());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 1 个应用"));

    window.processFilter_->setText(QString::number(std::numeric_limits<std::uint64_t>::max()));
    QVERIFY(processItem->isHidden());
    QVERIFY(processItem->parent()->isHidden());
    QVERIFY(window.processEmptyLabel_->isVisible());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 0 个进程 · 0 个应用"));

    window.processFilter_->clear();
    window.windows_.clear();
    window.applySnapshot(snapshot);
    QCOMPARE(processItem->text(5), QStringLiteral("UID 不可读"));
    QCOMPARE(processItem->parent()->text(0), QStringLiteral("后台与未关联应用进程"));
    QCOMPARE(processItem->parent()->text(5), QStringLiteral("UID 不可读"));
    QVERIFY(processItem->parent()->toolTip(5).contains(QStringLiteral("1 个进程的 UID 不可读")));
    window.processFilter_->setText(QStringLiteral("UID 不可读"));
    QVERIFY(!processItem->isHidden());
    QVERIFY(!processItem->parent()->isHidden());
    QVERIFY(!window.processEmptyLabel_->isVisible());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 0 个应用"));
}

void GuiSmokeTest::processSummaryRowsShowAllUsers()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.defaultProcessScope_ = 1;
    auto snapshot = syntheticSnapshot(5);
    snapshot.processes[0].ppid = -1;
    snapshot.processes[1].ppid = snapshot.processes[0].pid;
    snapshot.processes[2].ppid = -1;
    snapshot.processes[3].ppid = -1;
    snapshot.processes[1].uid = snapshot.processes[0].uid + 1;
    snapshot.processes[1].userName = QStringLiteral("fixture-app-child-user-%1");
    snapshot.processes[2].userName = QStringLiteral("fixture-background-user-a");
    snapshot.processes[3].uid = snapshot.processes[2].uid + 1;
    snapshot.processes[3].userName = QStringLiteral("fixture-background-user-b-%2");
    snapshot.processes[4].ppid = snapshot.processes[0].pid;
    snapshot.processes[4].uid = std::numeric_limits<std::uint64_t>::max();
    snapshot.processes[4].userName.clear();
    window.windows_ = {syntheticWindow(snapshot.processes[0].pid)};
    window.applySnapshot(snapshot);

    QTreeWidgetItem* application = findProcess(window.processTree_, snapshot.processes[0].pid)->parent();
    QVERIFY(application != nullptr);
    QCOMPARE(application->text(5), QStringLiteral("2 个可读 UID，1 个不可读"));
    QVERIFY(application->toolTip(5).contains(QStringLiteral("gui-fixture-user")));
    QVERIFY(application->toolTip(5).contains(QStringLiteral("fixture-app-child-user")));
    QVERIFY(application->toolTip(5).contains(QStringLiteral("1 个进程的 UID 不可读")));
    QVERIFY(application->toolTip(5).contains(QStringLiteral("UID %1").arg(snapshot.processes[0].uid)));
    const QString applicationUser = snapshot.processes.at(1).userName + QStringLiteral(" · UID ")
        + QString::number(snapshot.processes.at(1).uid);
    QVERIFY(application->toolTip(5).contains(applicationUser.toHtmlEscaped()));

    QTreeWidgetItem* background = nullptr;
    for (int index = 0; index < window.processTree_->topLevelItemCount(); ++index) {
        auto* item = window.processTree_->topLevelItem(index);
        if (item->text(0) == QStringLiteral("后台与未关联应用进程")) {
            background = item;
            break;
        }
    }
    QVERIFY(background != nullptr);
    QCOMPARE(background->text(5), QStringLiteral("多个用户（2）"));
    QVERIFY(background->toolTip(5).contains(QStringLiteral("fixture-background-user-a")));
    QVERIFY(background->toolTip(5).contains(QStringLiteral("fixture-background-user-b")));
    const QString backgroundUser = snapshot.processes.at(3).userName + QStringLiteral(" · UID ")
        + QString::number(snapshot.processes.at(3).uid);
    QVERIFY(background->toolTip(5).contains(backgroundUser.toHtmlEscaped()));

    window.processFilter_->setText(QStringLiteral("fixture-app-child-user"));
    QVERIFY(!application->isHidden());
    QVERIFY(!findProcess(window.processTree_, snapshot.processes[1].pid)->isHidden());
    QVERIFY(background->isHidden());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 1 个应用"));

    window.processFilter_->setText(QStringLiteral("fixture-background-user-b"));
    QVERIFY(application->isHidden());
    QVERIFY(!background->isHidden());
    QVERIFY(!findProcess(window.processTree_, snapshot.processes[3].pid)->isHidden());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 0 个应用"));
}

void GuiSmokeTest::processSummaryUserTooltipIsBounded()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.defaultProcessScope_ = 1;
    auto snapshot = syntheticSnapshot(24);
    const std::uint64_t baseUid = snapshot.processes.constFirst().uid;
    for (int index = 0; index < snapshot.processes.size(); ++index) {
        auto& process = snapshot.processes[index];
        process.uid = baseUid + static_cast<std::uint64_t>(index);
        process.userName = QStringLiteral("fixture-user-%1").arg(index, 2, 10, QLatin1Char('0'));
        process.ppid = index == 0 ? -1 : snapshot.processes.constFirst().pid;
    }
    window.windows_ = {syntheticWindow(snapshot.processes.constFirst().pid)};
    window.applySnapshot(snapshot);

    QTreeWidgetItem* owner = findProcess(window.processTree_, snapshot.processes.constFirst().pid);
    QVERIFY(owner != nullptr);
    QTreeWidgetItem* application = owner->parent();
    QVERIFY(application != nullptr);
    QCOMPARE(application->text(5), QStringLiteral("多个用户（24）"));
    QVERIFY(application->toolTip(5).contains(QStringLiteral("fixture-user-00")));
    QVERIFY(application->toolTip(5).contains(QStringLiteral("fixture-user-19")));
    QVERIFY(!application->toolTip(5).contains(QStringLiteral("fixture-user-20")));
    QVERIFY(application->toolTip(5).contains(QStringLiteral("另有 4 个 UID")));
}

void GuiSmokeTest::searchEmptyStateAndKeyboardNavigation()
{
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.show();
    window.activateWindow();
    auto snapshot = syntheticSnapshot(2);
    const QVector<memonitor::ProcessMemory> searchableProcesses = snapshot.processes;
    const std::uint64_t currentUid = static_cast<std::uint64_t>(::getuid());
    snapshot.processes[0].uid = currentUid == std::numeric_limits<std::uint64_t>::max()
        ? 0 : currentUid + 1;
    snapshot.processes[1].name = QStringLiteral("fixture-search-target");
    snapshot.processes[1].userName = QStringLiteral("fixture-search-user");
    snapshot.processes[1].executable = QStringLiteral("/opt/fixture-search-executable/bin/tool");
    snapshot.processes[1].command = QStringLiteral("fixture --payload ")
        + QString(8192, QLatin1Char('x')) + QStringLiteral(" --marker=long-command-tail");
    window.applySnapshot(snapshot);
    QVERIFY(!window.processEmptyLabel_->isVisible());
    QCOMPARE(window.processScopeLabel_->text(), QStringLiteral("我的进程"));
    QCOMPARE(window.processFilter_->placeholderText(), QStringLiteral("搜索名称、PID 或路径"));
    QVERIFY(window.processFilter_->toolTip().contains(QStringLiteral("可执行文件路径")));
    QCOMPARE(window.processFilter_->accessibleName(), QStringLiteral("搜索应用和进程"));
    QCOMPARE(window.processFilter_->accessibleDescription(), window.processFilter_->toolTip());
    for (const QString& field : {QStringLiteral("进程名"), QStringLiteral("PID"), QStringLiteral("UID"),
                                 QStringLiteral("用户名"), QStringLiteral("命令行"), QStringLiteral("可执行文件路径"),
                                 QStringLiteral("应用名"), QStringLiteral("窗口标题")}) {
        QVERIFY(window.processFilter_->accessibleDescription().contains(field));
    }
    QVERIFY(window.processFilter_->accessibleDescription().contains(QStringLiteral("Ctrl+F")));
    QVERIFY(window.processFilter_->accessibleDescription().contains(QStringLiteral("Esc")));
    QVERIFY(window.processFilter_->accessibleDescription().contains(QStringLiteral("Enter")));
    QVERIFY(window.processFilter_->accessibleDescription().contains(QStringLiteral("向下键")));

    QTreeWidgetItem* commandMatch = findProcess(window.processTree_, snapshot.processes.at(1).pid);
    QVERIFY(commandMatch != nullptr);
    QVERIFY(commandMatch->toolTip(0).contains(QStringLiteral("long-command-tail")));
    QVERIFY(commandMatch->toolTip(5).contains(QStringLiteral("long-command-tail")));
    QVERIFY(commandMatch->QTreeWidgetItem::data(0, Qt::ToolTipRole).toString().isEmpty());
    QVERIFY(commandMatch->QTreeWidgetItem::data(5, Qt::ToolTipRole).toString().isEmpty());
    QVERIFY(!commandMatch->data(0, kProcessFilterMatchRole).toBool());
    const QStringList fieldFilters{QStringLiteral("FIXTURE-SEARCH-TARGET"),
                                   QString::number(snapshot.processes.at(1).pid),
                                   QString::number(snapshot.processes.at(1).uid),
                                   QStringLiteral("FIXTURE-SEARCH-USER"),
                                   QStringLiteral("FIXTURE-SEARCH-EXECUTABLE"),
                                   QStringLiteral("LONG-COMMAND-TAIL")};
    for (const QString& filter : fieldFilters) {
        window.processFilter_->setText(filter);
        QVERIFY(!commandMatch->isHidden());
        QVERIFY(commandMatch->data(0, kProcessFilterMatchRole).toBool());
        QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 0 个应用"));
    }
    for (const Qt::Key key : {Qt::Key_Return, Qt::Key_Enter, Qt::Key_Down}) {
        window.processTree_->setCurrentItem(commandMatch->parent());
        window.processFilter_->setFocus();
        QCoreApplication::processEvents();
        QVERIFY(window.processFilter_->hasFocus());
        QTest::keyClick(window.processFilter_, key);
        QVERIFY(window.processTree_->hasFocus());
        QCOMPARE(window.processTree_->currentItem(), commandMatch);
        QVERIFY(commandMatch->isSelected());
        QVERIFY(window.processDetails_.isEmpty());
        QTest::keyClick(window.processTree_, Qt::Key_F, Qt::ControlModifier);
        QVERIFY(window.processFilter_->hasFocus());
        QCOMPARE(window.processFilter_->selectedText(), window.processFilter_->text());
    }
    window.processTree_->setCurrentItem(commandMatch->parent());
    window.processFilter_->setFocus();
    QCoreApplication::processEvents();
    QTest::keyClick(window.processFilter_, Qt::Key_Enter, Qt::KeypadModifier);
    QVERIFY(window.processTree_->hasFocus());
    QCOMPARE(window.processTree_->currentItem(), commandMatch);
    QVERIFY(commandMatch->isSelected());
    QVERIFY(window.processDetails_.isEmpty());
    for (const auto& [key, modifiers] : {std::pair{Qt::Key_Return, Qt::ControlModifier},
                                         std::pair{Qt::Key_Down, Qt::AltModifier}}) {
        window.processTree_->setCurrentItem(commandMatch->parent());
        window.processFilter_->setFocus();
        QCoreApplication::processEvents();
        QTest::keyClick(window.processFilter_, key, modifiers);
        QVERIFY(window.processFilter_->hasFocus());
        QCOMPARE(window.processTree_->currentItem(), commandMatch->parent());
        QVERIFY(window.processDetails_.isEmpty());
    }
    window.processFilter_->clear();
    window.processFilter_->setFocus();
    QCoreApplication::processEvents();
    QTest::keyClick(window.processFilter_, Qt::Key_Down);
    QVERIFY(window.processTree_->hasFocus());
    QCOMPARE(window.processTree_->currentItem(), window.processTree_->topLevelItem(0));
    QVERIFY(window.processDetails_.isEmpty());
    window.processFilter_->setText(QStringLiteral("long-command-tail"));
    QVERIFY(!commandMatch->isHidden());
    QVERIFY(commandMatch->data(0, kProcessFilterMatchRole).metaType() == QMetaType::fromType<bool>());
    QVERIFY(commandMatch->data(0, kProcessFilterMatchRole).toBool());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 0 个应用"));
    snapshot.processes[1].command += QStringLiteral("-updated");
    window.applySnapshot(snapshot);
    QVERIFY(commandMatch->toolTip(0).contains(QStringLiteral("long-command-tail-updated")));
    QVERIFY(commandMatch->toolTip(5).contains(QStringLiteral("long-command-tail-updated")));
    QVERIFY(commandMatch->QTreeWidgetItem::data(0, Qt::ToolTipRole).toString().isEmpty());
    QVERIFY(commandMatch->QTreeWidgetItem::data(5, Qt::ToolTipRole).toString().isEmpty());
    window.processFilter_->setText(QStringLiteral("long-command-tail-updated"));
    QVERIFY(!commandMatch->isHidden());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 0 个应用"));
    window.processFilter_->setText(QStringLiteral("  "));
    QVERIFY(!commandMatch->data(0, kProcessFilterMatchRole).toBool());
    window.processFilter_->clear();
    QVERIFY(!commandMatch->data(0, kProcessFilterMatchRole).toBool());

    window.processFilter_->setText(QStringLiteral("fixture-that-does-not-exist"));
    QVERIFY(!commandMatch->data(0, kProcessFilterMatchRole).toBool());
    QVERIFY(window.processEmptyLabel_->isVisible());
    QVERIFY(window.processEmptyLabel_->text().contains(QStringLiteral("没有匹配")));
    for (const Qt::Key key : {Qt::Key_Return, Qt::Key_Enter, Qt::Key_Down}) {
        window.processFilter_->setFocus();
        QTest::keyClick(window.processFilter_, key);
        QVERIFY(window.processFilter_->hasFocus());
        QVERIFY(window.processDetails_.isEmpty());
    }
    for (int index = 0; index < window.processTree_->topLevelItemCount(); ++index) {
        QVERIFY(window.processTree_->topLevelItem(index)->isHidden());
    }

    auto* tabs = window.findChild<QTabWidget*>();
    QVERIFY(tabs != nullptr);
    tabs->setCurrentIndex(1);
    QCoreApplication::processEvents();
    QTest::keyClick(&window, Qt::Key_F, Qt::ControlModifier);
    QCOMPARE(tabs->currentIndex(), 0);
    QCoreApplication::processEvents();
    QVERIFY(window.processFilter_->hasFocus());
    QCOMPARE(window.processFilter_->selectedText(), window.processFilter_->text());
    QTest::keyClick(window.processFilter_, Qt::Key_Escape);
    QVERIFY(window.processFilter_->text().isEmpty());
    QVERIFY(!window.processEmptyLabel_->isVisible());

    window.processFilter_->setText(QStringLiteral("fixture-that-does-not-exist"));
    tabs->setCurrentIndex(1);
    auto* zramScroll = window.findChild<QScrollArea*>(QStringLiteral("zramScroll"));
    QVERIFY(zramScroll != nullptr);
    zramScroll->setFocus();
    QCoreApplication::processEvents();
    QVERIFY(zramScroll->hasFocus());
    QTest::keyClick(zramScroll, Qt::Key_Escape);
    QCOMPARE(window.processFilter_->text(), QStringLiteral("fixture-that-does-not-exist"));

    tabs->setCurrentIndex(0);
    window.processTree_->setFocus();
    QCoreApplication::processEvents();
    QVERIFY(window.processTree_->hasFocus());
    QVERIFY(window.processEmptyLabel_->isVisible());
    QTest::keyClick(window.processTree_, Qt::Key_Escape);
    QVERIFY(window.processFilter_->text().isEmpty());
    QVERIFY(!window.processEmptyLabel_->isVisible());
    QVERIFY(window.processTree_->hasFocus());

    snapshot.processes.clear();
    window.applySnapshot(snapshot);
    QVERIFY(window.processEmptyLabel_->isVisible());
    QVERIFY(window.processEmptyLabel_->text().contains(QStringLiteral("当前范围")));
    window.defaultProcessScope_ = 1;
    window.applyProcessFilter();
    QCOMPARE(window.processScopeLabel_->text(), QStringLiteral("所有进程"));

    snapshot.processes = searchableProcesses;
    window.windows_ = {syntheticWindow(snapshot.processes.at(1).pid)};
    window.applySnapshot(snapshot);
    commandMatch = findProcess(window.processTree_, snapshot.processes.at(1).pid);
    QVERIFY(commandMatch != nullptr);
    window.processFilter_->setText(QStringLiteral("Regression document"));
    QCoreApplication::processEvents();
    QVERIFY(!commandMatch->parent()->isHidden());
    QVERIFY(commandMatch->parent()->data(0, kProcessFilterMatchRole).toBool());
    window.processFilter_->setFocus();
    QCoreApplication::processEvents();
    QTest::keyClick(window.processFilter_, Qt::Key_Down);
    QCOMPARE(window.processTree_->currentItem(), commandMatch->parent());
    QVERIFY(window.processTree_->hasFocus());
    QVERIFY(window.processDetails_.isEmpty());

    QFont largeFont = savedFont;
    largeFont.setPointSize(36);
    qApp->setFont(largeFont);
    snapshot = syntheticSnapshot(96);
    for (memonitor::ProcessMemory& process : snapshot.processes) {
        process.ppid = -1;
    }
    snapshot.processes.last().name = QStringLiteral("keyboard-search-target");
    snapshot.processes.last().command = QStringLiteral("keyboard-search-target");
    window.windows_.clear();
    window.defaultProcessScope_ = 0;
    window.applySnapshot(snapshot);
    window.resize(800, 600);
    auto* processScroll = window.findChild<QScrollArea*>(QStringLiteral("processScroll"));
    QVERIFY(processScroll != nullptr);
    auto* target = findProcess(window.processTree_, snapshot.processes.constLast().pid);
    QVERIFY(target != nullptr);
    QCoreApplication::processEvents();
    tabs->setCurrentWidget(processScroll);
    window.show();
    QCoreApplication::processEvents();
    window.processFilter_->setText(QStringLiteral("keyboard-search-target"));
    window.processFilter_->setFocus();
    QCoreApplication::processEvents();
    QTest::keyClick(window.processFilter_, Qt::Key_Down);
    QCOMPARE(window.processTree_->currentItem(), target);
    QVERIFY(window.processTree_->hasFocus());
    QVERIFY(!window.processTree_->visualItemRect(target).isEmpty());
    processScroll->ensureWidgetVisible(window.processTree_);
    QCoreApplication::processEvents();
    QVERIFY(!window.processTree_->visualItemRect(target).isEmpty());
}

void GuiSmokeTest::processEmptyStateTracksFontAndSizeChanges_data()
{
    QTest::addColumn<QString>("fontTarget");
    QTest::addColumn<bool>("noMatches");
    for (const QString& fontTarget : {QStringLiteral("application"), QStringLiteral("window"),
                                      QStringLiteral("tree")}) {
        QTest::newRow(qPrintable(fontTarget + QStringLiteral("-no-matches"))) << fontTarget << true;
        QTest::newRow(qPrintable(fontTarget + QStringLiteral("-empty-scope"))) << fontTarget << false;
    }
}

void GuiSmokeTest::processEmptyStateTracksFontAndSizeChanges()
{
    QFETCH(QString, fontTarget);
    QFETCH(bool, noMatches);
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    QFont testFont = savedFont;
    testFont.setPointSize(10);
    qApp->setFont(testFont);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    const auto snapshot = syntheticSnapshot(2);
    window.applySnapshot(snapshot);
    window.resize(800, 600);
    window.show();
    auto* scroll = window.findChild<QScrollArea*>(QStringLiteral("processScroll"));
    QVERIFY(scroll != nullptr);
    auto* tree = window.processTree_;
    auto* label = window.processEmptyLabel_;
    if (noMatches) {
        window.processFilter_->setText(QStringLiteral("empty-layout-no-matches"));
    } else {
        window.defaultProcessScope_ = 2;
        window.applyProcessFilter();
    }
    const QString emptyText = label->text();
    QVERIFY(emptyText.contains(noMatches ? QStringLiteral("没有匹配") : QStringLiteral("当前范围")));
    for (const auto& [pointSize, windowWidth] : std::array<std::pair<int, int>, 6>{{
             {10, 800}, {18, 800}, {26, 800}, {26, 1120}, {18, 800}, {10, 800}}}) {
        testFont.setPointSize(pointSize);
        if (fontTarget == QStringLiteral("application")) {
            qApp->setFont(testFont);
        } else if (fontTarget == QStringLiteral("window")) {
            window.setFont(testFont);
        } else {
            tree->setFont(testFont);
        }
        window.resize(windowWidth, 600);
        QCoreApplication::processEvents();
        QVERIFY(label->isVisible());
        QCOMPARE(label->text(), emptyText);
        QCOMPARE(label->font().pointSize(), pointSize);
        QVERIFY(QTest::qWaitFor([scroll, tree]() {
            scroll->ensureWidgetVisible(tree, 0, 0);
            return scroll->viewport()->rect().contains(
                QRect(tree->mapTo(scroll->viewport(), QPoint()), tree->size()));
        }, 1000));
        const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
        if (!screenshotRoot.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshotRoot));
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("process-empty-%1-%2-%3pt-%4px.png")
                    .arg(fontTarget, noMatches ? QStringLiteral("search") : QStringLiteral("scope"))
                    .arg(pointSize).arg(windowWidth))));
        }
        QVERIFY2(QTest::qWaitFor([tree, label]() {
            return label->height() >= label->heightForWidth(label->width())
                && tree->viewport()->rect().contains(label->geometry());
        }, 1000), qPrintable(QStringLiteral("%1: label %2x%3 needs %4, viewport %5x%6")
                                .arg(label->text()).arg(label->width()).arg(label->height())
                                .arg(label->heightForWidth(label->width()))
                                .arg(tree->viewport()->width()).arg(tree->viewport()->height())));
        window.processFilter_->clear();
        window.defaultProcessScope_ = 0;
        window.applyProcessFilter();
        QVERIFY(label->isHidden());
        QCOMPARE(tree->minimumHeight(), 120);
        if (noMatches) {
            window.processFilter_->setText(QStringLiteral("empty-layout-no-matches"));
        } else {
            window.defaultProcessScope_ = 2;
            window.applyProcessFilter();
        }
    }
}

void GuiSmokeTest::processShortcutsIgnoreHiddenRows_data()
{
    QTest::addColumn<bool>("hideAncestor");
    QTest::newRow("filtered-row") << false;
    QTest::newRow("hidden-ancestor") << true;
}

void GuiSmokeTest::processShortcutsIgnoreHiddenRows()
{
    QFETCH(bool, hideAncestor);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    const auto snapshot = syntheticSnapshot(2);
    window.applySnapshot(snapshot);
    window.show();
    window.activateWindow();
    auto* tree = window.processTree_;
    QTreeWidgetItem* item = findProcess(tree, snapshot.processes.at(1).pid);
    QVERIFY(item != nullptr);
    QTreeWidgetItem* parent = item->parent();
    QVERIFY(parent != nullptr);
    for (QTreeWidgetItem* ancestor = parent; ancestor != nullptr; ancestor = ancestor->parent()) {
        ancestor->setExpanded(true);
    }
    tree->setCurrentItem(item);
    if (hideAncestor) {
        parent->setHidden(true);
        QVERIFY(!item->isHidden());
    } else {
        window.processFilter_->setText(QStringLiteral("fixture-that-does-not-exist"));
        QVERIFY(item->isHidden());
    }
    tree->setFocus();
    QCoreApplication::processEvents();
    QVERIFY(tree->hasFocus());
    QCOMPARE(tree->currentItem(), item);
    QApplication::clipboard()->setText(QStringLiteral("unchanged clipboard"));
    QTest::keyClick(tree, Qt::Key_C, Qt::ControlModifier);
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("unchanged clipboard"));
    QTest::keyClick(tree, Qt::Key_Return);
    QVERIFY(window.processDetails_.isEmpty());

    if (hideAncestor) {
        parent->setHidden(false);
    } else {
        window.processFilter_->clear();
    }
    QCOMPARE(tree->currentItem(), item);
    tree->setColumnHidden(2, true);
    QTest::keyClick(tree, Qt::Key_C, Qt::ControlModifier);
    QStringList cells;
    for (int column = 0; column < tree->columnCount(); ++column) {
        cells.push_back(item->text(column));
    }
    QCOMPARE(QApplication::clipboard()->text(), cells.join(QLatin1Char('\t')));
    QTest::keyClick(tree, Qt::Key_Return);
    QCOMPARE(window.processDetails_.size(), 1);
    const QString identity = QStringLiteral("%1:%2")
                                 .arg(snapshot.processes.at(1).pid)
                                 .arg(snapshot.processes.at(1).startTimeTicks);
    QVERIFY(window.processDetails_.contains(identity));
}

void GuiSmokeTest::backgroundGroupSearchShowsMembersAndMatchesSummary()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.defaultProcessScope_ = 0;
    auto snapshot = syntheticSnapshot(4);
    snapshot.processes[0].ppid = -1;
    snapshot.processes[0].executable = QStringLiteral("/opt/application-executable-only/bin/tool");
    snapshot.processes[0].command = QStringLiteral("fixture --application-command-only");
    snapshot.processes[0].startTimeTicks = 9876543210ULL;
    snapshot.processes[1].ppid = snapshot.processes[3].pid;
    snapshot.processes[2].ppid = snapshot.processes[1].pid;
    snapshot.processes[2].executable = QStringLiteral("/opt/background-executable-only/bin/tool");
    snapshot.processes[2].command = QStringLiteral("fixture --background-command-only");
    snapshot.processes[3].ppid = -1;
    snapshot.processes[3].uid = snapshot.processes[0].uid + 1;
    window.windows_ = {syntheticWindow(snapshot.processes[0].pid)};
    window.applySnapshot(snapshot);

    QTreeWidgetItem* applicationOwner = findProcess(window.processTree_, snapshot.processes[0].pid);
    QTreeWidgetItem* backgroundRoot = findProcess(window.processTree_, snapshot.processes[1].pid);
    QTreeWidgetItem* backgroundChild = findProcess(window.processTree_, snapshot.processes[2].pid);
    QTreeWidgetItem* filteredAncestor = findProcess(window.processTree_, snapshot.processes[3].pid);
    QVERIFY(applicationOwner != nullptr && backgroundRoot != nullptr);
    QVERIFY(backgroundChild != nullptr && filteredAncestor != nullptr);
    QTreeWidgetItem* application = applicationOwner->parent();
    QTreeWidgetItem* background = filteredAncestor->parent();
    QVERIFY(application != nullptr && background != nullptr);
    QCOMPARE(background->text(0), QStringLiteral("后台与未关联应用进程"));
    QCOMPARE(filteredAncestor->text(0), QStringLiteral("范围外父进程"));

    window.processFilter_->setText(QStringLiteral("未关联应用"));
    QVERIFY(application->isHidden());
    QVERIFY(applicationOwner->isHidden());
    QVERIFY(!background->isHidden());
    QVERIFY(!filteredAncestor->isHidden());
    QVERIFY(!backgroundRoot->isHidden());
    QVERIFY(!backgroundChild->isHidden());
    QVERIFY(window.processEmptyLabel_->isHidden());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 2 个进程 · 0 个应用"));

    for (const QString& filter : {QStringLiteral("background-executable-only"), QStringLiteral("background-command-only")}) {
        window.processFilter_->setText(filter);
        QVERIFY(application->isHidden());
        QVERIFY(!background->isHidden());
        QVERIFY(!backgroundRoot->isHidden());
        QVERIFY(!backgroundChild->isHidden());
        QVERIFY(window.processEmptyLabel_->isHidden());
        QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 0 个应用"));
    }

    for (const QString& filter : {QStringLiteral("application-executable-only"), QStringLiteral("application-command-only")}) {
        window.processFilter_->setText(filter);
        QVERIFY(!application->isHidden());
        QVERIFY(!applicationOwner->isHidden());
        QVERIFY(background->isHidden());
        QVERIFY(window.processEmptyLabel_->isHidden());
        QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 1 个应用"));
    }

    for (const QString& filter : {QStringLiteral("window-process:"), QStringLiteral("9876543210")}) {
        window.processFilter_->setText(filter);
        QVERIFY(application->isHidden());
        QVERIFY(applicationOwner->isHidden());
        QVERIFY(background->isHidden());
        QVERIFY(!window.processEmptyLabel_->isHidden());
        QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 0 个进程 · 0 个应用"));
    }
}

void GuiSmokeTest::processTreeSearchHandlesDeepChains()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(512);
    for (int index = 1; index < snapshot.processes.size(); ++index) {
        snapshot.processes[index].ppid = snapshot.processes.at(index - 1).pid;
    }
    snapshot.processes.last().name = QStringLiteral("deep-chain-search-target");
    window.windows_ = {syntheticWindow(snapshot.processes.constFirst().pid)};
    window.applySnapshot(snapshot);

    QTreeWidgetItem* root = findProcess(window.processTree_, snapshot.processes.constFirst().pid);
    QTreeWidgetItem* target = findProcess(window.processTree_, snapshot.processes.constLast().pid);
    QVERIFY(root != nullptr);
    QVERIFY(target != nullptr);
    QCOMPARE(window.processTree_->topLevelItemCount(), 1);
    QCOMPARE(window.processTree_->topLevelItem(0)->text(1), QStringLiteral("512 个进程"));
    QCOMPARE(root->parent(), window.processTree_->topLevelItem(0));
    const bool originalRootExpanded = root->isExpanded();
    window.processFilter_->setText(QStringLiteral("deep-chain-search-target"));
    QVERIFY(!root->isHidden());
    QVERIFY(!target->isHidden());
    QVERIFY(root->isExpanded());

    window.processFilter_->setText(QStringLiteral("no-matching-deep-chain-process"));
    QVERIFY(root->isHidden());
    QVERIFY(target->isHidden());
    window.processFilter_->clear();
    for (const QTreeWidgetItem* item : std::as_const(window.processItems_)) {
        QVERIFY(!item->isHidden());
    }
    QCOMPARE(root->isExpanded(), originalRootExpanded);
    QVERIFY(window.expansionBeforeSearch_.isEmpty());
    window.updateProcessTree(snapshot);
    for (const QTreeWidgetItem* item : std::as_const(window.processItems_)) {
        QVERIFY(!item->isHidden());
    }
    QCOMPARE(root->isExpanded(), originalRootExpanded);
}
