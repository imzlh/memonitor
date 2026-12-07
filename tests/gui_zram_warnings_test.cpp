#include "gui_test_support.h"

#include <QAbstractItemDelegate>
#include <QAccessible>
#include <QHeaderView>
#include <QPromise>
#include <QStyleOptionViewItem>
#include <QStackedWidget>
#include <QToolButton>

#include <cerrno>
#include <cstring>
#include <fcntl.h>

class NotificationReceiver final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")

public:
    struct Notification {
        QString application;
        uint replacesId;
        QString icon;
        QStringList actions;
        QVariantMap hints;
        int timeout;
    };

    QStringList receivedBodies;
    QStringList receivedSummaries;
    QVector<Notification> receivedNotifications;

public slots:
    uint Notify(const QString& application, uint replacesId, const QString& icon,
                const QString& summary, const QString& body,
                const QStringList& actions, const QVariantMap& hints, int timeout)
    {
        receivedSummaries.push_back(summary);
        receivedBodies.push_back(body);
        receivedNotifications.push_back({application, replacesId, icon, actions, hints, timeout});
        return static_cast<uint>(receivedBodies.size());
    }
};

class NotificationReceiverWithoutIntrospection final : public QDBusVirtualObject {
public:
    mutable int introspectionCalls = 0;
    QVector<QDBusMessage> notifications;
    bool deferReplies = false;

    QString introspect(const QString&) const override
    {
        ++introspectionCalls;
        return QString();
    }

    bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override
    {
        if (message.interface() == QStringLiteral("org.freedesktop.DBus.Introspectable")
            && message.member() == QStringLiteral("Introspect")) {
            ++introspectionCalls;
            connection.send(message.createErrorReply(QStringLiteral("org.freedesktop.DBus.Error.UnknownMethod"),
                                                       QStringLiteral("Introspection is unavailable")));
            return true;
        }
        if (message.interface() != QStringLiteral("org.freedesktop.Notifications")
            || message.member() != QStringLiteral("Notify")) {
            return false;
        }
        notifications.push_back(message);
        if (message.isReplyRequired() && !deferReplies) {
            connection.send(message.createReply(QVariant::fromValue<uint>(1)));
        }
        return true;
    }
};

void GuiSmokeTest::zramRefreshKeepsDeviceSelectionAndClearsEmptySpan()
{
    memonitor::MainWindow window(nullptr, false);
    QCOMPARE(window.zramTable_->accessibleDescription(), QStringLiteral("正在等待第一次内存采样。"));
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    window.applySnapshot(snapshot);
    QCOMPARE(window.zramTable_->columnSpan(0, 0), 7);
    QCOMPARE(window.zramTable_->accessibleName(), QStringLiteral("zram 设备统计"));
    QVERIFY(window.zramTable_->accessibleDescription().contains(QStringLiteral("没有检测到 zram 设备")));

    memonitor::ZramDevice first;
    first.name = QStringLiteral("zram0");
    first.compressionAlgorithm = QStringLiteral("zstd");
    first.statisticsReadable = true;
    first.diskSizeBytes = 32 * kGiB;
    first.diskSizeReadable = true;
    first.originalDataBytes = 8 * kGiB;
    first.compressedDataBytes = 2 * kGiB;
    first.memoryUsedBytes = 3 * kGiB;
    auto second = first;
    second.name = QStringLiteral("zram1");
    snapshot.zramDevices = {first, second};
    window.applySnapshot(snapshot);
    QCOMPARE(window.zramTable_->columnSpan(0, 0), 1);
    QCOMPARE(window.zramTable_->rowCount(), 2);
    QCOMPARE(window.zramSummaryLabel_->text(), QStringLiteral("2/2 个设备占用可读"));
    QVERIFY(window.zramTable_->accessibleDescription().startsWith(
        QStringLiteral("已检测到 2 个 zram 设备，全部设备的占用统计均可读。")));
    QVERIFY(window.zramTable_->accessibleDescription().contains(
        QStringLiteral("容量、算法、RAM 限额与写失败计数独立读取")));
    window.zramTable_->setCurrentCell(1, 5);
    const QPersistentModelIndex selectedIndex(window.zramTable_->model()->index(1, 0));
    QSignalSpy resetSpy(window.zramTable_->model(), &QAbstractItemModel::modelReset);
    snapshot.zramDevices[1].memoryUsedBytes += 4096;
    window.applySnapshot(snapshot);
    QVERIFY(selectedIndex.isValid());
    QCOMPARE(window.zramTable_->currentRow(), 1);
    QCOMPARE(window.zramTable_->currentColumn(), 5);
    QCOMPARE(window.zramTable_->item(window.zramTable_->currentRow(), 0)->text(), QStringLiteral("zram1"));
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(window.zramTable_->item(1, 5)->data(Qt::UserRole).toULongLong(), second.memoryUsedBytes + 4096);
    std::swap(snapshot.zramDevices[0], snapshot.zramDevices[1]);
    window.applySnapshot(snapshot);
    QCOMPARE(window.zramTable_->currentRow(), 0);
    QCOMPARE(window.zramTable_->currentColumn(), 5);
    QCOMPARE(window.zramTable_->item(window.zramTable_->currentRow(), 0)->text(), QStringLiteral("zram1"));
    QCOMPARE(window.zramTable_->currentItem()->data(Qt::UserRole).toULongLong(), second.memoryUsedBytes + 4096);

    window.zramTable_->clearSelection();
    std::swap(snapshot.zramDevices[0], snapshot.zramDevices[1]);
    window.applySnapshot(snapshot);
    QCOMPARE(window.zramTable_->currentRow(), 1);
    QCOMPARE(window.zramTable_->currentColumn(), 5);
    QCOMPARE(window.zramTable_->item(1, 0)->text(), QStringLiteral("zram1"));
    QVERIFY(window.zramTable_->selectedItems().isEmpty());

    window.zramTable_->selectRow(0);
    window.zramTable_->setCurrentCell(1, 5, QItemSelectionModel::NoUpdate);
    std::swap(snapshot.zramDevices[0], snapshot.zramDevices[1]);
    window.applySnapshot(snapshot);
    QCOMPARE(window.zramTable_->currentRow(), 0);
    QCOMPARE(window.zramTable_->currentColumn(), 5);
    const QModelIndexList selectedRows = window.zramTable_->selectionModel()->selectedRows();
    QCOMPARE(selectedRows.size(), 1);
    QCOMPARE(selectedRows.constFirst().data().toString(), QStringLiteral("zram0"));
    window.zramTable_->selectRow(0);
    window.zramTable_->setCurrentCell(0, 5);

    snapshot.zramDevices.removeFirst();
    window.applySnapshot(snapshot);
    QVERIFY(window.zramTable_->selectedItems().isEmpty());
    QVERIFY(window.zramTable_->currentItem() == nullptr);
    snapshot.zramDevices.clear();
    window.applySnapshot(snapshot);
    QCOMPARE(window.zramTable_->columnSpan(0, 0), 7);
    snapshot.zramDevices = {first};
    window.applySnapshot(snapshot);
    QCOMPARE(window.zramTable_->columnSpan(0, 0), 1);
    QCOMPARE(window.zramTable_->item(0, 0)->text(), QStringLiteral("zram0"));
    QCOMPARE(window.zramTable_->item(0, 6)->text(), QStringLiteral("4.00×"));

    auto unreadable = first;
    unreadable.name = QStringLiteral("zram1");
    unreadable.statisticsReadable = false;
    snapshot.zramDevices.push_back(unreadable);
    window.applySnapshot(snapshot);
    QCOMPARE(window.zramSummaryLabel_->text(), QStringLiteral("1/2 个设备占用可读"));
    QVERIFY(window.zramTable_->accessibleDescription().startsWith(
        QStringLiteral("检测到 2 个 zram 设备，其中 1 个占用统计可读、1 个不可读。不可读设备的统计项已标明。")));
    QCOMPARE(window.zramTable_->item(1, 3)->text(), QStringLiteral("不可读"));
    window.zramTable_->setCurrentCell(0, 0);
    snapshot.zramDevices.clear();
    window.applySnapshot(snapshot);
    QVERIFY(window.zramTable_->currentItem() == nullptr);
    QVERIFY(window.zramTable_->selectedItems().isEmpty());
    QVERIFY(window.zramSummaryLabel_->toolTip().isEmpty());
}

void GuiSmokeTest::zramCardsMirrorTableSelectionAfterResize()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    memonitor::ZramDevice first;
    first.name = QStringLiteral("zram0");
    first.compressionAlgorithm = QStringLiteral("lz4");
    first.diskSizeBytes = 8 * kGiB;
    first.diskSizeReadable = true;
    first.statisticsReadable = true;
    first.originalDataBytes = 4 * kGiB;
    first.compressedDataBytes = 2 * kGiB;
    first.memoryUsedBytes = kGiB;
    auto second = first;
    second.name = QStringLiteral("zram1");
    second.compressionAlgorithm = QStringLiteral("zstd");
    snapshot.zramDevices = {first, second};
    window.applySnapshot(snapshot);
    auto* tabs = window.findChild<QTabWidget*>();
    auto* zramScroll = window.findChild<QScrollArea*>(QStringLiteral("zramScroll"));
    QVERIFY(tabs != nullptr && zramScroll != nullptr);
    tabs->setCurrentWidget(zramScroll);
    window.resize(1800, 760);
    window.show();
    QCoreApplication::processEvents();
    QVERIFY(QTest::qWaitFor([&window]() { return window.zramPresentation_->currentIndex() == 0; }, 1000));

    window.zramTable_->selectRow(1);
    window.setSamplingPaused(true);
    window.resize(800, 600);
    QVERIFY(QTest::qWaitFor([&window]() {
        return window.zramPresentation_->currentIndex() == 1;
    }, 1000));
    QVERIFY(window.zramCardHeadings_.value(QStringLiteral("zram1"))->isChecked());
    QVERIFY(!window.zramCardHeadings_.value(QStringLiteral("zram0"))->isChecked());
    window.zramTable_->selectRow(0);
    QVERIFY(window.zramCardHeadings_.value(QStringLiteral("zram0"))->isChecked());
    QVERIFY(!window.zramCardHeadings_.value(QStringLiteral("zram1"))->isChecked());
    window.zramCardHeadings_.value(QStringLiteral("zram1"))->click();
    QCOMPARE(window.zramTable_->currentRow(), 1);
    QCOMPARE(window.zramTable_->selectionModel()->selectedRows().constFirst().data().toString(),
             QStringLiteral("zram1"));
    QVERIFY(!window.zramCardHeadings_.value(QStringLiteral("zram0"))->isChecked());
    QVERIFY(window.zramCardHeadings_.value(QStringLiteral("zram1"))->isChecked());
    window.zramTable_->clearSelection();
    QVERIFY(!window.zramCardHeadings_.value(QStringLiteral("zram0"))->isChecked());
    QVERIFY(!window.zramCardHeadings_.value(QStringLiteral("zram1"))->isChecked());
}

void GuiSmokeTest::zramEmptyStateVisibleInCardView_data()
{
    QTest::addColumn<int>("fontSize");
    QTest::newRow("default-font") << 10;
    QTest::newRow("large-font") << 26;
}

void GuiSmokeTest::zramEmptyStateVisibleInCardView()
{
    QFETCH(int, fontSize);
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    QFont testFont = savedFont;
    testFont.setPointSize(fontSize);
    qApp->setFont(testFont);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    memonitor::ZramDevice device;
    device.name = QStringLiteral("zram0");
    device.compressionAlgorithm = QStringLiteral("zstd");
    device.diskSizeBytes = 32 * kGiB;
    device.diskSizeReadable = true;
    device.statisticsReadable = true;
    snapshot.zramDevices = {device};
    window.applySnapshot(snapshot);
    auto* table = window.zramTable_;
    auto* presentation = window.zramPresentation_;
    auto* tabs = window.findChild<QTabWidget*>();
    auto* scroll = window.findChild<QScrollArea*>(QStringLiteral("zramScroll"));
    QVERIFY(tabs != nullptr && scroll != nullptr);
    tabs->setCurrentWidget(scroll);
    window.resize(800, 600);
    window.show();
    QCoreApplication::processEvents();
    QVERIFY(QTest::qWaitFor([presentation]() { return presentation->currentIndex() == 1; }, 1000));

    snapshot.zramDevices.clear();
    window.applySnapshot(snapshot);
    QCoreApplication::processEvents();
    const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
    if (!screenshotRoot.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshotRoot));
        QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
            QStringLiteral("zram-empty-cards-%1pt.png").arg(fontSize))));
    }
    QCOMPARE(table->item(0, 0)->text(), QStringLiteral("未检测到 zram 设备"));
    QVERIFY(QTest::qWaitFor([windowPtr = &window]() {
        return windowPtr->zramCardsEmptyLabel_->isVisible();
    }, 1000));
    QVERIFY(window.zramCardsEmptyLabel_->accessibleDescription().contains(QStringLiteral("没有检测到 zram 设备")));
}

void GuiSmokeTest::zramNumericColumnsKeepAlignmentAcrossReadabilityChanges()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    memonitor::ZramDevice device;
    device.name = QStringLiteral("zram0");
    device.originalDataBytes = 8 * kGiB;
    device.compressedDataBytes = 2 * kGiB;
    device.memoryUsedBytes = 3 * kGiB;
    for (const bool readable : {false, true, false, true}) {
        device.statisticsReadable = readable;
        device.diskSizeBytes = readable ? 32 * kGiB : 0;
        device.diskSizeReadable = readable;
        snapshot.zramDevices = {device};
        window.applySnapshot(snapshot);
        QCOMPARE(window.zramTable_->rowCount(), 1);
        for (int column = 0; column < window.zramTable_->columnCount(); ++column) {
            const auto* item = window.zramTable_->item(0, column);
            QVERIFY(item != nullptr);
            const Qt::Alignment alignment = column < 2 ? Qt::AlignLeft | Qt::AlignVCenter
                                                       : Qt::AlignRight | Qt::AlignVCenter;
            QCOMPARE(item->textAlignment(), alignment);
            if (column >= 2 && column <= 5) {
                QCOMPARE(item->data(Qt::UserRole).isValid(), readable);
                if (!readable) {
                    QCOMPARE(item->text(), QStringLiteral("不可读"));
                }
            }
        }
        QCOMPARE(window.zramTable_->item(0, 6)->text(),
                 readable ? QStringLiteral("4.00×") : QStringLiteral("--"));
    }
}

void GuiSmokeTest::zramRowsTrackFontChanges_data()
{
    QTest::addColumn<bool>("applicationFont");
    QTest::newRow("table-font") << false;
    QTest::newRow("application-font") << true;
}

void GuiSmokeTest::zramRowsTrackFontChanges()
{
    QFETCH(bool, applicationFont);
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    QFont testFont = savedFont;
    testFont.setPointSize(10);
    qApp->setFont(testFont);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    memonitor::ZramDevice device;
    device.name = QStringLiteral("zram0");
    device.compressionAlgorithm = QStringLiteral("zstd");
    device.diskSizeBytes = 32 * kGiB;
    device.diskSizeReadable = true;
    device.statisticsReadable = true;
    device.originalDataBytes = 8 * kGiB;
    device.compressedDataBytes = 2 * kGiB;
    device.memoryUsedBytes = 3 * kGiB;
    auto unreadable = device;
    unreadable.name = QStringLiteral("zram1");
    unreadable.statisticsReadable = false;
    snapshot.zramDevices = {device, unreadable};
    window.applySnapshot(snapshot);
    auto* table = window.zramTable_;
    auto* presentation = window.zramPresentation_;
    auto* tabs = window.findChild<QTabWidget*>();
    QVERIFY(tabs != nullptr);
    auto* scroll = window.findChild<QScrollArea*>(QStringLiteral("zramScroll"));
    auto* note = window.findChild<QLabel*>(QStringLiteral("zramNote"));
    auto* title = window.findChild<QLabel*>(QStringLiteral("zramTitle"));
    QVERIFY(scroll != nullptr && note != nullptr && title != nullptr && presentation != nullptr);
    QVERIFY(scroll->widget() != nullptr);
    tabs->setCurrentWidget(scroll);
    table->setCurrentCell(0, 5);
    const QPersistentModelIndex selectedIndex(table->model()->index(0, 5));
    QSignalSpy resetSpy(table->model(), &QAbstractItemModel::modelReset);
    window.resize(1120, 760);
    window.show();
    int initialRowHeight = 0;
    int initialColumnMinimum = 0;
    for (const int fontSize : {10, 26, 10}) {
        testFont.setPointSize(fontSize);
        if (applicationFont) {
            qApp->setFont(testFont);
        } else {
            table->setFont(testFont);
        }
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QCoreApplication::processEvents();
        QStyleOptionViewItem option;
        option.initFrom(table);
        option.font = table->font();
        option.fontMetrics = QFontMetrics(option.font);
        for (int row = 0; row < table->rowCount(); ++row) {
            for (int column = 0; column < table->columnCount(); ++column) {
                const auto index = table->model()->index(row, column);
                const int requiredHeight = table->itemDelegate()->sizeHint(option, index).height();
                QVERIFY2(QTest::qWaitFor([table, row, requiredHeight]() {
                    return table->rowHeight(row) >= requiredHeight;
                }, 1000), qPrintable(QStringLiteral("%1pt row %2 column %3: %4px available, %5px required")
                                       .arg(fontSize).arg(row).arg(column)
                                       .arg(table->rowHeight(row)).arg(requiredHeight)));
            }
        }
        if (initialRowHeight == 0) {
            initialRowHeight = table->rowHeight(0);
        } else if (fontSize == 10) {
            QVERIFY(QTest::qWaitFor([table, initialRowHeight]() {
                return table->rowHeight(0) == initialRowHeight;
            }, 1000));
        }
        QVERIFY(selectedIndex.isValid());
        QCOMPARE(table->currentRow(), 0);
        QCOMPARE(table->currentColumn(), 5);
        QCOMPARE(table->selectionModel()->selectedRows().size(), 1);
        QCOMPARE(resetSpy.count(), 0);
        const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
        if (!screenshotRoot.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshotRoot));
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("zram-rows-%1-%2pt.png")
                    .arg(applicationFont ? QStringLiteral("application") : QStringLiteral("table"))
                    .arg(fontSize))));
        }
        for (const int windowWidth : {1120, 800, 1120}) {
            const QSize windowSize(windowWidth, windowWidth == 800 ? 600 : 760);
            window.resize(windowSize);
            QCoreApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
            QCoreApplication::processEvents();
            QCOMPARE(window.size(), windowSize);
            const bool cardsExpected = table->horizontalHeader()->length() > table->viewport()->width();
            QVERIFY2(QTest::qWaitFor([presentation, cardsExpected]() {
                return presentation->currentIndex() == (cardsExpected ? 1 : 0);
            }, 1000), qPrintable(QStringLiteral("font=%1 width=%2 range=%3 index=%4")
                                     .arg(fontSize).arg(windowWidth)
                                     .arg(table->horizontalScrollBar()->maximum())
                                     .arg(presentation->currentIndex())));
            QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
            QVERIFY(scroll->widget()->width() <= scroll->viewport()->width());
            const QWidget* heading = title->parentWidget();
            QVERIFY2(heading->geometry().top() >= 12, "The page heading needs space below the tabs.");
            QVERIFY2(presentation->geometry().top() - heading->geometry().bottom() - 1 >= 10,
                     "The device heading must not crowd the table.");
            QVERIFY2(note->geometry().top() - presentation->geometry().bottom() - 1 >= 10,
                     "The device list and its explanation need a distinct gap.");
            if (fontSize == 10 && windowWidth == 1120 && !cardsExpected) {
                QCOMPARE(scroll->verticalScrollBar()->maximum(), 0);
            }
            for (auto* label : {title, window.zramSummaryLabel_}) {
                QVERIFY2(label->contentsRect().width() >= label->fontMetrics().horizontalAdvance(label->text()),
                         qPrintable(QStringLiteral("%1pt at %2px, %3: %4px available, %5px required")
                                        .arg(fontSize).arg(windowWidth).arg(label->text())
                                        .arg(label->contentsRect().width())
                                        .arg(label->fontMetrics().horizontalAdvance(label->text()))));
                QVERIFY(label->contentsRect().height() >= label->fontMetrics().height());
                const QRect bounds(label->mapTo(scroll->widget(), QPoint()), label->size());
                QVERIFY(scroll->widget()->rect().contains(bounds));
            }
            QVERIFY(!title->geometry().intersects(window.zramSummaryLabel_->geometry()));
            QVERIFY(note->height() >= note->heightForWidth(note->width()));
            if (!cardsExpected) {
                QVERIFY(table->viewport()->height() >= table->rowHeight(0));
            }
            for (auto* widget : {static_cast<QWidget*>(presentation), static_cast<QWidget*>(note)}) {
                scroll->ensureWidgetVisible(widget);
                QCoreApplication::processEvents();
                const QRect bounds(widget->mapTo(scroll->viewport(), QPoint()), widget->size());
                if (widget == presentation && cardsExpected) {
                    QVERIFY(scroll->viewport()->rect().intersects(bounds));
                } else {
                    QVERIFY(scroll->viewport()->rect().contains(bounds));
                }
            }
            scroll->verticalScrollBar()->setValue(0);
            if (applicationFont && fontSize == 26 && windowWidth == 800) {
                QVERIFY(title->geometry().bottom() < window.zramSummaryLabel_->geometry().top());
            } else {
                QCOMPARE(title->geometry().center().y(), window.zramSummaryLabel_->geometry().center().y());
            }
            if (!screenshotRoot.isEmpty()) {
                QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                    QStringLiteral("zram-header-%1-%2pt-%3x%4.png")
                        .arg(applicationFont ? QStringLiteral("application") : QStringLiteral("table"))
                        .arg(fontSize).arg(windowSize.width()).arg(windowSize.height()))));
            }
            if (cardsExpected) {
                auto* card = window.zramCardWidgets_.value(QStringLiteral("zram0"));
                QVERIFY(card != nullptr && card->isVisible());
                const auto fields = window.zramCardFields_.value(QStringLiteral("zram0"));
                QCOMPARE(fields.size(), 7);
                QCOMPARE(fields.at(0)->text(), QStringLiteral("32.0 GiB"));
                QCOMPARE(fields.at(1)->text(), QStringLiteral("8.00 GiB"));
                QCOMPARE(fields.at(2)->text(), QStringLiteral("2.00 GiB"));
                QCOMPARE(fields.at(3)->text(), QStringLiteral("3.00 GiB"));
                QCOMPARE(fields.at(4)->text(), QStringLiteral("4.00×"));
                QVERIFY(window.zramCardWidgets_.value(QStringLiteral("zram1"))->isVisible());
                QVERIFY(window.zramCardFields_.value(QStringLiteral("zram1")).at(1)->text()
                            == QStringLiteral("不可读"));
            } else {
                for (int column = 0; column < table->columnCount(); ++column) {
                    int requiredWidth = table->horizontalHeader()->sectionSizeHint(column);
                    for (int row = 0; row < table->rowCount(); ++row) {
                        requiredWidth = std::max(requiredWidth,
                            table->itemDelegate()->sizeHint(option, table->model()->index(row, column)).width());
                    }
                    QVERIFY2(QTest::qWaitFor([table, column, requiredWidth]() {
                        return table->columnWidth(column) >= requiredWidth;
                    }, 1000), qPrintable(QStringLiteral("%1pt at %2px, column %3: %4px available, %5px required")
                                           .arg(fontSize).arg(windowWidth).arg(column)
                                           .arg(table->columnWidth(column)).arg(requiredWidth)));
                }
                QCOMPARE(table->horizontalScrollBar()->maximum(), 0);
                const auto lastIndex = table->model()->index(0, table->columnCount() - 1);
                QVERIFY(table->viewport()->rect().contains(table->visualRect(lastIndex)));
            }
        }
        if (initialColumnMinimum == 0) {
            initialColumnMinimum = table->horizontalHeader()->minimumSectionSize();
        } else if (fontSize == 10) {
            QCOMPARE(table->horizontalHeader()->minimumSectionSize(), initialColumnMinimum);
        }
        window.resize(1120, 760);
        QCoreApplication::processEvents();
        const bool wideTableFits = table->horizontalHeader()->length() <= table->viewport()->width();
        QVERIFY(QTest::qWaitFor([presentation, wideTableFits]() {
            return presentation->currentIndex() == (wideTableFits ? 0 : 1);
        }, 1000));
        snapshot.zramDevices[0].memoryUsedBytes += 4096;
        window.applySnapshot(snapshot);
        QCOMPARE(table->currentColumn(), 5);
        QCOMPARE(table->item(0, 5)->data(Qt::UserRole).toULongLong(),
                 snapshot.zramDevices.constFirst().memoryUsedBytes);
    }
    snapshot.zramDevices.clear();
    window.applySnapshot(snapshot);
    testFont.setPointSize(26);
    table->setFont(testFont);
    QCoreApplication::processEvents();
    QStyleOptionViewItem emptyOption;
    emptyOption.initFrom(table);
    emptyOption.font = table->font();
    emptyOption.fontMetrics = QFontMetrics(emptyOption.font);
    const int emptyHeight = table->itemDelegate()->sizeHint(emptyOption, table->model()->index(0, 0)).height();
    QVERIFY(QTest::qWaitFor([table, emptyHeight]() {
        return table->rowHeight(0) >= emptyHeight;
    }, 1000));
    QCOMPARE(table->columnSpan(0, 0), table->columnCount());
    QCOMPARE(table->item(0, 0)->text(), QStringLiteral("未检测到 zram 设备"));
}

void GuiSmokeTest::zramMemoryLimitKeepsIndependentReadability()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    memonitor::ZramDevice device;
    device.name = QStringLiteral("zram0");
    device.statisticsReadable = true;
    device.diskSizeBytes = 32 * kGiB;
    device.diskSizeReadable = true;

    const auto checkLimit = [&]() {
        snapshot.zramDevices = {device};
        window.applySnapshot(snapshot);
        return window.zramTable_->item(0, 0)->toolTip();
    };
    QVERIFY(checkLimit().contains(QStringLiteral("zram RAM 限额：不可读")));
    device.memoryLimitReadable = true;
    QVERIFY(checkLimit().contains(QStringLiteral("zram RAM 限额：未设置")));
    device.memoryLimitBytes = 2 * kGiB;
    QVERIFY(checkLimit().contains(QStringLiteral("zram RAM 限额：2.00 GiB")));
    device.statisticsReadable = false;
    QVERIFY(checkLimit().contains(QStringLiteral("zram RAM 限额：2.00 GiB")));
    QCOMPARE(window.zramTable_->item(0, 3)->text(), QStringLiteral("不可读"));
    device.memoryLimitReadable = false;
    QVERIFY(checkLimit().contains(QStringLiteral("zram RAM 限额：不可读")));
    device.statisticsReadable = true;
    QVERIFY(checkLimit().contains(QStringLiteral("zram RAM 限额：不可读")));
    device.memoryLimitReadable = true;
    device.memoryLimitBytes = 0;
    QVERIFY(checkLimit().contains(QStringLiteral("zram RAM 限额：未设置")));
}

void GuiSmokeTest::zramWriteFailureSummaryKeepsIndependentReadability()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    memonitor::ZramDevice first;
    first.name = QStringLiteral("zram0");
    first.statisticsReadable = true;
    first.diskSizeBytes = 32 * kGiB;
    first.diskSizeReadable = true;
    first.ioStatisticsReadable = true;
    first.failedWrites = 4;
    auto second = first;
    second.name = QStringLiteral("zram1");
    second.ioStatisticsReadable = false;
    second.failedWrites = 999;

    const auto refreshSummary = [&]() {
        snapshot.zramDevices = {first, second};
        window.applySnapshot(snapshot);
        return window.swapDetail_->toolTip();
    };
    QString summary = refreshSummary();
    QCOMPARE(window.swapValue_->text(), QStringLiteral("剩余 24.0 GiB"));
    QCOMPARE(window.swapValue_->toolTip(), summary);
    QVERIFY(summary.contains(QStringLiteral("SwapFree")));
    QVERIFY(summary.contains(QStringLiteral("写失败 4 次（仅已读部分，1/2 个设备 io_stat 可读）")));
    QVERIFY(!summary.contains(QStringLiteral("999")));

    second.ioStatisticsReadable = true;
    second.failedWrites = 2;
    summary = refreshSummary();
    QVERIFY(summary.contains(QStringLiteral("写失败 6 次（2/2 个设备 io_stat 可读）")));
    QVERIFY(!summary.contains(QStringLiteral("仅已读部分")));

    first.failedWrites = 0;
    second.failedWrites = 0;
    QVERIFY(refreshSummary().contains(QStringLiteral("写失败 0 次（2/2 个设备 io_stat 可读）")));
    first.ioStatisticsReadable = false;
    second.ioStatisticsReadable = false;
    summary = refreshSummary();
    QVERIFY(summary.contains(QStringLiteral("写失败不可读（0/2 个设备 io_stat 可读）")));
    QVERIFY(!summary.contains(QStringLiteral("写失败 0 次")));

    first.statisticsReadable = false;
    second.statisticsReadable = false;
    first.ioStatisticsReadable = true;
    first.failedWrites = 4;
    summary = refreshSummary();
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("zram RAM 不可用"));
    QVERIFY(summary.startsWith(
        QStringLiteral("zram RAM 不可用 · 逻辑 不可读 / 64.0 GiB\n交换已用 8.00 GiB / 32.0 GiB · 25.0%\n")));
    QCOMPARE(window.swapValue_->text(), QStringLiteral("剩余 24.0 GiB"));
    QCOMPARE(window.swapValue_->toolTip(), summary);
    QVERIFY(summary.contains(QStringLiteral("zram 设备累计写失败 4 次（仅已读部分，1/2")));
    QVERIFY(summary.contains(QStringLiteral("压缩前数据 不可读，压缩数据 不可读")));

    second.ioStatisticsReadable = true;
    first.failedWrites = std::numeric_limits<std::uint64_t>::max();
    second.failedWrites = 1;
    summary = refreshSummary();
    QVERIFY(summary.contains(QStringLiteral("写失败 至少 18446744073709551615 次")));
    second.failedWrites = 0;
    summary = refreshSummary();
    QVERIFY(summary.contains(QStringLiteral("写失败 18446744073709551615 次")));
    QVERIFY(!summary.contains(QStringLiteral("至少")));

    snapshot.zramDevices.clear();
    window.applySnapshot(snapshot);
    QCOMPARE(window.swapValue_->text(), QStringLiteral("剩余 24.0 GiB"));
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("没有活动 zram 设备"));
    QVERIFY(window.swapDetail_->toolTip().startsWith(
        QStringLiteral("没有活动 zram 设备\n交换已用 8.00 GiB / 32.0 GiB · 25.0%\n")));
    QCOMPARE(window.swapValue_->toolTip(), window.swapDetail_->toolTip());
    QVERIFY(window.swapDetail_->toolTip().contains(QStringLiteral("SwapFree")));
    QVERIFY(!window.swapDetail_->toolTip().contains(QStringLiteral("压缩前数据")));
    QVERIFY(!window.swapDetail_->toolTip().contains(QStringLiteral("mm_stat")));
    QVERIFY(!window.swapDetail_->toolTip().contains(QStringLiteral("写失败")));
}

void GuiSmokeTest::zramCapacityKeepsIndependentReadability()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    memonitor::ZramDevice active;
    active.name = QStringLiteral("zram0");
    active.diskSizeBytes = 32 * kGiB;
    active.diskSizeReadable = true;
    active.statisticsReadable = true;
    active.originalDataBytes = 8 * kGiB;
    active.compressedDataBytes = 2 * kGiB;
    active.memoryUsedBytes = 3 * kGiB;
    memonitor::ZramDevice inactive;
    inactive.name = QStringLiteral("zram1");
    inactive.diskSizeReadable = true;
    inactive.statisticsReadable = true;
    const QString swapSummary = QStringLiteral("\n交换已用 8.00 GiB / 32.0 GiB · 25.0%\n");
    const auto refresh = [&]() {
        snapshot.zramDevices = {active, inactive};
        window.applySnapshot(snapshot);
    };
    refresh();
    QCOMPARE(window.zramTable_->item(1, 2)->text(), QStringLiteral("0 B"));
    QVERIFY(window.zramTable_->item(1, 2)->data(Qt::UserRole).isValid());
    QCOMPARE(window.zramTable_->item(1, 2)->data(Qt::UserRole).toULongLong(), qulonglong(0));
    QCOMPARE(window.memoryChart_->zramCapacityBytes_, 32 * kGiB);
    QCOMPARE(window.swapValue_->text(), QStringLiteral("剩余 24.0 GiB"));
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("zram RAM 3.00 GiB"));
    QVERIFY(window.swapDetail_->toolTip().startsWith(
        QStringLiteral("zram RAM 3.00 GiB · 逻辑 8.00 GiB / 32.0 GiB") + swapSummary));
    QCOMPARE(window.swapDetail_->accessibleName(), QStringLiteral("zram / 交换区 详情：") + window.swapDetail_->text());
    QCOMPARE(window.swapValue_->toolTip(), window.swapDetail_->toolTip());

    active.diskSizeReadable = false;
    refresh();
    QCOMPARE(window.zramTable_->item(0, 2)->text(), QStringLiteral("不可读"));
    QCOMPARE(window.zramSummaryLabel_->text(), QStringLiteral("2/2 个设备占用可读"));
    QVERIFY(window.zramSummaryLabel_->toolTip().contains(QStringLiteral("容量、算法、RAM 限额与写失败计数独立读取")));
    QCOMPARE(window.zramSummaryLabel_->accessibleDescription(), window.zramTable_->accessibleDescription());
    QVERIFY(!window.zramTable_->item(0, 2)->data(Qt::UserRole).isValid());
    QCOMPARE(window.memoryChart_->zramCapacityBytes_, std::uint64_t(0));
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("zram RAM 3.00 GiB"));
    QVERIFY(window.swapDetail_->toolTip().startsWith(
        QStringLiteral("zram RAM 3.00 GiB · 逻辑 8.00 GiB / 容量不可读") + swapSummary));
    QCOMPARE(window.swapValue_->text(), QStringLiteral("剩余 24.0 GiB"));

    active.diskSizeReadable = true;
    refresh();
    QCOMPARE(window.memoryChart_->zramCapacityBytes_, 32 * kGiB);
    QCOMPARE(window.zramTable_->item(0, 2)->data(Qt::UserRole).toULongLong(), qulonglong(32 * kGiB));
    inactive.statisticsReadable = false;
    refresh();
    QCOMPARE(window.zramTable_->item(1, 2)->text(), QStringLiteral("0 B"));
    QCOMPARE(window.zramTable_->item(1, 3)->text(), QStringLiteral("不可读"));
    QVERIFY(!window.memoryChart_->zramStatisticsComplete_);
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("zram RAM 部分 3.00 GiB"));
    QVERIFY(window.swapDetail_->toolTip().startsWith(
        QStringLiteral("zram RAM 部分 3.00 GiB · 逻辑 部分 8.00 GiB / 32.0 GiB") + swapSummary));
    QVERIFY(window.swapDetail_->toolTip().contains(QStringLiteral("压缩前数据 部分 8.00 GiB，压缩数据 部分 2.00 GiB")));
    QVERIFY(window.swapDetail_->toolTip().contains(QStringLiteral("1/2 个 zram 设备 mm_stat 可读")));
    QVERIFY(!window.swapDetail_->toolTip().contains(QStringLiteral("容量不可读")));
    QCOMPARE(window.swapValue_->text(), QStringLiteral("剩余 24.0 GiB"));
    QCOMPARE(window.swapValue_->toolTip(), window.swapDetail_->toolTip());

    active.statisticsReadable = false;
    refresh();
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("zram RAM 不可用"));
    QVERIFY(window.swapDetail_->toolTip().startsWith(
        QStringLiteral("zram RAM 不可用 · 逻辑 不可读 / 32.0 GiB") + swapSummary));
    QVERIFY(window.swapDetail_->toolTip().contains(QStringLiteral("压缩前数据 不可读，压缩数据 不可读")));
    QVERIFY(window.swapDetail_->toolTip().contains(QStringLiteral("0/2 个 zram 设备 mm_stat 可读")));
    QCOMPARE(window.swapValue_->text(), QStringLiteral("剩余 24.0 GiB"));
    QCOMPARE(window.memoryChart_->zramCapacityBytes_, std::uint64_t(0));
    active.diskSizeReadable = false;
    refresh();
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("zram RAM 不可用"));
    QVERIFY(window.swapDetail_->toolTip().startsWith(
        QStringLiteral("zram RAM 不可用 · 逻辑 不可读 / 容量不可读") + swapSummary));

    active.statisticsReadable = true;
    active.diskSizeReadable = true;
    inactive.statisticsReadable = true;
    active.diskSizeBytes = 0;
    active.originalDataBytes = 0;
    active.compressedDataBytes = 0;
    active.memoryUsedBytes = 0;
    refresh();
    QCOMPARE(window.zramTable_->item(0, 2)->text(), QStringLiteral("0 B"));
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("zram RAM 0 B"));
    QVERIFY(window.swapDetail_->toolTip().startsWith(
        QStringLiteral("zram RAM 0 B · 逻辑 0 B / 0 B") + swapSummary));
    QVERIFY(window.memoryChart_->zramStatisticsComplete_);

    snapshot.swapInfoComplete = false;
    refresh();
    QCOMPARE(window.swapValue_->text(), QStringLiteral("--"));
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("zram RAM 0 B"));
    QVERIFY(window.swapDetail_->toolTip().startsWith(
        QStringLiteral("zram RAM 0 B · 逻辑 0 B / 0 B\n无法读取交换区统计\n")));
    QCOMPARE(window.swapValue_->toolTip(), window.swapDetail_->toolTip());
    QVERIFY(window.swapDetail_->toolTip().contains(QStringLiteral("交换区已用 不可用")));
    QVERIFY(!window.swapDetail_->toolTip().contains(QStringLiteral("24.0 GiB")));

    snapshot.swapInfoComplete = true;
    snapshot.swapTotalBytes = 0;
    snapshot.swapUsedBytes = 0;
    snapshot.swapFreeBytes = 0;
    refresh();
    QCOMPARE(window.swapValue_->text(), QStringLiteral("--"));
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("zram RAM 0 B"));
    QVERIFY(window.swapDetail_->toolTip().startsWith(
        QStringLiteral("zram RAM 0 B · 逻辑 0 B / 0 B\n未启用交换区\n")));
    QVERIFY(!window.swapDetail_->toolTip().contains(QStringLiteral("无法读取")));
}

void GuiSmokeTest::refreshIntervalSettingsUseSafeBounds_data()
{
    QTest::addColumn<QVariant>("storedValue");
    QTest::addColumn<int>("expectedInterval");
    QTest::addColumn<QString>("expectedLabel");
    QTest::newRow("missing") << QVariant() << 1500 << QString();
    QTest::newRow("invalid") << QVariant(QStringLiteral("invalid")) << 1500 << QString();
    QTest::newRow("empty") << QVariant(QString()) << 1500 << QString();
    QTest::newRow("minimum") << QVariant(500) << 500 << QString();
    QTest::newRow("below-minimum") << QVariant(499) << 500 << QString();
    QTest::newRow("valid") << QVariant(2500) << 2500 << QString();
    QTest::newRow("subsecond-milliseconds") << QVariant(501) << 501 << QString();
    QTest::newRow("before-one-second") << QVariant(999) << 999 << QString();
    QTest::newRow("after-one-second") << QVariant(1001) << 1001 << QString();
    QTest::newRow("fractional-seconds") << QVariant(1234) << 1234 << QString();
    QTest::newRow("before-maximum") << QVariant(9999) << 9999 << QString();
    QTest::newRow("maximum") << QVariant(10000) << 10000 << QString();
    QTest::newRow("above-maximum") << QVariant(10001) << 10000 << QString();
    QTest::newRow("lowest-integer") << QVariant::fromValue(std::numeric_limits<qlonglong>::min()) << 500
                                    << QString();
    QTest::newRow("highest-integer") << QVariant::fromValue(std::numeric_limits<qlonglong>::max()) << 10000
                                     << QString();
}

void GuiSmokeTest::refreshIntervalSettingsUseSafeBounds()
{
    QFETCH(QVariant, storedValue);
    QFETCH(int, expectedInterval);
    QFETCH(QString, expectedLabel);
    QSettings savedSettings(QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
    if (storedValue.isValid()) {
        savedSettings.setValue(QStringLiteral("refreshIntervalMs"), storedValue);
    } else {
        savedSettings.remove(QStringLiteral("refreshIntervalMs"));
    }
    savedSettings.sync();
    QCOMPARE(savedSettings.status(), QSettings::NoError);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    QCOMPARE(window.refreshIntervalMs_, expectedInterval);
    QCOMPARE(window.refreshTimer_->interval(), expectedInterval);
    QCOMPARE(window.samplingStateLabel_->text(), expectedLabel);
}

void GuiSmokeTest::warningSettingsPersistCancelAndClamp()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    const bool abnormalProtectionAvailable = ::geteuid() != 0;
    QCOMPARE(window.processWarningPercent_, 30);
    QVERIFY(!window.abnormalProcessTerminationEnabled_);
    QCOMPARE(window.abnormalGrowthPercent_, 10);
    QVERIFY(!window.availableMemoryWarningEnabled_);
    QCOMPARE(window.availableMemoryWarningMode_, 0);
    QCOMPARE(window.availableMemoryWarningPercent_, 10);
    QCOMPARE(window.availableMemoryWarningMiB_, 1024);
    window.hasSnapshot_ = false;
    window.warnedProcesses_.insert(QStringLiteral("stale-warning"));
    window.availableMemoryWarningActive_ = true;

    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    bool controlsChecked = false;
    QTimer::singleShot(0, &window, [&controlsChecked, abnormalProtectionAvailable]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        auto rejectOnFailure = qScopeGuard([dialog]() { dialog->reject(); });
        auto* notifications = dialog->findChild<QCheckBox*>(QStringLiteral("notificationsSetting"));
        auto* process = dialog->findChild<QSpinBox*>(QStringLiteral("processWarningPercentSetting"));
        auto* protection = dialog->findChild<QCheckBox*>(QStringLiteral("abnormalProcessTerminationSetting"));
        auto* protectionAvailability = dialog->findChild<QLabel*>(QStringLiteral("abnormalProtectionAvailability"));
        auto* growth = dialog->findChild<QSpinBox*>(QStringLiteral("abnormalGrowthPercentSetting"));
        auto* available = dialog->findChild<QCheckBox*>(QStringLiteral("availableMemoryWarningSetting"));
        auto* mode = dialog->findChild<QComboBox*>(QStringLiteral("availableMemoryWarningModeSetting"));
        auto* percent = dialog->findChild<QSpinBox*>(QStringLiteral("availableMemoryWarningPercentSetting"));
        auto* mib = dialog->findChild<QSpinBox*>(QStringLiteral("availableMemoryWarningMiBSetting"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(notifications != nullptr && process != nullptr && protection != nullptr
                && protectionAvailability != nullptr && growth != nullptr
                && available != nullptr
                && mode != nullptr && percent != nullptr && mib != nullptr && buttons != nullptr);
        QVERIFY(buttons->button(QDialogButtonBox::Ok) != nullptr);
        QCOMPARE(process->minimum(), 1);
        QCOMPARE(process->maximum(), 100);
        QCOMPARE(percent->minimum(), 1);
        QCOMPARE(percent->maximum(), 100);
        QCOMPARE(mib->minimum(), 1);
        QCOMPARE(mib->maximum(), 1048576);
        QVERIFY(!process->isEnabled());
        QCOMPARE(protection->isEnabled(), abnormalProtectionAvailable);
        QCOMPARE(protection->accessibleDescription(), abnormalProtectionAvailable
            ? QStringLiteral("仅普通用户运行时可用。默认关闭；启用后可能向当前用户的异常内存进程发送 SIGKILL。")
            : QStringLiteral("当前以 root 运行，自动结束进程保护不可用。"));
        QVERIFY(!protectionAvailability->isHidden());
        QCOMPARE(protectionAvailability->text(), abnormalProtectionAvailable
            ? QStringLiteral("仅普通用户运行时可用；保护默认关闭，并只处理当前用户的非 root 进程。")
            : QStringLiteral("当前以 root 运行，自动结束进程保护不可用；请以普通用户运行 MemMonitor。"));
        QVERIFY(!growth->isEnabled());
        if (abnormalProtectionAvailable) {
            protection->setChecked(true);
            QVERIFY(growth->isEnabled());
            growth->setValue(25);
        }
        notifications->setChecked(true);
        QVERIFY(process->isEnabled());
        QVERIFY(!percent->isEnabled());
        available->setChecked(true);
        QVERIFY(percent->isEnabled());
        QVERIFY(!percent->isHidden());
        QVERIFY(mib->isHidden());
        mode->setCurrentIndex(mode->findData(1));
        QVERIFY(percent->isHidden());
        QVERIFY(!mib->isHidden());
        process->setValue(45);
        percent->setValue(17);
        mib->setValue(2048);
        QTimer::singleShot(0, QApplication::instance(), []() {
            auto* confirmation = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (confirmation != nullptr) {
                if (auto* accept = confirmation->button(QMessageBox::Ok)) {
                    accept->click();
                }
            }
        });
        controlsChecked = true;
        rejectOnFailure.dismiss();
        buttons->button(QDialogButtonBox::Ok)->click();
    });
    modalTimeout.start(2000);
    window.showSettings();
    modalTimeout.stop();
    QVERIFY(controlsChecked);
    QVERIFY(window.notificationsEnabled_);
    QCOMPARE(window.processWarningPercent_, 45);
    QCOMPARE(window.abnormalProcessTerminationEnabled_, abnormalProtectionAvailable);
    QCOMPARE(window.abnormalGrowthPercent_, abnormalProtectionAvailable ? 25 : 10);
    QVERIFY(window.availableMemoryWarningEnabled_);
    QCOMPARE(window.availableMemoryWarningMode_, 1);
    QCOMPARE(window.availableMemoryWarningPercent_, 17);
    QCOMPARE(window.availableMemoryWarningMiB_, 2048);
    QVERIFY(window.warnedProcesses_.isEmpty());
    QVERIFY(!window.availableMemoryWarningActive_);

    QSettings savedSettings(QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
    savedSettings.sync();
    QCOMPARE(savedSettings.status(), QSettings::NoError);
    QCOMPARE(savedSettings.value(QStringLiteral("processWarningPercent")).toInt(), 45);
    QCOMPARE(savedSettings.value(QStringLiteral("abnormalProcessTerminationEnabled")).toBool(),
             abnormalProtectionAvailable);
    QCOMPARE(savedSettings.value(QStringLiteral("abnormalGrowthPercent")).toInt(),
             abnormalProtectionAvailable ? 25 : 10);
    QVERIFY(savedSettings.value(QStringLiteral("availableMemoryWarningEnabled")).toBool());
    QCOMPARE(savedSettings.value(QStringLiteral("availableMemoryWarningMode")).toInt(), 1);
    QCOMPARE(savedSettings.value(QStringLiteral("availableMemoryWarningPercent")).toInt(), 17);
    QCOMPARE(savedSettings.value(QStringLiteral("availableMemoryWarningMiB")).toInt(), 2048);
    {
        memonitor::MainWindow restored(nullptr, false);
        QVERIFY(restored.notificationsEnabled_);
        restored.notificationsEnabled_ = false;
        stopAutomaticRefresh(restored);
        QCOMPARE(restored.processWarningPercent_, 45);
        QCOMPARE(restored.abnormalProcessTerminationEnabled_, abnormalProtectionAvailable);
        QCOMPARE(restored.abnormalGrowthPercent_, abnormalProtectionAvailable ? 25 : 10);
        QVERIFY(restored.availableMemoryWarningEnabled_);
        QCOMPARE(restored.availableMemoryWarningMode_, 1);
        QCOMPARE(restored.availableMemoryWarningPercent_, 17);
        QCOMPARE(restored.availableMemoryWarningMiB_, 2048);
    }
    QVariantMap settingsBeforeCancel;
    for (const QString& key : savedSettings.allKeys()) {
        settingsBeforeCancel.insert(key, savedSettings.value(key));
    }
    window.warnedProcesses_.insert(QStringLiteral("retained-warning"));
    window.availableMemoryWarningActive_ = true;
    bool cancelled = false;
    QTimer::singleShot(0, &window, [&cancelled]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        const auto rejectOnFailure = qScopeGuard([dialog]() { dialog->reject(); });
        auto* notifications = dialog->findChild<QCheckBox*>(QStringLiteral("notificationsSetting"));
        auto* process = dialog->findChild<QSpinBox*>(QStringLiteral("processWarningPercentSetting"));
        auto* available = dialog->findChild<QCheckBox*>(QStringLiteral("availableMemoryWarningSetting"));
        auto* mode = dialog->findChild<QComboBox*>(QStringLiteral("availableMemoryWarningModeSetting"));
        auto* percent = dialog->findChild<QSpinBox*>(QStringLiteral("availableMemoryWarningPercentSetting"));
        auto* mib = dialog->findChild<QSpinBox*>(QStringLiteral("availableMemoryWarningMiBSetting"));
        QVERIFY(notifications != nullptr && process != nullptr && available != nullptr
                && mode != nullptr && percent != nullptr && mib != nullptr);
        process->setValue(99);
        percent->setValue(1);
        mib->setValue(1048576);
        mode->setCurrentIndex(mode->findData(0));
        available->setChecked(false);
        notifications->setChecked(false);
        cancelled = true;
        dialog->reject();
    });
    modalTimeout.start(2000);
    window.showSettings();
    modalTimeout.stop();
    QVERIFY(cancelled);
    QVERIFY(window.notificationsEnabled_);
    QCOMPARE(window.processWarningPercent_, 45);
    QVERIFY(window.availableMemoryWarningEnabled_);
    QCOMPARE(window.availableMemoryWarningMode_, 1);
    QCOMPARE(window.availableMemoryWarningPercent_, 17);
    QCOMPARE(window.availableMemoryWarningMiB_, 2048);
    QVERIFY(window.warnedProcesses_.contains(QStringLiteral("retained-warning")));
    QVERIFY(window.availableMemoryWarningActive_);
    savedSettings.sync();
    QVariantMap settingsAfterCancel;
    for (const QString& key : savedSettings.allKeys()) {
        settingsAfterCancel.insert(key, savedSettings.value(key));
    }
    QCOMPARE(settingsAfterCancel, settingsBeforeCancel);

    savedSettings.setValue(QStringLiteral("notificationsEnabled"), false);
    savedSettings.setValue(QStringLiteral("processWarningPercent"), -7);
    savedSettings.setValue(QStringLiteral("availableMemoryWarningMode"), 25);
    savedSettings.setValue(QStringLiteral("availableMemoryWarningPercent"), 999);
    savedSettings.setValue(QStringLiteral("availableMemoryWarningMiB"), std::numeric_limits<qlonglong>::max());
    savedSettings.setValue(QStringLiteral("abnormalGrowthPercent"), -7);
    savedSettings.sync();
    QCOMPARE(savedSettings.status(), QSettings::NoError);
    {
        memonitor::MainWindow clamped(nullptr, false);
        stopAutomaticRefresh(clamped);
        QCOMPARE(clamped.processWarningPercent_, 1);
        QCOMPARE(clamped.availableMemoryWarningMode_, 1);
        QCOMPARE(clamped.availableMemoryWarningPercent_, 100);
        QCOMPARE(clamped.availableMemoryWarningMiB_, 1048576);
        QCOMPARE(clamped.abnormalGrowthPercent_, 1);
    }
    savedSettings.setValue(QStringLiteral("processWarningPercent"), 999);
    savedSettings.setValue(QStringLiteral("availableMemoryWarningMode"), -1);
    savedSettings.setValue(QStringLiteral("availableMemoryWarningPercent"), -4);
    savedSettings.setValue(QStringLiteral("availableMemoryWarningMiB"), 0);
    savedSettings.setValue(QStringLiteral("abnormalGrowthPercent"), 999);
    savedSettings.sync();
    {
        memonitor::MainWindow clamped(nullptr, false);
        stopAutomaticRefresh(clamped);
        QCOMPARE(clamped.processWarningPercent_, 100);
        QCOMPARE(clamped.availableMemoryWarningMode_, 0);
        QCOMPARE(clamped.availableMemoryWarningPercent_, 1);
        QCOMPARE(clamped.availableMemoryWarningMiB_, 1);
        QCOMPARE(clamped.abnormalGrowthPercent_, 100);
    }
    for (const QString& key : {QStringLiteral("processWarningPercent"), QStringLiteral("availableMemoryWarningMode"),
                               QStringLiteral("availableMemoryWarningPercent"), QStringLiteral("availableMemoryWarningMiB"),
                               QStringLiteral("abnormalGrowthPercent")}) {
        savedSettings.setValue(key, QStringLiteral("invalid"));
    }
    savedSettings.remove(QStringLiteral("abnormalProcessTerminationEnabled"));
    savedSettings.sync();
    memonitor::MainWindow defaults(nullptr, false);
    stopAutomaticRefresh(defaults);
    QCOMPARE(defaults.processWarningPercent_, 30);
    QCOMPARE(defaults.availableMemoryWarningMode_, 0);
    QCOMPARE(defaults.availableMemoryWarningPercent_, 10);
    QCOMPARE(defaults.availableMemoryWarningMiB_, 1024);
    QCOMPARE(defaults.abnormalGrowthPercent_, 10);
    QVERIFY(!defaults.abnormalProcessTerminationEnabled_);
}

void GuiSmokeTest::availableWarningControlsHaveAccessibleLabels()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    bool inspected = false;
    QTimer::singleShot(0, &window, [&inspected]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog != nullptr);
        const auto closeDialog = qScopeGuard([dialog]() { dialog->reject(); });
        auto* notifications = dialog->findChild<QCheckBox*>(QStringLiteral("notificationsSetting"));
        auto* available = dialog->findChild<QCheckBox*>(QStringLiteral("availableMemoryWarningSetting"));
        auto* percent = dialog->findChild<QSpinBox*>(QStringLiteral("availableMemoryWarningPercentSetting"));
        auto* mib = dialog->findChild<QSpinBox*>(QStringLiteral("availableMemoryWarningMiBSetting"));
        auto* mode = dialog->findChild<QComboBox*>(QStringLiteral("availableMemoryWarningModeSetting"));
        QVERIFY(notifications != nullptr && available != nullptr && percent != nullptr
                && mib != nullptr && mode != nullptr);
        notifications->setChecked(true);
        available->setChecked(true);
        for (const int unit : {0, 1, 0}) {
            mode->setCurrentIndex(mode->findData(unit));
            QCoreApplication::processEvents();
            QWidget* threshold = unit == 0 ? percent : mib;
            QVERIFY(threshold->isVisible());
            QVERIFY(threshold->isEnabled());
            for (QWidget* control : {threshold, static_cast<QWidget*>(mode)}) {
                auto* accessible = QAccessible::queryAccessibleInterface(control);
                QVERIFY(accessible != nullptr);
                const QString name = accessible->text(QAccessible::Name);
                if (control == threshold) {
                    QVERIFY2(name.contains(QStringLiteral("估算可用内存阈值")),
                             qPrintable(QStringLiteral("%1 exposes accessible name '%2'")
                                            .arg(control->objectName(), name)));
                    QVERIFY(name.contains(unit == 0 ? QStringLiteral("百分比") : QStringLiteral("MiB")));
                    const QString description = accessible->text(QAccessible::Description);
                    QVERIFY(description.contains(QStringLiteral("MemAvailable")));
                    QVERIFY(description.contains(QStringLiteral("严格低于")));
                    QVERIFY(description.contains(unit == 0 ? QStringLiteral("物理总内存") : QStringLiteral("MiB")));
                } else {
                    QVERIFY(name == mode->currentText() || name.contains(QStringLiteral("估算可用内存阈值单位")));
                    const QString description = accessible->text(QAccessible::Description);
                    QVERIFY(description.contains(QStringLiteral("估算可用内存告警阈值")));
                    QVERIFY(description.contains(QStringLiteral("物理总内存的百分比")));
                    QVERIFY(description.contains(QStringLiteral("MiB")));
                }
            }
        }
        inspected = true;
    });
    modalTimeout.start(2000);
    window.showSettings();
    modalTimeout.stop();
    QVERIFY(inspected);
}

void GuiSmokeTest::protectionSettingsShortcutKeepsProtectionOptIn_data()
{
    QTest::addColumn<int>("fontSize");
    QTest::newRow("normal-font") << 10;
    QTest::newRow("large-font") << 18;
}

void GuiSmokeTest::protectionSettingsShortcutKeepsProtectionOptIn()
{
    QFETCH(int, fontSize);
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    QFont font = savedFont;
    font.setPointSize(fontSize);
    qApp->setFont(font);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.resize(800, 600);
    window.show();
    window.activateWindow();
    auto* entry = window.findChild<QToolButton*>(QStringLiteral("protectionSettingsButton"));
    QVERIFY(entry != nullptr);
    QVERIFY(entry->isVisible());
    QCOMPARE(entry->accessibleName(), QStringLiteral("打开异常内存保护设置"));
    QCOMPARE(entry->text(), ::geteuid() == 0 ? QStringLiteral("保护不可用") : QStringLiteral("保护未开启"));
    QVERIFY(!window.abnormalProcessTerminationEnabled_);
    QVERIFY(entry->accessibleDescription().contains(::geteuid() == 0 ? QStringLiteral("root") : QStringLiteral("默认关闭")));
    QCOMPARE(entry->toolTip(), entry->accessibleDescription());
    const auto* header = window.findChild<QWidget*>(QStringLiteral("windowHeader"));
    QVERIFY(header != nullptr);
    QVERIFY(!header->isAncestorOf(entry));
    const auto* overviewScroll = window.findChild<QScrollArea*>(QStringLiteral("overviewScroll"));
    QVERIFY(overviewScroll != nullptr);
    QVERIFY(QTest::qWaitFor([entry, overviewScroll]() {
        return overviewScroll->viewport()->rect().contains(QRect(entry->mapTo(overviewScroll->viewport(), QPoint()), entry->size()))
            && entry->contentsRect().width() >= entry->fontMetrics().horizontalAdvance(entry->text())
            && entry->height() >= entry->fontMetrics().height();
    }, 1000));
    QSettings settings(QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
    QVariantMap settingsBefore;
    for (const QString& key : settings.allKeys()) {
        settingsBefore.insert(key, settings.value(key));
    }
    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    bool inspected = false;
    QTimer::singleShot(0, &window, [&inspected, fontSize]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        dialog->resize(380, 420);
        QTimer::singleShot(0, dialog, [dialog, &inspected, fontSize]() {
            const auto rejectOnExit = qScopeGuard([dialog]() { dialog->reject(); });
            QCOMPARE(dialog->font().pointSize(), fontSize);
            auto* protection = dialog->findChild<QCheckBox*>(QStringLiteral("abnormalProcessTerminationSetting"));
            auto* scroll = dialog->findChild<QScrollArea*>(QStringLiteral("settingsScroll"));
            QVERIFY(protection != nullptr && scroll != nullptr);
            QVERIFY(!protection->isChecked());
            QCOMPARE(protection->isEnabled(), ::geteuid() != 0);
            QVERIFY(QTest::qWaitFor([protection, scroll]() {
                return scroll->viewport()->rect().contains(QRect(protection->mapTo(scroll->viewport(), QPoint()), protection->size()));
            }, 1000));
            if (::geteuid() != 0) {
                QVERIFY(protection->hasFocus());
            }
            const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
            if (!screenshotRoot.isEmpty()) {
                QVERIFY(QDir().mkpath(screenshotRoot));
                QVERIFY(dialog->grab().save(QDir(screenshotRoot).filePath(
                    QStringLiteral("protection-settings-%1pt.png").arg(dialog->font().pointSize()))));
            }
            inspected = true;
        });
    });
    modalTimeout.start(3000);
    entry->setFocus();
    QTest::keyClick(entry, Qt::Key_Space);
    modalTimeout.stop();
    QVERIFY(inspected);
    QVERIFY(!window.abnormalProcessTerminationEnabled_);
    QVERIFY(!window.refreshTimer_->isActive());
    settings.sync();
    QVariantMap settingsAfter;
    for (const QString& key : settings.allKeys()) {
        settingsAfter.insert(key, settings.value(key));
    }
    QCOMPARE(settingsAfter, settingsBefore);
    if (::geteuid() != 0) {
        window.abnormalProcessTerminationEnabled_ = true;
        window.updateSamplingControls();
        QCOMPARE(entry->text(), QStringLiteral("保护设置"));
        window.setSamplingPaused(true);
        QCOMPARE(entry->text(), QStringLiteral("保护设置"));
        QVERIFY(entry->accessibleDescription().contains(QStringLiteral("暂停")));
        QCOMPARE(window.samplingStateLabel_->text(), QStringLiteral("已暂停 · 自动保护已暂停"));
    }
}

void GuiSmokeTest::cancellingAbnormalProtectionConfirmationKeepsSettings()
{
    if (::geteuid() == 0) {
        QSKIP("auto termination is unavailable to a root-run monitor");
    }
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.hasSnapshot_ = false;
    QVERIFY(!window.abnormalProcessTerminationEnabled_);
    QSettings settings(QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
    settings.setValue(QStringLiteral("refreshIntervalMs"), 1500);
    settings.sync();

    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    bool confirmationCancelled = false;
    QTimer::singleShot(0, &window, [&confirmationCancelled]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        auto* protection = dialog->findChild<QCheckBox*>(QStringLiteral("abnormalProcessTerminationSetting"));
        auto* interval = dialog->findChild<QSpinBox*>(QStringLiteral("refreshIntervalSetting"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(protection != nullptr && interval != nullptr && buttons != nullptr);
        interval->setValue(5000);
        protection->setChecked(true);
        QTimer::singleShot(0, QApplication::instance(), [&confirmationCancelled]() {
            auto* confirmation = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (confirmation == nullptr) {
                return;
            }
            if (auto* cancel = confirmation->button(QMessageBox::Cancel)) {
                confirmationCancelled = true;
                cancel->click();
            }
        });
        buttons->button(QDialogButtonBox::Ok)->click();
    });
    modalTimeout.start(2000);
    window.showSettings();
    modalTimeout.stop();

    QVERIFY(confirmationCancelled);
    QVERIFY(!window.abnormalProcessTerminationEnabled_);
    QCOMPARE(window.refreshIntervalMs_, 1500);
    QVERIFY(!settings.value(QStringLiteral("abnormalProcessTerminationEnabled"), false).toBool());
    QCOMPARE(settings.value(QStringLiteral("refreshIntervalMs")).toInt(), 1500);
}

void GuiSmokeTest::abnormalProtectionSettingsDiscardPendingSamples_data()
{
    QTest::addColumn<QString>("changedSetting");
    QTest::addColumn<bool>("pendingRefresh");
    QTest::addColumn<bool>("paused");
    QTest::newRow("enable-with-pending-sample") << QStringLiteral("enable") << true << false;
    QTest::newRow("growth-with-pending-sample") << QStringLiteral("growth") << true << false;
    QTest::newRow("interval-with-pending-sample") << QStringLiteral("interval") << true << false;
    QTest::newRow("disable-with-pending-sample") << QStringLiteral("disable") << true << false;
    QTest::newRow("enable-starts-fresh-sample") << QStringLiteral("enable") << false << false;
    QTest::newRow("enable-keeps-sampling-paused") << QStringLiteral("enable") << false << true;
    QTest::newRow("growth-keeps-paused-manual-sample") << QStringLiteral("growth") << true << true;
}

void GuiSmokeTest::abnormalProtectionSettingsDiscardPendingSamples()
{
    if (::geteuid() == 0) {
        QSKIP("auto termination is unavailable to a root-run monitor");
    }
    QFETCH(QString, changedSetting);
    QFETCH(bool, pendingRefresh);
    QFETCH(bool, paused);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.abnormalProcessTerminationEnabled_ = changedSetting != QStringLiteral("enable");
    auto snapshot = syntheticSnapshot(1);
    snapshot.processes[0].pid = std::numeric_limits<qint64>::max();
    window.applySnapshot(snapshot);
    const QDateTime initialTimestamp = window.latestSnapshot_.timestamp;
    if (paused) {
        window.setSamplingPaused(true);
    }

    QPromise<memonitor::MemorySnapshot> pending;
    pending.start();
    if (pendingRefresh) {
        window.refreshInFlight_ = true;
        window.refreshWatcher_->setFuture(pending.future());
        window.updateSamplingControls();
    }
    const QDateTime pendingTimestamp = snapshot.timestamp.addMSecs(1500);
    bool pendingSampleAccepted = false;
    connect(window.refreshWatcher_, &QFutureWatcher<memonitor::MemorySnapshot>::finished, &window,
        [&window, pendingTimestamp, &pendingSampleAccepted]() {
            pendingSampleAccepted = pendingSampleAccepted || window.latestSnapshot_.timestamp == pendingTimestamp;
        });

    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    bool settingsAccepted = false;
    bool confirmationAccepted = false;
    QTimer::singleShot(0, &window, [&changedSetting, &settingsAccepted, &confirmationAccepted]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        auto rejectOnFailure = qScopeGuard([dialog]() { dialog->reject(); });
        auto* protection = dialog->findChild<QCheckBox*>(QStringLiteral("abnormalProcessTerminationSetting"));
        auto* growth = dialog->findChild<QSpinBox*>(QStringLiteral("abnormalGrowthPercentSetting"));
        auto* interval = dialog->findChild<QSpinBox*>(QStringLiteral("refreshIntervalSetting"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(protection != nullptr && growth != nullptr && interval != nullptr && buttons != nullptr);
        if (changedSetting == QStringLiteral("enable")) {
            protection->setChecked(true);
            QTimer::singleShot(0, QApplication::instance(), [&confirmationAccepted]() {
                auto* confirmation = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                if (confirmation != nullptr) {
                    if (auto* accept = confirmation->button(QMessageBox::Ok)) {
                        confirmationAccepted = true;
                        accept->click();
                    }
                }
            });
        } else if (changedSetting == QStringLiteral("disable")) {
            protection->setChecked(false);
        } else if (changedSetting == QStringLiteral("growth")) {
            growth->setValue(25);
        } else {
            interval->setValue(5000);
        }
        settingsAccepted = true;
        rejectOnFailure.dismiss();
        buttons->button(QDialogButtonBox::Ok)->click();
    });
    modalTimeout.start(2000);
    window.showSettings();
    modalTimeout.stop();

    QVERIFY(settingsAccepted);
    QCOMPARE(confirmationAccepted, changedSetting == QStringLiteral("enable"));
    QCOMPARE(window.abnormalProcessTerminationEnabled_, changedSetting != QStringLiteral("disable"));
    QCOMPARE(window.samplingPaused_, paused);
    QVERIFY(!window.refreshTimer_->isActive());
    QVERIFY(window.processGrowthSamples_.isEmpty());
    QVERIFY(window.lastProcessGrowthStartedAt_ == std::chrono::steady_clock::time_point{});
    QCOMPARE(window.refreshInFlight_, pendingRefresh || (!paused && window.abnormalProcessTerminationEnabled_));
    const bool expectedDiscard = pendingRefresh && !paused;
    QCOMPARE(window.discardRefreshResult_, expectedDiscard);

    if (pendingRefresh) {
        snapshot.timestamp = pendingTimestamp;
        pending.addResult(snapshot);
    }
    pending.finish();
    QVERIFY(QTest::qWaitFor([&window]() { return !window.refreshInFlight_; }, 5000));
    QCOMPARE(pendingSampleAccepted, pendingRefresh && paused);
    if (paused && pendingRefresh) {
        QVERIFY(window.latestSnapshot_.timestamp > initialTimestamp);
        QVERIFY(window.processGrowthSamples_.isEmpty());
        QVERIFY(window.lastProcessGrowthStartedAt_ == std::chrono::steady_clock::time_point{});
    } else if (paused) {
        QCOMPARE(window.latestSnapshot_.timestamp, initialTimestamp);
        QVERIFY(window.processGrowthSamples_.isEmpty());
    } else {
        QVERIFY(window.latestSnapshot_.timestamp > initialTimestamp);
    }
    QCOMPARE(window.samplingPaused_, paused);
    QVERIFY(!window.refreshTimer_->isActive());
}

void GuiSmokeTest::processWarningsSurviveMissingLiveProcessSamples()
{
    QFile statFile(QStringLiteral("/proc/self/stat"));
    QVERIFY(statFile.open(QIODevice::ReadOnly));
    const QByteArray stat = statFile.readAll();
    const qsizetype closingName = stat.lastIndexOf(')');
    QVERIFY(closingName > 0);
    const QList<QByteArray> fields = stat.mid(closingName + 1).simplified().split(' ');
    QVERIFY(fields.size() > 19);
    bool startTimeOk = false;
    const std::uint64_t startTime = fields.at(19).toULongLong(&startTimeOk);
    QVERIFY(startTimeOk);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.notificationsEnabled_ = true;
    window.availableMemoryWarningEnabled_ = false;
    window.processWarningPercent_ = 30;
    auto snapshot = syntheticSnapshot(1);
    auto& process = snapshot.processes[0];
    process.pid = QCoreApplication::applicationPid();
    process.startTimeTicks = startTime;
    process.pssBytes = snapshot.memoryTotalBytes / 2;
    const QString identity = QStringLiteral("%1:%2").arg(process.pid).arg(startTime);
    window.warnedProcesses_.insert(identity);
    window.checkWarnings(snapshot);
    QCOMPARE(window.warnedProcesses_.size(), 1);
    QVERIFY(window.warnedProcesses_.contains(identity));

    auto missing = snapshot;
    missing.processes.clear();
    for (const int skipped : {1, 0, 1}) {
        missing.processesSkipped = skipped;
        window.checkWarnings(missing);
        QCOMPARE(window.warnedProcesses_.size(), 1);
        QVERIFY(window.warnedProcesses_.contains(identity));
    }
    window.checkWarnings(snapshot);
    QCOMPARE(window.warnedProcesses_.size(), 1);
    QVERIFY(window.warnedProcesses_.contains(identity));

    rlimit savedDescriptorLimit{};
    QVERIFY(::getrlimit(RLIMIT_NOFILE, &savedDescriptorLimit) == 0);
    bool statUnreadable = false;
    bool warningRetained = false;
    int restoreResult = -1;
    {
        const auto restoreDescriptorLimit = qScopeGuard([&]() {
            restoreResult = ::setrlimit(RLIMIT_NOFILE, &savedDescriptorLimit);
        });
        rlimit restrictedLimit = savedDescriptorLimit;
        restrictedLimit.rlim_cur = 0;
        QVERIFY(::setrlimit(RLIMIT_NOFILE, &restrictedLimit) == 0);
        QFile blockedStat(QStringLiteral("/proc/self/stat"));
        statUnreadable = !blockedStat.open(QIODevice::ReadOnly);
        window.checkWarnings(missing);
        warningRetained = window.warnedProcesses_.contains(identity);
    }
    QVERIFY(restoreResult == 0);
    QVERIFY(statUnreadable);
    QVERIFY(warningRetained);

    process.pssBytes = 0;
    window.checkWarnings(snapshot);
    QVERIFY(window.warnedProcesses_.isEmpty());

    window.warnedProcesses_.insert(identity);
    ++process.startTimeTicks;
    window.checkWarnings(snapshot);
    QVERIFY(window.warnedProcesses_.isEmpty());

    const QString staleIdentity = QStringLiteral("%1:%2").arg(process.pid).arg(process.startTimeTicks);
    window.warnedProcesses_.insert(staleIdentity);
    window.checkWarnings(missing);
    QVERIFY(window.warnedProcesses_.isEmpty());
}

void GuiSmokeTest::abnormalGrowthProtectionResetsBaselinesAndRejectsStaleSamples()
{
    if (::geteuid() == 0) {
        QSKIP("auto termination is unavailable to a root-run monitor");
    }

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.abnormalProcessTerminationEnabled_ = true;
    window.protectionMemoryReader_ = []() { return syntheticSnapshot(0); };
    window.abnormalGrowthPercent_ = 10;
    auto snapshot = syntheticSnapshot(1);
    const qint64 pid = std::numeric_limits<qint64>::max();
    snapshot.processes[0].pid = pid;
    window.updateSamplingControls();
    QCOMPARE(window.samplingStateLabel_->text(), QStringLiteral("自动保护待采样"));
    QCOMPARE(window.samplingStateLabel_->accessibleName(), QStringLiteral("采样状态：自动保护待采样"));
    QVERIFY(!window.samplingStateLabel_->toolTip().startsWith(QLatin1Char('\n')));
    QCOMPARE(window.samplingStateLabel_->accessibleDescription(), window.samplingStateLabel_->toolTip());
    QCOMPARE(window.pauseButton_->accessibleDescription(), window.samplingStateLabel_->toolTip());
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);
    window.updateSamplingControls();
    QCOMPARE(window.samplingStateLabel_->text(), QStringLiteral("自动保护开启"));
    QCOMPARE(window.samplingStateLabel_->accessibleName(), QStringLiteral("采样状态：自动保护开启"));
    QVERIFY(!window.samplingStateLabel_->toolTip().startsWith(QLatin1Char('\n')));
    QCOMPARE(window.samplingStateLabel_->accessibleDescription(), window.samplingStateLabel_->toolTip());
    QCOMPARE(window.pauseButton_->accessibleDescription(), window.samplingStateLabel_->toolTip());
    const std::uint64_t baseline = snapshot.processes[0].pssBytes;
    const std::uint64_t sequence = window.processGrowthSampleSequence_;

    auto duplicate = snapshot;
    duplicate.timestamp = duplicate.timestamp.addMSecs(1500);
    duplicate.memoryAvailableBytes = duplicate.memoryTotalBytes / 20;
    duplicate.processes[0].pssBytes += duplicate.memoryTotalBytes / 2;
    window.checkAbnormalGrowthProtection(duplicate);
    QCOMPARE(window.processGrowthSamples_.value(pid).pssBytes, baseline);
    QCOMPARE(window.processGrowthSampleSequence_, sequence);

    duplicate.timestamp = duplicate.timestamp.addMSecs(1500);
    duplicate.collectionStartedAt -= std::chrono::milliseconds(1);
    window.checkAbnormalGrowthProtection(duplicate);
    QCOMPARE(window.processGrowthSamples_.value(pid).pssBytes, duplicate.processes[0].pssBytes);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, std::uint64_t(0));

    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.processGrowthSamples_[pid].collectionStartedAt = snapshot.collectionStartedAt
        - std::chrono::milliseconds(window.refreshIntervalMs_ * 2 + 1000);
    window.lastProcessGrowthStartedAt_ = window.processGrowthSamples_.value(pid).collectionStartedAt;
    snapshot.timestamp = duplicate.timestamp.addMSecs(1);
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes / 2;
    snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes * 3 / 4;
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, std::uint64_t(0));

    window.setSamplingPaused(true);
    QVERIFY(window.processGrowthSamples_.isEmpty());
    QVERIFY(window.lastProcessGrowthStartedAt_ == std::chrono::steady_clock::time_point{});
    QCOMPARE(window.samplingStateLabel_->text(), QStringLiteral("已暂停 · 自动保护已暂停"));
    QCOMPARE(window.samplingStateLabel_->accessibleName(), QStringLiteral("采样状态：已暂停 · 自动保护已暂停"));
    QCOMPARE(window.samplingStateLabel_->accessibleDescription(), window.samplingStateLabel_->toolTip());
    QCOMPARE(window.pauseButton_->accessibleDescription(), window.samplingStateLabel_->toolTip());
    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    window.checkAbnormalGrowthProtection(snapshot);
    QVERIFY(window.processGrowthSamples_.isEmpty());
    window.samplingPaused_ = false;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, std::uint64_t(0));

    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.processes[0].pssExact = false;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QVERIFY(window.processGrowthSamples_.isEmpty());
    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.processes[0].pssExact = true;
    snapshot.processes[0].pssBytes = snapshot.memoryTotalBytes / 2;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, std::uint64_t(0));

    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes / 2;
    snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes / 4;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, snapshot.memoryTotalBytes / 4);
    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.processes[0].pssBytes = snapshot.memoryTotalBytes / 2;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, std::uint64_t(0));

    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.processes[0].startTimeTicks += 1;
    snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes / 4;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.value(pid).startTimeTicks, snapshot.processes[0].startTimeTicks);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, std::uint64_t(0));

    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes / 8;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, snapshot.memoryTotalBytes / 8);
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.processGrowthSamples_[pid].collectionStartedAt = snapshot.collectionStartedAt
        - std::chrono::milliseconds(window.refreshIntervalMs_);
    window.processGrowthSamples_[pid].pendingSince = snapshot.collectionStartedAt
        - std::chrono::milliseconds(window.refreshIntervalMs_ * 2 + 1000);
    window.lastProcessGrowthStartedAt_ = window.processGrowthSamples_.value(pid).collectionStartedAt;
    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, std::uint64_t(0));

    window.abnormalProcessTerminationEnabled_ = false;
    window.checkAbnormalGrowthProtection(snapshot);
    QVERIFY(window.processGrowthSamples_.isEmpty());
    QVERIFY(window.lastProcessGrowthStartedAt_ == std::chrono::steady_clock::time_point{});
}

void GuiSmokeTest::abnormalGrowthProtectionRecognizesNewProcesses_data()
{
    QTest::addColumn<qulonglong>("previousBootTicks");
    QTest::addColumn<qulonglong>("currentBootTicks");
    QTest::addColumn<qulonglong>("finishedBootTicks");
    QTest::addColumn<qulonglong>("processStartTicks");
    QTest::addColumn<QString>("sampleState");
    QTest::addColumn<bool>("pendingExpected");
    QTest::newRow("born-between-samples") << qulonglong(100) << qulonglong(200) << qulonglong(210) << qulonglong(150)
        << QStringLiteral("continuous") << true;
    QTest::newRow("born-at-current-boundary") << qulonglong(100) << qulonglong(200) << qulonglong(200) << qulonglong(200)
        << QStringLiteral("continuous") << true;
    QTest::newRow("born-during-collection") << qulonglong(100) << qulonglong(200) << qulonglong(210) << qulonglong(205)
        << QStringLiteral("continuous") << true;
    QTest::newRow("born-at-collection-end") << qulonglong(100) << qulonglong(200) << qulonglong(210) << qulonglong(210)
        << QStringLiteral("continuous") << true;
    QTest::newRow("same-tick-as-previous-sample") << qulonglong(100) << qulonglong(200) << qulonglong(210) << qulonglong(100)
        << QStringLiteral("continuous") << false;
    QTest::newRow("old-process-missing-from-previous-sample") << qulonglong(100) << qulonglong(200)
        << qulonglong(210) << qulonglong(50) << QStringLiteral("continuous") << false;
    QTest::newRow("future-start-time") << qulonglong(100) << qulonglong(200) << qulonglong(210) << qulonglong(211)
        << QStringLiteral("continuous") << false;
    QTest::newRow("missing-boot-clock") << qulonglong(0) << qulonglong(200) << qulonglong(210) << qulonglong(150)
        << QStringLiteral("continuous") << false;
    QTest::newRow("boot-clock-backward") << qulonglong(200) << qulonglong(100) << qulonglong(210) << qulonglong(150)
        << QStringLiteral("continuous") << false;
    QTest::newRow("missing-collection-end") << qulonglong(100) << qulonglong(200) << qulonglong(0) << qulonglong(150)
        << QStringLiteral("continuous") << false;
    QTest::newRow("backward-collection-end") << qulonglong(100) << qulonglong(200) << qulonglong(199) << qulonglong(150)
        << QStringLiteral("continuous") << false;
    QTest::newRow("first-sample") << qulonglong(100) << qulonglong(200) << qulonglong(210) << qulonglong(150)
        << QStringLiteral("first") << false;
    QTest::newRow("sample-gap") << qulonglong(100) << qulonglong(200) << qulonglong(210) << qulonglong(150)
        << QStringLiteral("gap") << false;
    QTest::newRow("invalid-previous-sample") << qulonglong(100) << qulonglong(200) << qulonglong(210) << qulonglong(150)
        << QStringLiteral("invalid") << false;
    QTest::newRow("paused-between-samples") << qulonglong(100) << qulonglong(200) << qulonglong(210) << qulonglong(150)
        << QStringLiteral("paused") << false;
}

void GuiSmokeTest::abnormalGrowthProtectionRecognizesNewProcesses()
{
    if (::geteuid() == 0) {
        QSKIP("auto termination is unavailable to a root-run monitor");
    }
    QFETCH(qulonglong, previousBootTicks);
    QFETCH(qulonglong, currentBootTicks);
    QFETCH(qulonglong, finishedBootTicks);
    QFETCH(qulonglong, processStartTicks);
    QFETCH(QString, sampleState);
    QFETCH(bool, pendingExpected);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.abnormalProcessTerminationEnabled_ = true;
    window.protectionMemoryReader_ = []() { return syntheticSnapshot(0); };
    auto snapshot = syntheticSnapshot(0);
    std::uint64_t observedBootTicks = 0;
    window.protectionBootTimeReader_ = [&observedBootTicks]() -> std::optional<std::uint64_t> {
        return observedBootTicks == 0 ? std::nullopt : std::optional<std::uint64_t>(observedBootTicks);
    };
    snapshot.collectionBootTimeTicks = previousBootTicks;
    observedBootTicks = previousBootTicks;
    snapshot.collectionStartedAt -= std::chrono::milliseconds(1);
    if (sampleState != QStringLiteral("first")) {
        window.checkAbnormalGrowthProtection(snapshot);
        QVERIFY(window.processGrowthSamples_.isEmpty());
        window.updateSamplingControls();
        QCOMPARE(window.samplingStateLabel_->text(), QStringLiteral("自动保护开启"));
        QCOMPARE(window.samplingStateLabel_->accessibleName(), QStringLiteral("采样状态：自动保护开启"));
        QVERIFY(window.samplingStateLabel_->toolTip().contains(QStringLiteral("暂无当前用户进程的精确 PSS 基线")));
        QCOMPARE(window.samplingStateLabel_->accessibleDescription(), window.samplingStateLabel_->toolTip());
        QCOMPARE(window.pauseButton_->accessibleDescription(), window.samplingStateLabel_->toolTip());
        const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
        if (!screenshotRoot.isEmpty()) {
            window.applySnapshot(snapshot);
            window.resize(800, 600);
            window.show();
            QVERIFY(QTest::qWaitFor([&window]() {
                return window.samplingStateLabel_->height()
                    >= window.samplingStateLabel_->heightForWidth(window.samplingStateLabel_->width());
            }, 1000));
            QVERIFY(QDir().mkpath(screenshotRoot));
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("protection-ready-%1.png").arg(QString::fromLatin1(QTest::currentDataTag())))));
        }
    }
    if (sampleState == QStringLiteral("gap")) {
        window.lastProcessGrowthStartedAt_ = std::chrono::steady_clock::now()
            - std::chrono::milliseconds(window.refreshIntervalMs_ * 2 + 1000);
        window.lastProcessGrowthBootTimeTicks_ = 0;
    } else if (sampleState == QStringLiteral("invalid")) {
        snapshot.memoryInfoComplete = false;
        snapshot.collectionStartedAt = std::chrono::steady_clock::now();
        window.checkAbnormalGrowthProtection(snapshot);
        snapshot.memoryInfoComplete = true;
    } else if (sampleState == QStringLiteral("paused")) {
        window.setSamplingPaused(true);
        QCOMPARE(window.samplingStateLabel_->text(), QStringLiteral("已暂停 · 自动保护已暂停"));
        window.samplingPaused_ = false;
    }
    if (sampleState != QStringLiteral("continuous")) {
        window.updateSamplingControls();
        QCOMPARE(window.samplingStateLabel_->text(), QStringLiteral("自动保护待采样"));
    }

    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    snapshot.collectionBootTimeTicks = currentBootTicks;
    snapshot.collectionFinishedBootTimeTicks = finishedBootTicks;
    observedBootTicks = currentBootTicks;
    auto process = syntheticSnapshot(1).processes.constFirst();
    process.pid = std::numeric_limits<qint64>::max();
    process.startTimeTicks = processStartTicks;
    process.pssBytes = snapshot.memoryTotalBytes / 4;
    snapshot.processes.push_back(process);
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);
    QCOMPARE(window.processGrowthSamples_.value(process.pid).pendingGrowthBytes,
             pendingExpected ? process.pssBytes : std::uint64_t(0));
    QCOMPARE(window.processGrowthSamples_.value(process.pid).pendingFromNewProcess, pendingExpected);
    QVERIFY(!window.processGrowthSamples_.value(process.pid).terminationSent);

    if (pendingExpected) {
        snapshot.collectionStartedAt = std::chrono::steady_clock::now();
        snapshot.collectionBootTimeTicks = finishedBootTicks + 1;
        snapshot.collectionFinishedBootTimeTicks = finishedBootTicks + 2;
        observedBootTicks = snapshot.collectionBootTimeTicks;
        window.checkAbnormalGrowthProtection(snapshot);
        QCOMPARE(window.processGrowthSamples_.value(process.pid).pendingGrowthBytes, process.pssBytes);
        QVERIFY(window.processGrowthSamples_.value(process.pid).pendingFromNewProcess);
    }
}

void GuiSmokeTest::abnormalGrowthProtectionRechecksPressureBeforeTermination_data()
{
    QTest::addColumn<bool>("snapshotPressure");
    QTest::addColumn<QString>("pressureState");
    QTest::addColumn<bool>("attemptExpected");
    QTest::newRow("memory-recovered") << true << QStringLiteral("recovered") << false;
    QTest::newRow("unreadable-memory") << true << QStringLiteral("unreadable") << false;
    QTest::newRow("incomplete-memory") << true << QStringLiteral("incomplete") << false;
    QTest::newRow("unreadable-psi-with-sufficient-memory") << true << QStringLiteral("missing-psi") << false;
    QTest::newRow("growth-below-current-total-threshold") << true << QStringLiteral("higher-total") << false;
    QTest::newRow("memory-still-low") << true << QStringLiteral("low-memory") << true;
    QTest::newRow("pressure-still-high") << true << QStringLiteral("high-psi") << true;
    QTest::newRow("memory-drops-during-collection") << false << QStringLiteral("low-memory") << true;
    QTest::newRow("psi-rises-during-collection") << false << QStringLiteral("high-psi") << true;
    QTest::newRow("memory-stays-healthy") << false << QStringLiteral("recovered") << false;
}

void GuiSmokeTest::abnormalGrowthProtectionRechecksPressureBeforeTermination()
{
    if (::geteuid() == 0) {
        QSKIP("auto termination is unavailable to a root-run monitor");
    }
    QFETCH(bool, snapshotPressure);
    QFETCH(QString, pressureState);
    QFETCH(bool, attemptExpected);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.abnormalProcessTerminationEnabled_ = true;
    auto snapshot = syntheticSnapshot(1);
    const qint64 pid = std::numeric_limits<qint64>::max();
    snapshot.processes[0].pid = pid;
    snapshot.memoryAvailableBytes = snapshotPressure ? snapshot.memoryTotalBytes / 20 : snapshot.memoryTotalBytes / 2;
    snapshot.collectionStartedAt -= std::chrono::milliseconds(1);
    int pressureReads = 0;
    window.protectionMemoryReader_ = [&pressureState, &pressureReads]() {
        ++pressureReads;
        auto pressure = syntheticSnapshot(0);
        pressure.memoryPressureReadable = pressureState != QStringLiteral("missing-psi");
        pressure.memoryAvailableBytes = pressureState == QStringLiteral("low-memory")
            ? pressure.memoryTotalBytes / 20 : pressure.memoryTotalBytes / 2;
        if (pressureState == QStringLiteral("unreadable")) {
            pressure.memoryInfoReadable = false;
        } else if (pressureState == QStringLiteral("incomplete")) {
            pressure.memoryInfoComplete = false;
        } else if (pressureState == QStringLiteral("high-psi")) {
            pressure.memoryPressureSomeAvg10 = 25.0;
        } else if (pressureState == QStringLiteral("higher-total")) {
            pressure.memoryTotalBytes *= 4;
            pressure.memoryAvailableBytes = pressure.memoryTotalBytes / 20;
        }
        return pressure;
    };
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(pressureReads, 0);

    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes / 4;
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(pressureReads, 1);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes,
             attemptExpected ? std::uint64_t(0) : snapshot.memoryTotalBytes / 4);
    QVERIFY(!window.processGrowthSamples_.value(pid).terminationSent);
}

void GuiSmokeTest::abnormalGrowthProtectionUsesMonotonicTime_data()
{
    QTest::addColumn<qint64>("wallClockStepMs");
    QTest::addColumn<bool>("validWallClock");
    QTest::newRow("unchanged-wall-clock") << qint64(0) << true;
    QTest::newRow("wall-clock-backward") << qint64(-60000) << true;
    QTest::newRow("wall-clock-forward") << qint64(3600000) << true;
    QTest::newRow("missing-wall-clock") << qint64(0) << false;
}

void GuiSmokeTest::abnormalGrowthProtectionUsesMonotonicTime()
{
    if (::geteuid() == 0) {
        QSKIP("auto termination is unavailable to a root-run monitor");
    }
    QFETCH(qint64, wallClockStepMs);
    QFETCH(bool, validWallClock);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.abnormalProcessTerminationEnabled_ = true;
    window.protectionMemoryReader_ = []() { return syntheticSnapshot(0); };
    auto snapshot = syntheticSnapshot(1);
    const qint64 pid = std::numeric_limits<qint64>::max();
    snapshot.processes[0].pid = pid;
    snapshot.collectionStartedAt -= std::chrono::milliseconds(1);
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);
    const std::uint64_t sequence = window.processGrowthSampleSequence_;

    snapshot.timestamp = validWallClock ? snapshot.timestamp.addMSecs(wallClockStepMs) : QDateTime();
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes / 4;
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSampleSequence_, sequence + 1);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, snapshot.memoryTotalBytes / 4);
    QVERIFY(window.processGrowthSamples_.value(pid).pendingSince == snapshot.collectionStartedAt);
    QVERIFY(window.lastProcessGrowthStartedAt_ == snapshot.collectionStartedAt);
}

void GuiSmokeTest::abnormalGrowthProtectionExpiresCandidatesMonotonically_data()
{
    QTest::addColumn<int>("pendingAgeMs");
    QTest::addColumn<int>("collectionAgeMs");
    QTest::addColumn<qint64>("wallClockStepMs");
    QTest::addColumn<bool>("pendingExpected");
    QTest::newRow("before-deadline") << 2500 << 0 << qint64(1500) << true;
    QTest::newRow("expired-wall-still-increasing") << 3100 << 0 << qint64(600) << false;
    QTest::newRow("expired-wall-unchanged") << 3100 << 0 << qint64(0) << false;
    QTest::newRow("expired-wall-backward") << 3100 << 0 << qint64(-1000) << false;
    QTest::newRow("unexpired-wall-forward") << 2500 << 0 << qint64(3600000) << true;
    QTest::newRow("candidate-expires-during-collection") << 3100 << 200 << qint64(600) << false;
}

void GuiSmokeTest::abnormalGrowthProtectionExpiresCandidatesMonotonically()
{
    if (::geteuid() == 0) {
        QSKIP("auto termination is unavailable to a root-run monitor");
    }
    QFETCH(int, pendingAgeMs);
    QFETCH(int, collectionAgeMs);
    QFETCH(qint64, wallClockStepMs);
    QFETCH(bool, pendingExpected);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.abnormalProcessTerminationEnabled_ = true;
    window.protectionMemoryReader_ = []() { return syntheticSnapshot(0); };
    window.refreshIntervalMs_ = 1500;
    auto snapshot = syntheticSnapshot(1);
    const qint64 pid = std::numeric_limits<qint64>::max();
    snapshot.processes[0].pid = pid;
    snapshot.collectionStartedAt -= std::chrono::milliseconds(1);
    window.checkAbnormalGrowthProtection(snapshot);
    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes / 4;
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, snapshot.memoryTotalBytes / 4);

    const auto now = std::chrono::steady_clock::now();
    snapshot.collectionStartedAt = now - std::chrono::milliseconds(collectionAgeMs);
    auto& previous = window.processGrowthSamples_[pid];
    previous.collectionStartedAt = snapshot.collectionStartedAt - std::chrono::milliseconds(1600);
    previous.pendingSince = now - std::chrono::milliseconds(pendingAgeMs);
    window.lastProcessGrowthStartedAt_ = previous.collectionStartedAt;
    snapshot.timestamp = snapshot.timestamp.addMSecs(wallClockStepMs);
    const auto pendingSince = previous.pendingSince;
    const std::uint64_t sequence = window.processGrowthSampleSequence_;
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSampleSequence_, sequence + 1);
    const auto current = window.processGrowthSamples_.value(pid);
    QCOMPARE(current.pendingGrowthBytes, pendingExpected ? snapshot.memoryTotalBytes / 4 : std::uint64_t(0));
    QCOMPARE(current.pssBytes, snapshot.processes[0].pssBytes);
    QVERIFY(!current.terminationSent);
    if (pendingExpected) {
        QVERIFY(current.pendingSince == pendingSince);
    }
}

void GuiSmokeTest::abnormalGrowthProtectionRejectsExpiredSamples_data()
{
    QTest::addColumn<QString>("collectionTime");
    QTest::newRow("missing-collection-start") << QStringLiteral("missing");
    QTest::newRow("expired-collection-start") << QStringLiteral("expired");
    QTest::newRow("future-collection-start") << QStringLiteral("future");
}

void GuiSmokeTest::abnormalGrowthProtectionRejectsExpiredSamples()
{
    if (::geteuid() == 0) {
        QSKIP("auto termination is unavailable to a root-run monitor");
    }
    QFETCH(QString, collectionTime);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.abnormalProcessTerminationEnabled_ = true;
    window.protectionMemoryReader_ = []() { return syntheticSnapshot(0); };
    auto snapshot = syntheticSnapshot(1);
    const qint64 pid = std::numeric_limits<qint64>::max();
    snapshot.processes[0].pid = pid;
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);

    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes / 4;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QVERIFY(window.processGrowthSamples_.value(pid).pendingGrowthBytes > 0);

    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes / 20;
    if (collectionTime == QStringLiteral("missing")) {
        snapshot.collectionStartedAt = {};
    } else if (collectionTime == QStringLiteral("expired")) {
        snapshot.collectionStartedAt = std::chrono::steady_clock::now()
            - std::chrono::milliseconds(window.refreshIntervalMs_ * 2 + 1000);
    } else {
        snapshot.collectionStartedAt = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    }
    window.applySnapshot(snapshot);
    QVERIFY(window.processGrowthSamples_.isEmpty());
    QVERIFY(window.lastProcessGrowthStartedAt_ == std::chrono::steady_clock::time_point{});
    QCOMPARE(window.latestSnapshot_.timestamp, snapshot.timestamp);
    QVERIFY(window.samplingStateLabel_->text().contains(QStringLiteral("自动保护待采样")));
    QVERIFY(window.samplingStateLabel_->toolTip().contains(QStringLiteral("重置后的首次有效读数仅建立增长基线")));

    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.applySnapshot(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, std::uint64_t(0));
    QVERIFY(window.samplingStateLabel_->text().contains(QStringLiteral("自动保护开启")));
}

void GuiSmokeTest::abnormalGrowthProtectionRejectsSuspendGaps_data()
{
    QTest::addColumn<QString>("suspendPoint");
    QTest::newRow("stale-result") << QStringLiteral("sample");
    QTest::newRow("between-samples") << QStringLiteral("gap");
    QTest::newRow("pending-candidate") << QStringLiteral("pending");
    QTest::newRow("during-pressure-recheck") << QStringLiteral("pressure");
}

void GuiSmokeTest::abnormalGrowthProtectionRejectsSuspendGaps()
{
    if (::geteuid() == 0) {
        QSKIP("auto termination is unavailable to a root-run monitor");
    }
    QFETCH(QString, suspendPoint);
    const long ticksPerSecond = ::sysconf(_SC_CLK_TCK);
    QVERIFY(ticksPerSecond > 0);
    const auto ticks = static_cast<std::uint64_t>(ticksPerSecond);
    std::uint64_t observedBootTicks = ticks * 100;
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.abnormalProcessTerminationEnabled_ = true;
    window.protectionBootTimeReader_ = [&observedBootTicks]() -> std::optional<std::uint64_t> {
        return observedBootTicks;
    };
    int pressureReads = 0;
    window.protectionMemoryReader_ = [&]() {
        ++pressureReads;
        if (suspendPoint == QStringLiteral("pressure")) {
            observedBootTicks += ticks * 60;
        }
        auto pressure = syntheticSnapshot(0);
        pressure.memoryAvailableBytes = pressure.memoryTotalBytes / 20;
        return pressure;
    };
    auto snapshot = syntheticSnapshot(1);
    const qint64 pid = std::numeric_limits<qint64>::max();
    snapshot.processes[0].pid = pid;
    snapshot.collectionBootTimeTicks = observedBootTicks;
    snapshot.collectionFinishedBootTimeTicks = observedBootTicks;
    snapshot.collectionStartedAt -= std::chrono::milliseconds(10);
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);

    if (suspendPoint == QStringLiteral("sample")) {
        observedBootTicks += ticks * 60;
        window.updateSamplingControls();
        QCOMPARE(window.samplingStateLabel_->text(), QStringLiteral("自动保护待采样"));
    } else {
        observedBootTicks += suspendPoint == QStringLiteral("gap") ? ticks * 60 : ticks;
        snapshot.collectionBootTimeTicks = observedBootTicks;
        snapshot.collectionFinishedBootTimeTicks = observedBootTicks;
        snapshot.collectionStartedAt = std::chrono::steady_clock::now();
        snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes / 4;
        if (suspendPoint == QStringLiteral("pending")) {
            window.protectionMemoryReader_ = []() { return syntheticSnapshot(0); };
            window.checkAbnormalGrowthProtection(snapshot);
            QVERIFY(window.processGrowthSamples_.value(pid).pendingGrowthBytes > 0);
            observedBootTicks += ticks * 60;
            snapshot.collectionBootTimeTicks = observedBootTicks;
            snapshot.collectionFinishedBootTimeTicks = observedBootTicks;
            snapshot.collectionStartedAt = std::chrono::steady_clock::now();
        }
    }
    window.checkAbnormalGrowthProtection(snapshot);
    QVERIFY(window.recentProtectionAttempts_.isEmpty());
    if (suspendPoint == QStringLiteral("sample") || suspendPoint == QStringLiteral("pressure")) {
        QVERIFY(window.processGrowthSamples_.isEmpty());
        QCOMPARE(window.lastProcessGrowthBootTimeTicks_, std::uint64_t(0));
    } else {
        QCOMPARE(window.processGrowthSamples_.size(), 1);
        QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, std::uint64_t(0));
    }
    QCOMPARE(pressureReads, suspendPoint == QStringLiteral("pressure") ? 1 : 0);
}

void GuiSmokeTest::abnormalGrowthProtectionRechecksDeadlineBeforeSignal_data()
{
    QTest::addColumn<bool>("olderCandidate");
    QTest::addColumn<int>("finalTickOffset");
    QTest::newRow("sample-before-deadline") << false << -1;
    QTest::newRow("sample-at-deadline") << false << 0;
    QTest::newRow("sample-after-deadline") << false << 1;
    QTest::newRow("candidate-before-deadline") << true << -1;
    QTest::newRow("candidate-at-deadline") << true << 0;
    QTest::newRow("candidate-after-deadline") << true << 1;
}

void GuiSmokeTest::abnormalGrowthProtectionRechecksDeadlineBeforeSignal()
{
    if (::geteuid() == 0) {
        QSKIP("requires MemMonitor and the child process to run as a non-root user");
    }
    QFETCH(bool, olderCandidate);
    QFETCH(int, finalTickOffset);
    const long ticksPerSecond = ::sysconf(_SC_CLK_TCK);
    QVERIFY(ticksPerSecond > 0);
    const auto ticks = static_cast<std::uint64_t>(ticksPerSecond);

    QProcess child;
    child.start(QStringLiteral("/bin/sleep"), {QStringLiteral("30")});
    QVERIFY(child.waitForStarted());
    const auto stopChild = qScopeGuard([&child]() {
        if (child.state() != QProcess::NotRunning) {
            child.kill();
            child.waitForFinished(1000);
        }
    });
    const qint64 pid = child.processId();
    QFile statFile(QStringLiteral("/proc/%1/stat").arg(pid));
    QVERIFY(statFile.open(QIODevice::ReadOnly));
    const QByteArray stat = statFile.readAll();
    const qsizetype closingName = stat.lastIndexOf(')');
    QVERIFY(closingName > 0);
    const QList<QByteArray> fields = stat.mid(closingName + 1).simplified().split(' ');
    QVERIFY(fields.size() > 19);
    bool startTimeOk = false;
    const std::uint64_t startTime = fields.at(19).toULongLong(&startTimeOk);
    QVERIFY(startTimeOk);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.abnormalProcessTerminationEnabled_ = true;
    window.refreshIntervalMs_ = 1500;
    std::uint64_t observedBootTicks = ticks * 100;
    std::uint64_t finalBootTicks = 0;
    bool finalAttempt = false;
    bool pressureRechecked = false;
    int pressureReads = 0;
    int postPressureClockReads = 0;
    window.protectionBootTimeReader_ = [&]() -> std::optional<std::uint64_t> {
        if (pressureRechecked && ++postPressureClockReads >= 2) {
            return finalBootTicks;
        }
        return observedBootTicks;
    };
    window.protectionMemoryReader_ = [&]() {
        ++pressureReads;
        pressureRechecked = finalAttempt;
        auto pressure = syntheticSnapshot(0);
        pressure.memoryAvailableBytes = pressure.memoryTotalBytes / (finalAttempt ? 20 : 2);
        return pressure;
    };
    auto snapshot = syntheticSnapshot(1);
    auto& process = snapshot.processes[0];
    process.pid = pid;
    process.startTimeTicks = startTime;
    process.name = QStringLiteral("memonitor-signal-deadline-test");
    snapshot.collectionStartedAt -= std::chrono::milliseconds(10);
    snapshot.collectionBootTimeTicks = observedBootTicks;
    snapshot.collectionFinishedBootTimeTicks = observedBootTicks;
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);

    observedBootTicks += ticks;
    snapshot.collectionBootTimeTicks = observedBootTicks;
    snapshot.collectionFinishedBootTimeTicks = observedBootTicks;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    process.pssBytes += snapshot.memoryTotalBytes / 4;
    const std::uint64_t candidateDeadline = observedBootTicks + ticks * 3;
    if (olderCandidate) {
        window.checkAbnormalGrowthProtection(snapshot);
        QCOMPARE(pressureReads, 1);
        QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, snapshot.memoryTotalBytes / 4);
        QVERIFY(window.recentProtectionAttempts_.isEmpty());
        observedBootTicks += ticks;
        snapshot.collectionBootTimeTicks = observedBootTicks;
        snapshot.collectionFinishedBootTimeTicks = observedBootTicks;
        snapshot.collectionStartedAt = std::chrono::steady_clock::now();
        pressureReads = 0;
    }
    finalBootTicks = finalTickOffset < 0 ? candidateDeadline - 1
                                       : candidateDeadline + static_cast<std::uint64_t>(finalTickOffset);
    if (olderCandidate) {
        QVERIFY(finalBootTicks < snapshot.collectionBootTimeTicks + ticks * 3);
    }
    finalAttempt = true;
    window.checkAbnormalGrowthProtection(snapshot);
    window.samplingPaused_ = true;
    QCOMPARE(pressureReads, 1);
    QVERIFY(postPressureClockReads >= 2);
    QCOMPARE(window.recentProtectionAttempts_.size(), 1);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, std::uint64_t(0));
    const bool terminated = finalTickOffset <= 0;
    QCOMPARE(window.processGrowthSamples_.value(pid).terminationSent, terminated);
    if (terminated) {
        QVERIFY(child.waitForFinished(1000));
        QCOMPARE(child.exitStatus(), QProcess::CrashExit);
        QCOMPARE(child.exitCode(), SIGKILL);
        QVERIFY(window.recentProtectionAttempts_.constFirst().contains(QStringLiteral("已发送 SIGKILL")));
    } else {
        QVERIFY(!child.waitForFinished(50));
        QVERIFY(child.state() != QProcess::NotRunning);
        QVERIFY(window.recentProtectionAttempts_.constFirst().contains(
            QStringLiteral("未发送 SIGKILL：采样或突增记录已过期，未发送信号")));
    }
}

void GuiSmokeTest::abnormalGrowthProtectionTerminatesOnlyConfirmedNonRootGrowth()
{
    if (::geteuid() == 0) {
        QSKIP("requires MemMonitor and the child process to run as a non-root user");
    }

    QProcess child;
    child.start(QStringLiteral("/bin/sleep"), {QStringLiteral("30")});
    QVERIFY(child.waitForStarted());
    const auto stopChild = qScopeGuard([&child]() {
        if (child.state() != QProcess::NotRunning) {
            child.kill();
            child.waitForFinished(1000);
        }
    });
    const qint64 pid = child.processId();
    QVERIFY(pid > 0);

    QFile statFile(QStringLiteral("/proc/%1/stat").arg(pid));
    QVERIFY(statFile.open(QIODevice::ReadOnly));
    const QByteArray stat = statFile.readAll();
    const qsizetype closingName = stat.lastIndexOf(')');
    QVERIFY(closingName > 0);
    const QList<QByteArray> fields = stat.mid(closingName + 1).simplified().split(' ');
    QVERIFY(fields.size() > 19);
    bool startTimeOk = false;
    const std::uint64_t startTime = fields.at(19).toULongLong(&startTimeOk);
    QVERIFY(startTimeOk);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    snapshot.timestamp = QDateTime::currentDateTime();
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes / 20;
    memonitor::ProcessMemory process;
    process.pid = pid;
    process.uid = static_cast<std::uint64_t>(::getuid());
    process.startTimeTicks = startTime;
    process.name = QStringLiteral("memonitor-abnormal-growth-test");
    process.pssExact = true;
    process.pssBytes = 1024;
    snapshot.processes.push_back(process);
    window.protectionMemoryReader_ = [&snapshot]() { return snapshot; };
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 0);
    QVERIFY(child.state() != QProcess::NotRunning);

    window.abnormalProcessTerminationEnabled_ = true;
    window.abnormalGrowthPercent_ = 10;
    snapshot.processesSkipped = 0;
    window.samplingPaused_ = true;
    window.checkAbnormalGrowthProtection(snapshot);
    QVERIFY(window.processGrowthSamples_.isEmpty());
    QVERIFY(child.state() != QProcess::NotRunning);
    window.samplingPaused_ = false;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);

    auto skipped = snapshot;
    skipped.timestamp = skipped.timestamp.addMSecs(1500);
    skipped.processesSkipped = 1;
    skipped.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(skipped);
    QCOMPARE(window.processGrowthSamples_.size(), 1);
    QVERIFY(child.state() != QProcess::NotRunning);

    auto incomplete = skipped;
    incomplete.timestamp = skipped.timestamp.addMSecs(1500);
    incomplete.memoryInfoComplete = false;
    incomplete.processes[0].pssBytes += incomplete.memoryTotalBytes / 2;
    incomplete.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(incomplete);
    QVERIFY(window.processGrowthSamples_.isEmpty());
    QVERIFY(child.state() != QProcess::NotRunning);

    auto rooted = snapshot;
    rooted.timestamp = incomplete.timestamp.addMSecs(1500);
    rooted.processes[0].uid = 0;
    rooted.processes[0].pssBytes += rooted.memoryTotalBytes / 2;
    rooted.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(rooted);
    QCOMPARE(window.processGrowthSamples_.size(), 0);
    QVERIFY(child.state() != QProcess::NotRunning);

    snapshot.timestamp = rooted.timestamp.addMSecs(1500);
    snapshot.processesSkipped = 0;
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes / 2;
    snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes / 4;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);
    QVERIFY(child.state() != QProcess::NotRunning);

    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes / 4;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 1);
    QCOMPARE(window.processGrowthSamples_.value(pid).pendingGrowthBytes, snapshot.memoryTotalBytes / 4);
    QVERIFY(child.state() != QProcess::NotRunning);

    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes / 20;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QVERIFY(child.waitForFinished(1000));
    QCOMPARE(child.state(), QProcess::NotRunning);
}

void GuiSmokeTest::abnormalProtectionHistoryRetainsRecentAttempts()
{
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    QFont normalFont = savedFont;
    normalFont.setPointSize(10);
    qApp->setFont(normalFont);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto process = syntheticSnapshot(1).processes.constFirst();
    process.name = QStringLiteral("fixture-protected-worker");

    for (int index = 0; index < 7; ++index) {
        process.pid = 2000 + index;
        window.recordAbnormalProtectionAttempt(process, static_cast<std::uint64_t>(index + 1) * kMiB,
                                               index == 6, index != 5,
                                               index == 5 ? QStringLiteral("process identity changed") : QString());
    }

    QCOMPARE(window.recentProtectionAttempts_.size(), 5);
    QVERIFY(!window.protectionHistoryButton_->isHidden());
    QCOMPARE(window.protectionHistoryButton_->text(), QStringLiteral("记录 · 5"));
    QCOMPARE(window.protectionSettingsButton_->text(), QStringLiteral("保护"));
    const QString buttonDetails = window.protectionHistoryButton_->accessibleDescription();
    const QString buttonToolTip = window.protectionHistoryButton_->toolTip();
    QVERIFY(buttonDetails.contains(QStringLiteral("自动保护记录（本次运行，最近 5 次尝试）")));
    QVERIFY(buttonToolTip.contains(QStringLiteral("自动保护记录（本次运行，最近 5 次尝试）")));
    QVERIFY(buttonDetails.contains(QStringLiteral("fixture-protected-worker（PID 2006）")));
    QVERIFY(buttonToolTip.contains(QStringLiteral("fixture-protected-worker（PID 2006）")));
    QVERIFY(buttonDetails.contains(QStringLiteral("新进程首次精确 PSS 达到阈值")));
    QVERIFY(buttonDetails.contains(QStringLiteral("系统压力复核通过")));
    QVERIFY(buttonDetails.contains(QStringLiteral("已发送 SIGKILL")));
    QVERIFY(buttonDetails.contains(QStringLiteral("process identity changed")));
    for (int pid = 2002; pid <= 2006; ++pid) {
        QVERIFY(buttonDetails.contains(QStringLiteral("PID %1").arg(pid)));
    }
    QVERIFY(!buttonDetails.contains(QStringLiteral("PID 2000")));
    QVERIFY(!buttonDetails.contains(QStringLiteral("PID 2001")));
    const QString dialogDetails = window.recentProtectionAttempts_.join(QStringLiteral("\n\n"));
    const qsizetype processDetailCount = window.processDetails_.size();
    const int processRootCount = window.processTree_->topLevelItemCount();

    window.resize(800, 600);
    window.show();
    QCoreApplication::processEvents();
    QWidget* overview = window.findChild<QWidget*>(QStringLiteral("memoryOverview"));
    auto* overviewScroll = window.findChild<QScrollArea*>(QStringLiteral("overviewScroll"));
    QVERIFY(overview != nullptr && overviewScroll != nullptr);
    QVERIFY2(QTest::qWaitFor([overviewScroll]() {
        return overviewScroll->verticalScrollBar()->maximum() == 0;
    }, 1000), qPrintable(QStringLiteral("The normal 800x600 overview must fit: scroll %1/%2, viewport %3x%4, widget %5x%6, chart %7 budget %8, title %9, physical %10, metrics %11")
                               .arg(overviewScroll->verticalScrollBar()->value())
                               .arg(overviewScroll->verticalScrollBar()->maximum())
                               .arg(overviewScroll->viewport()->width()).arg(overviewScroll->viewport()->height())
                               .arg(overviewScroll->widget()->width()).arg(overviewScroll->widget()->height())
                               .arg(window.memoryChart_->height()).arg(window.memoryChart_->availableHeight_)
                               .arg(window.protectionHistoryButton_->parentWidget()->parentWidget()->height())
                               .arg(window.physicalValue_->parentWidget()->height())
                               .arg(window.memoryDiskValue_->parentWidget()->height()
                                    + window.swapValue_->parentWidget()->height()
                                    + window.pressureValue_->parentWidget()->height())));
    auto* overviewActions = window.findChild<QWidget*>(QStringLiteral("overviewActions"));
    QVERIFY(overviewActions != nullptr);
    QVERIFY(overviewActions->isAncestorOf(window.protectionHistoryButton_));
    const QRect historyBounds(window.protectionHistoryButton_->mapTo(overviewScroll->viewport(), QPoint()),
                              window.protectionHistoryButton_->size());
    QVERIFY(overviewScroll->viewport()->rect().contains(historyBounds));
    QCOMPARE(window.protectionSettingsButton_->text(), QStringLiteral("保护"));
    QVERIFY(overviewScroll->widget() == overview);
    const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
    if (!screenshotRoot.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshotRoot));
        QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(QStringLiteral("overview-recent-records.png"))));
    }

    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    const auto closeDetailsOnExit = qScopeGuard([]() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    bool detailsVerified = false;
    QTimer::singleShot(0, &window, [&detailsVerified, dialogDetails, processDetailCount, processRootCount,
                                  screenshotRoot, &window]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        const auto closeDialogOnExit = qScopeGuard([dialog]() { dialog->reject(); });
        auto* text = dialog->findChild<QPlainTextEdit*>(QStringLiteral("overviewDetailsText"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        if (dialog->objectName() != QStringLiteral("overviewDetailsDialog")
            || text == nullptr || buttons == nullptr
            || buttons->button(QDialogButtonBox::Close) == nullptr) {
            dialog->reject();
            return;
        }
        detailsVerified = dialog->windowTitle() == QStringLiteral("自动保护记录（本次运行，最近 5 次尝试）")
            && text->toPlainText() == dialogDetails
            && text->isReadOnly()
            && text->textInteractionFlags().testFlag(Qt::TextSelectableByMouse)
            && buttons->standardButtons() == QDialogButtonBox::Close
            && dialog->findChild<QPushButton*>(QStringLiteral("copyOverviewDetailsButton")) != nullptr
            && dialog->findChildren<QAbstractButton*>().size() == 2
            && window.processDetails_.size() == processDetailCount
            && window.processTree_->topLevelItemCount() == processRootCount;
        if (!screenshotRoot.isEmpty()) {
            detailsVerified = detailsVerified && dialog->grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("overview-record-details.png")));
        }
        buttons->button(QDialogButtonBox::Close)->click();
        detailsVerified = detailsVerified && !dialog->isVisible();
    });
    modalTimeout.start(2000);
    window.protectionHistoryButton_->click();
    modalTimeout.stop();
    QVERIFY(detailsVerified);
    QVERIFY(QApplication::activeModalWidget() == nullptr);

    auto snapshot = syntheticSnapshot(1);
    snapshot.memoryAvailableBytes = 256 * kMiB;
    snapshot.memoryUsedBytes = snapshot.memoryTotalBytes - snapshot.memoryAvailableBytes;
    snapshot.swapFreeBytes = 64 * kMiB;
    snapshot.swapUsedBytes = snapshot.swapTotalBytes - snapshot.swapFreeBytes;
    snapshot.memoryPressureReadable = true;
    snapshot.memoryPressureSomeAvg10 = 28.0;
    snapshot.memoryPressureFullAvg10 = 12.0;
    window.applySnapshot(snapshot);
    QVERIFY(window.memoryNotice_->isVisible());
    for (const bool applicationFont : {false, true}) {
        for (const int pointSize : {10, 18, 26, 10}) {
            QFont font = normalFont;
            font.setPointSize(pointSize);
            if (applicationFont) {
                qApp->setFont(font);
            } else {
                window.setFont(font);
            }
            QCoreApplication::processEvents();
            const auto actionsFit = [overviewScroll, overviewActions, pointSize, &window]() {
                if (overviewScroll->widget()->width() > overviewScroll->viewport()->width()) {
                    return false;
                }
                std::array<QRect, 3> buttonBounds;
                std::size_t buttonIndex = 0;
                for (const auto* button : {window.memoryNotice_, window.protectionSettingsButton_,
                                           window.protectionHistoryButton_}) {
                    const QRect bounds(button->mapTo(overviewActions, QPoint()), button->size());
                    if (!overviewActions->rect().contains(bounds)
                        || button->width() < button->sizeHint().width()
                        || button->height() < button->sizeHint().height()) {
                        return false;
                    }
                    buttonBounds[buttonIndex++] = bounds;
                }
                for (std::size_t first = 0; first < buttonBounds.size(); ++first) {
                    for (std::size_t second = first + 1; second < buttonBounds.size(); ++second) {
                        if (buttonBounds[first].intersects(buttonBounds[second])) {
                            return false;
                        }
                    }
                }
                if (pointSize == 10
                    && (buttonBounds[0].center().y() != buttonBounds[1].center().y()
                        || buttonBounds[1].center().y() != buttonBounds[2].center().y())) {
                    return false;
                }
                return true;
            };
            const bool fits = QTest::qWaitFor(actionsFit, 1000);
            if (!screenshotRoot.isEmpty()) {
                overviewScroll->verticalScrollBar()->setValue(0);
                QCoreApplication::processEvents();
                QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                    QStringLiteral("overview-actions-%1-%2pt.png")
                        .arg(applicationFont ? QStringLiteral("application") : QStringLiteral("window"))
                        .arg(pointSize))));
            }
            QVERIFY2(fits, qPrintable(QStringLiteral("Warnings, protection and history must fit at %1pt: viewport %2px, overview %3px, actions %4px")
                                         .arg(pointSize).arg(overviewScroll->viewport()->width())
                                         .arg(overviewScroll->widget()->width()).arg(overviewActions->width())));
            if (pointSize == 10) {
                QVERIFY(QTest::qWaitFor([overviewScroll]() {
                    return overviewScroll->verticalScrollBar()->maximum() == 0;
                }, 1000));
            }
            for (auto* button : {window.memoryNotice_, window.protectionSettingsButton_,
                                 window.protectionHistoryButton_}) {
                overviewScroll->ensureWidgetVisible(button, 0, 0);
                QCoreApplication::processEvents();
                const QRect bounds(button->mapTo(overviewScroll->viewport(), QPoint()), button->size());
                QVERIFY(overviewScroll->viewport()->rect().contains(bounds));
            }
        }
        window.setFont(QFont());
    }
}

void GuiSmokeTest::abnormalGrowthProtectionRechecksOtherCandidates()
{
    if (::geteuid() == 0) {
        QSKIP("requires MemMonitor and the child processes to run as a non-root user");
    }

    std::array<QProcess, 2> children;
    const auto stopChildren = qScopeGuard([&children]() {
        for (QProcess& child : children) {
            if (child.state() != QProcess::NotRunning) {
                child.kill();
                child.waitForFinished(1000);
            }
        }
    });
    auto snapshot = syntheticSnapshot(0);
    snapshot.timestamp = QDateTime::currentDateTime();
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes / 20;
    for (QProcess& child : children) {
        child.start(QStringLiteral("/bin/sleep"), {QStringLiteral("30")});
        QVERIFY(child.waitForStarted());
        const qint64 pid = child.processId();
        QVERIFY(pid > 0);
        QFile statFile(QStringLiteral("/proc/%1/stat").arg(pid));
        QVERIFY(statFile.open(QIODevice::ReadOnly));
        const QByteArray stat = statFile.readAll();
        const qsizetype closingName = stat.lastIndexOf(')');
        QVERIFY(closingName > 0);
        const QList<QByteArray> fields = stat.mid(closingName + 1).simplified().split(' ');
        QVERIFY(fields.size() > 19);
        bool startTimeOk = false;
        const std::uint64_t startTime = fields.at(19).toULongLong(&startTimeOk);
        QVERIFY(startTimeOk);
        memonitor::ProcessMemory process;
        process.pid = pid;
        process.uid = static_cast<std::uint64_t>(::getuid());
        process.startTimeTicks = startTime;
        process.name = QStringLiteral("memonitor-pending-growth-test");
        process.pssExact = true;
        process.pssBytes = 1024;
        snapshot.processes.push_back(process);
    }

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.abnormalProcessTerminationEnabled_ = true;
    window.abnormalGrowthPercent_ = 10;
    QDBusConnection::sessionBus();
    rlimit savedDescriptorLimit{};
    QVERIFY(::getrlimit(RLIMIT_NOFILE, &savedDescriptorLimit) == 0);
    bool restrictDescriptors = false;
    int restrictResult = -1;
    int allocationError = 0;
    std::array<int, 64> reservedDescriptors{};
    std::size_t reservedDescriptorCount = 0;
    bool leaveDescriptorForPidFd = false;
    int pressureReads = 0;
    window.protectionMemoryReader_ = [&]() {
        ++pressureReads;
        if (restrictDescriptors) {
            rlimit restrictedLimit = savedDescriptorLimit;
            restrictedLimit.rlim_cur = std::min(savedDescriptorLimit.rlim_cur, rlim_t{64});
            restrictResult = ::setrlimit(RLIMIT_NOFILE, &restrictedLimit);
            if (restrictResult == 0) {
                while (reservedDescriptorCount < reservedDescriptors.size()) {
                    const int descriptor = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
                    if (descriptor < 0) {
                        allocationError = errno;
                        break;
                    }
                    reservedDescriptors[reservedDescriptorCount++] = descriptor;
                }
                if (leaveDescriptorForPidFd && reservedDescriptorCount > 0) {
                    ::close(reservedDescriptors[--reservedDescriptorCount]);
                }
            }
        }
        return snapshot;
    };
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(window.processGrowthSamples_.size(), 2);

    snapshot.timestamp = snapshot.timestamp.addMSecs(1500);
    snapshot.processes[0].pssBytes += snapshot.memoryTotalBytes / 4;
    snapshot.processes[1].pssBytes += snapshot.memoryTotalBytes / 8;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    restrictDescriptors = true;
    int restoreResult = -1;
    {
        const auto restoreDescriptorLimit = qScopeGuard([&]() {
            restoreResult = ::setrlimit(RLIMIT_NOFILE, &savedDescriptorLimit);
            for (std::size_t index = 0; index < reservedDescriptorCount; ++index) {
                ::close(reservedDescriptors[index]);
            }
            reservedDescriptorCount = 0;
        });
        window.checkAbnormalGrowthProtection(snapshot);
    }
    restrictDescriptors = false;
    QVERIFY(restrictResult == 0);
    QVERIFY(restoreResult == 0);
    QCOMPARE(allocationError, EMFILE);
    QCOMPARE(pressureReads, 1);
    QVERIFY(!children[0].waitForFinished(10));
    QVERIFY(children[0].state() != QProcess::NotRunning);
    const qint64 firstPid = snapshot.processes.constFirst().pid;
    QVERIFY(!window.processGrowthSamples_.value(firstPid).terminationSent);
    QCOMPARE(window.recentProtectionAttempts_.size(), 1);
    QVERIFY(window.recentProtectionAttempts_.constFirst().contains(QStringLiteral("未发送 SIGKILL")));
    QVERIFY(window.recentProtectionAttempts_.constFirst().contains(QString::fromLocal8Bit(std::strerror(EMFILE))));
    const auto pendingSince = window.processGrowthSamples_.value(firstPid).pendingSince;
    QCOMPARE(window.processGrowthSamples_.value(firstPid).pendingGrowthBytes, snapshot.memoryTotalBytes / 4);

    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    restrictDescriptors = true;
    leaveDescriptorForPidFd = true;
    {
        const auto restoreDescriptorLimit = qScopeGuard([&]() {
            restoreResult = ::setrlimit(RLIMIT_NOFILE, &savedDescriptorLimit);
            for (std::size_t index = 0; index < reservedDescriptorCount; ++index) {
                ::close(reservedDescriptors[index]);
            }
            reservedDescriptorCount = 0;
        });
        window.checkAbnormalGrowthProtection(snapshot);
    }
    restrictDescriptors = false;
    QVERIFY(restrictResult == 0);
    QVERIFY(restoreResult == 0);
    QCOMPARE(allocationError, EMFILE);
    QCOMPARE(pressureReads, 2);
    QVERIFY(!children[0].waitForFinished(10));
    QVERIFY(!window.processGrowthSamples_.value(firstPid).terminationSent);
    QCOMPARE(window.processGrowthSamples_.value(firstPid).pendingGrowthBytes, snapshot.memoryTotalBytes / 4);
    QCOMPARE(window.processGrowthSamples_.value(firstPid).pendingSince, pendingSince);
    QCOMPARE(window.recentProtectionAttempts_.size(), 2);
    QVERIFY(window.recentProtectionAttempts_.constFirst().contains(QString::fromLocal8Bit(std::strerror(EMFILE))));

    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(pressureReads, 3);
    QCOMPARE(window.processGrowthSamples_.value(firstPid).pendingSince, pendingSince);
    QVERIFY(children[0].waitForFinished(1000));
    QCOMPARE(children[0].exitStatus(), QProcess::CrashExit);
    QCOMPARE(children[0].exitCode(), SIGKILL);
    QVERIFY(children[1].state() != QProcess::NotRunning);
    const qint64 pendingPid = snapshot.processes.at(1).pid;
    QCOMPARE(window.processGrowthSamples_.value(pendingPid).pendingGrowthBytes, snapshot.memoryTotalBytes / 8);

    snapshot.processes.removeAt(0);
    snapshot.timestamp = snapshot.timestamp.addMSecs(250);
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes / 2;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(pressureReads, 4);
    QVERIFY(children[1].state() != QProcess::NotRunning);
    QVERIFY(!window.processGrowthSamples_.value(pendingPid).terminationSent);

    snapshot.timestamp = snapshot.timestamp.addMSecs(250);
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes / 20;
    snapshot.collectionStartedAt = std::chrono::steady_clock::now();
    window.checkAbnormalGrowthProtection(snapshot);
    QCOMPARE(pressureReads, 5);
    QVERIFY(children[1].waitForFinished(1000));
    QCOMPARE(children[1].exitStatus(), QProcess::CrashExit);
    QCOMPARE(children[1].exitCode(), SIGKILL);
    QVERIFY(window.processGrowthSamples_.value(pendingPid).terminationSent);
}

void GuiSmokeTest::warningNotificationsUsePlainTextAndRearm()
{
    if (!qEnvironmentVariableIsSet("MEMONITOR_TEST_NOTIFICATION_BUS")) {
        QSKIP("Notification delivery is checked in a separate private D-Bus session");
    }
    auto bus = QDBusConnection::sessionBus();
    QVERIFY(bus.isConnected());
    NotificationReceiver receiver;
    QVERIFY(bus.registerService(QStringLiteral("org.freedesktop.Notifications")));
    const auto unregisterService = qScopeGuard([&bus]() {
        bus.unregisterService(QStringLiteral("org.freedesktop.Notifications"));
    });
    QVERIFY(bus.registerObject(QStringLiteral("/org/freedesktop/Notifications"), &receiver,
                               QDBusConnection::ExportAllSlots));
    const auto unregisterObject = qScopeGuard([&bus]() {
        bus.unregisterObject(QStringLiteral("/org/freedesktop/Notifications"));
    });
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    delete window.trayIcon_;
    window.trayIcon_ = nullptr;
    window.notificationsEnabled_ = true;
    window.processWarningPercent_ = 40;
    auto snapshot = syntheticSnapshot(1);
    auto& process = snapshot.processes[0];
    process.name = QStringLiteral("fixture-<b>%1 &\"worker\"</b>");
    const std::uint64_t boundary = snapshot.memoryTotalBytes / 100 * 40
        + snapshot.memoryTotalBytes % 100 * 40 / 100;
    process.pssBytes = boundary;
    window.checkWarnings(snapshot);
    QVERIFY(window.warnedProcesses_.isEmpty());
    process.pssBytes = boundary + 1;
    const auto waitForMessages = [&receiver](qsizetype count) {
        return QTest::qWaitFor([&]() { return receiver.receivedBodies.size() >= count; }, 1000)
            && receiver.receivedBodies.size() == count;
    };
    window.checkWarnings(snapshot);
    QVERIFY(waitForMessages(1));
    QVERIFY(receiver.receivedBodies.constFirst().contains(process.name.toHtmlEscaped()));
    QVERIFY(!receiver.receivedBodies.constFirst().contains(QStringLiteral("<b>")));
    QVERIFY(receiver.receivedBodies.constFirst().contains(QStringLiteral("&lt;b&gt;%1 &amp;&quot;")));
    QVERIFY(receiver.receivedBodies.constFirst().contains(QStringLiteral("40%")));
    QVERIFY(!receiver.receivedBodies.constFirst().contains(QStringLiteral("40%%")));
    QCOMPARE(receiver.receivedSummaries.constFirst(), QStringLiteral("MemMonitor 实际内存警告"));
    const auto& firstNotification = receiver.receivedNotifications.constFirst();
    QCOMPARE(firstNotification.application, QStringLiteral("MemMonitor"));
    QCOMPARE(firstNotification.replacesId, uint(0));
    QVERIFY(firstNotification.icon.isEmpty());
    QVERIFY(firstNotification.actions.isEmpty());
    QCOMPARE(firstNotification.hints.value(QStringLiteral("urgency")).toUInt(), uint(2));
    QCOMPARE(firstNotification.timeout, 9000);
    window.checkWarnings(snapshot);
    QCOMPARE(window.warnedProcesses_.size(), 1);
    QCOMPARE(receiver.receivedBodies.size(), 1);

    const QString originalIdentity = QStringLiteral("%1:%2").arg(process.pid).arg(process.startTimeTicks);
    ++process.startTimeTicks;
    window.checkWarnings(snapshot);
    QVERIFY(waitForMessages(2));
    QCOMPARE(window.warnedProcesses_.size(), 1);
    QVERIFY(!window.warnedProcesses_.contains(originalIdentity));
    QVERIFY(window.warnedProcesses_.contains(QStringLiteral("%1:%2").arg(process.pid).arg(process.startTimeTicks)));
    process.pssExact = false;
    window.checkWarnings(snapshot);
    QCOMPARE(window.warnedProcesses_.size(), 1);
    process.pssExact = true;
    window.checkWarnings(snapshot);
    QCOMPARE(window.warnedProcesses_.size(), 1);
    QCoreApplication::processEvents();
    QCOMPARE(receiver.receivedBodies.size(), 2);

    process.pssBytes = boundary;
    window.checkWarnings(snapshot);
    QVERIFY(window.warnedProcesses_.isEmpty());
    process.pssBytes = boundary + 1;
    window.notificationsEnabled_ = false;
    window.checkWarnings(snapshot);
    QVERIFY(window.warnedProcesses_.isEmpty());
    window.notificationsEnabled_ = true;
    window.checkWarnings(snapshot);
    QVERIFY(waitForMessages(3));

    process.pssBytes = 1024;
    process.swapPssBytes = snapshot.memoryTotalBytes;
    window.checkWarnings(snapshot);
    QVERIFY(window.warnedProcesses_.isEmpty());
    QCOMPARE(receiver.receivedBodies.size(), 3);

    window.processWarningPercent_ = 100;
    window.availableMemoryWarningEnabled_ = true;
    window.availableMemoryWarningPercent_ = 10;
    snapshot.memoryTotalBytes = 100 * kMiB;
    snapshot.memoryAvailableBytes = 10 * kMiB;
    snapshot.memoryUsedBytes = snapshot.memoryTotalBytes - snapshot.memoryAvailableBytes;
    memonitor::ZramDevice zram;
    zram.name = QStringLiteral("zram-fixture");
    zram.statisticsReadable = true;
    zram.memoryUsedBytes = 2 * kMiB;
    snapshot.zramDevices = {zram};
    window.checkWarnings(snapshot);
    QVERIFY(!window.availableMemoryWarningActive_);
    snapshot.memoryAvailableBytes -= 1;
    window.checkWarnings(snapshot);
    QVERIFY(waitForMessages(4));
    QVERIFY(window.availableMemoryWarningActive_);
    QVERIFY(receiver.receivedBodies.constLast().contains(QStringLiteral("MemAvailable")));
    QVERIFY(receiver.receivedBodies.constLast().contains(QStringLiteral("10%")));
    window.checkWarnings(snapshot);
    QCOMPARE(receiver.receivedBodies.size(), 4);
    snapshot.memoryAvailableBytes = 10 * kMiB;
    window.checkWarnings(snapshot);
    QVERIFY(!window.availableMemoryWarningActive_);
    snapshot.memoryAvailableBytes -= 1;
    window.checkWarnings(snapshot);
    QVERIFY(waitForMessages(5));

    snapshot.memoryInfoComplete = false;
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes;
    window.checkWarnings(snapshot);
    QVERIFY(window.availableMemoryWarningActive_);
    snapshot.memoryInfoComplete = true;
    snapshot.memoryAvailableBytes = 10 * kMiB - 1;
    window.checkWarnings(snapshot);
    QCoreApplication::processEvents();
    QCOMPARE(receiver.receivedBodies.size(), 5);
    snapshot.memoryAvailableBytes = 10 * kMiB;
    window.checkWarnings(snapshot);
    QVERIFY(!window.availableMemoryWarningActive_);
    snapshot.memoryAvailableBytes -= 1;
    snapshot.memoryInfoReadable = false;
    window.checkWarnings(snapshot);
    QVERIFY(!window.availableMemoryWarningActive_);
    snapshot.memoryInfoReadable = true;
    snapshot.memoryTotalBytes = 0;
    window.checkWarnings(snapshot);
    QVERIFY(!window.availableMemoryWarningActive_);
    snapshot.memoryTotalBytes = 100 * kMiB;
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes + 1;
    window.checkWarnings(snapshot);
    QVERIFY(!window.availableMemoryWarningActive_);
    snapshot.memoryAvailableBytes = 10 * kMiB - 1;
    window.checkWarnings(snapshot);
    QVERIFY(waitForMessages(6));

    window.availableMemoryWarningActive_ = false;
    window.availableMemoryWarningMode_ = 1;
    window.availableMemoryWarningMiB_ = 8;
    snapshot.memoryAvailableBytes = 8 * kMiB;
    window.checkWarnings(snapshot);
    QVERIFY(!window.availableMemoryWarningActive_);
    snapshot.memoryAvailableBytes -= 1;
    window.checkWarnings(snapshot);
    QVERIFY(waitForMessages(7));
    QVERIFY(receiver.receivedBodies.constLast().contains(QStringLiteral("8 MiB")));
    window.checkWarnings(snapshot);
    QCOMPARE(receiver.receivedBodies.size(), 7);
    snapshot.memoryAvailableBytes = 8 * kMiB;
    window.checkWarnings(snapshot);
    QVERIFY(!window.availableMemoryWarningActive_);
    snapshot.memoryAvailableBytes -= 1;
    window.notificationsEnabled_ = false;
    window.checkWarnings(snapshot);
    QVERIFY(!window.availableMemoryWarningActive_);
    window.notificationsEnabled_ = true;
    window.checkWarnings(snapshot);
    QVERIFY(waitForMessages(8));

    window.notificationsEnabled_ = true;
    window.processWarningPercent_ = 90;
    window.availableMemoryWarningEnabled_ = false;
    window.availableMemoryWarningActive_ = false;
    snapshot.memoryAvailableBytes = 12 * kMiB;
    snapshot.memoryUsedBytes = snapshot.memoryTotalBytes - snapshot.memoryAvailableBytes;
    process.pssBytes = 50 * kMiB;
    window.applySnapshot(snapshot);
    auto* processItem = findProcess(window.processTree_, process.pid);
    QVERIFY(processItem != nullptr);
    QCOMPARE(processItem->foreground(2).style(), Qt::NoBrush);

    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    bool thresholdsSaved = false;
    QTimer::singleShot(0, &window, [&thresholdsSaved]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        auto rejectOnFailure = qScopeGuard([dialog]() { dialog->reject(); });
        auto* notifications = dialog->findChild<QCheckBox*>(QStringLiteral("notificationsSetting"));
        auto* processThreshold = dialog->findChild<QSpinBox*>(QStringLiteral("processWarningPercentSetting"));
        auto* available = dialog->findChild<QCheckBox*>(QStringLiteral("availableMemoryWarningSetting"));
        auto* mode = dialog->findChild<QComboBox*>(QStringLiteral("availableMemoryWarningModeSetting"));
        auto* percent = dialog->findChild<QSpinBox*>(QStringLiteral("availableMemoryWarningPercentSetting"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(notifications != nullptr && processThreshold != nullptr && available != nullptr
                && mode != nullptr && percent != nullptr && buttons != nullptr);
        QVERIFY(buttons->button(QDialogButtonBox::Ok) != nullptr);
        notifications->setChecked(true);
        processThreshold->setValue(45);
        available->setChecked(true);
        mode->setCurrentIndex(mode->findData(0));
        percent->setValue(20);
        thresholdsSaved = true;
        rejectOnFailure.dismiss();
        buttons->button(QDialogButtonBox::Ok)->click();
    });
    modalTimeout.start(2000);
    window.showSettings();
    modalTimeout.stop();
    QVERIFY(thresholdsSaved);
    QVERIFY(waitForMessages(9));
    QVERIFY(receiver.receivedBodies.constLast().contains(QStringLiteral("45%")));
    QVERIFY(receiver.receivedBodies.constLast().contains(QStringLiteral("20%")));
    QVERIFY(window.warnedProcesses_.contains(QStringLiteral("%1:%2").arg(process.pid).arg(process.startTimeTicks)));
    QVERIFY(window.availableMemoryWarningActive_);
    QVERIFY(processItem->foreground(2).style() != Qt::NoBrush);
    QCOMPARE(processItem->foreground(0), processItem->foreground(2));
    window.checkWarnings(snapshot);
    QCoreApplication::processEvents();
    QCOMPARE(receiver.receivedBodies.size(), 9);

    for (const bool changeProcessWarning : {true, false}) {
        bool thresholdSaved = false;
        QTimer::singleShot(0, &window, [&thresholdSaved, changeProcessWarning]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (dialog == nullptr) {
                return;
            }
            auto rejectOnFailure = qScopeGuard([dialog]() { dialog->reject(); });
            auto* threshold = dialog->findChild<QSpinBox*>(changeProcessWarning
                ? QStringLiteral("processWarningPercentSetting")
                : QStringLiteral("availableMemoryWarningPercentSetting"));
            auto* buttons = dialog->findChild<QDialogButtonBox*>();
            QVERIFY(threshold != nullptr && buttons != nullptr);
            QVERIFY(buttons->button(QDialogButtonBox::Ok) != nullptr);
            threshold->setValue(changeProcessWarning ? 46 : 21);
            thresholdSaved = true;
            rejectOnFailure.dismiss();
            buttons->button(QDialogButtonBox::Ok)->click();
        });
        modalTimeout.start(2000);
        window.showSettings();
        modalTimeout.stop();
        QVERIFY(thresholdSaved);
        const qsizetype expectedMessages = changeProcessWarning ? 10 : 11;
        QVERIFY(waitForMessages(expectedMessages));
        const QString body = receiver.receivedBodies.constLast();
        QCOMPARE(body.contains(QStringLiteral("精确驻留 PSS")), changeProcessWarning);
        QCOMPARE(body.contains(QStringLiteral("MemAvailable")), !changeProcessWarning);
        QVERIFY(body.contains(changeProcessWarning ? QStringLiteral("46%") : QStringLiteral("21%")));
        QVERIFY(window.warnedProcesses_.contains(QStringLiteral("%1:%2").arg(process.pid).arg(process.startTimeTicks)));
        QVERIFY(window.availableMemoryWarningActive_);
        window.checkWarnings(snapshot);
        QCoreApplication::processEvents();
        QCOMPARE(receiver.receivedBodies.size(), expectedMessages);
    }

    window.notificationsEnabled_ = false;
    const QSet<QString> warningsBeforeTest = window.warnedProcesses_;
    bool testClicked = false;
    QTimer::singleShot(0, &window, [&testClicked]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        const auto rejectOnExit = qScopeGuard([dialog]() { dialog->reject(); });
        auto* testButton = dialog->findChild<QPushButton*>(QStringLiteral("testNotificationButton"));
        QVERIFY(testButton != nullptr);
        QVERIFY(testButton->isEnabled());
        testButton->click();
        testClicked = true;
    });
    modalTimeout.start(2000);
    window.showSettings();
    modalTimeout.stop();
    QVERIFY(testClicked);
    QVERIFY(waitForMessages(12));
    QCOMPARE(receiver.receivedSummaries.constLast(), QStringLiteral("MemMonitor 测试通知"));
    QVERIFY(receiver.receivedBodies.constLast().contains(QStringLiteral("不表示当前内存不足")));
    QVERIFY(!window.notificationsEnabled_);
    QCOMPARE(window.warnedProcesses_, warningsBeforeTest);
    QVERIFY(window.availableMemoryWarningActive_);
    QCOMPARE(receiver.receivedNotifications.constLast().application, QStringLiteral("MemMonitor"));
    QCOMPARE(receiver.receivedNotifications.constLast().timeout, 9000);

    snapshot = syntheticSnapshot(0);
    snapshot.memoryTotalBytes = 100 * kMiB;
    snapshot.memoryAvailableBytes = 4 * kMiB;
    snapshot.memoryUsedBytes = snapshot.memoryTotalBytes - snapshot.memoryAvailableBytes;
    window.notificationsEnabled_ = true;
    for (const int initialMode : {0, 1}) {
        window.availableMemoryWarningMode_ = initialMode;
        window.availableMemoryWarningPercent_ = 20;
        window.availableMemoryWarningMiB_ = 20;
        window.availableMemoryWarningActive_ = false;
        const qsizetype messagesBeforeSnapshot = receiver.receivedBodies.size();
        window.applySnapshot(snapshot);
        QVERIFY(waitForMessages(messagesBeforeSnapshot + 1));
        QVERIFY(window.availableMemoryWarningActive_);

        for (const bool changeActiveThreshold : {false, true}) {
            const qsizetype messagesBeforeSave = receiver.receivedBodies.size();
            const int previousPercent = window.availableMemoryWarningPercent_;
            const int previousMiB = window.availableMemoryWarningMiB_;
            const int editedMode = changeActiveThreshold ? initialMode : 1 - initialMode;
            bool thresholdSaved = false;
            QTimer::singleShot(0, &window, [&thresholdSaved, initialMode, editedMode]() {
                auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (dialog == nullptr) {
                    return;
                }
                auto rejectOnFailure = qScopeGuard([dialog]() { dialog->reject(); });
                auto* mode = dialog->findChild<QComboBox*>(QStringLiteral("availableMemoryWarningModeSetting"));
                auto* threshold = dialog->findChild<QSpinBox*>(editedMode == 0
                    ? QStringLiteral("availableMemoryWarningPercentSetting")
                    : QStringLiteral("availableMemoryWarningMiBSetting"));
                auto* buttons = dialog->findChild<QDialogButtonBox*>();
                QVERIFY(mode != nullptr && threshold != nullptr && buttons != nullptr);
                QVERIFY(buttons->button(QDialogButtonBox::Ok) != nullptr);
                mode->setCurrentIndex(mode->findData(editedMode));
                threshold->setValue(threshold->value() + 1);
                mode->setCurrentIndex(mode->findData(initialMode));
                thresholdSaved = true;
                rejectOnFailure.dismiss();
                buttons->button(QDialogButtonBox::Ok)->click();
            });
            modalTimeout.start(2000);
            window.showSettings();
            modalTimeout.stop();
            QVERIFY(thresholdSaved);
            QVERIFY(window.availableMemoryWarningActive_);
            QCOMPARE(window.availableMemoryWarningMode_, initialMode);
            const int expectedPercent = previousPercent + (editedMode == 0 ? 1 : 0);
            const int expectedMiB = previousMiB + (editedMode == 1 ? 1 : 0);
            QCOMPARE(window.availableMemoryWarningPercent_, expectedPercent);
            QCOMPARE(window.availableMemoryWarningMiB_, expectedMiB);
            QSettings savedSettings(QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
            savedSettings.sync();
            QCOMPARE(savedSettings.status(), QSettings::NoError);
            QCOMPARE(savedSettings.value(QStringLiteral("availableMemoryWarningPercent")).toInt(), expectedPercent);
            QCOMPARE(savedSettings.value(QStringLiteral("availableMemoryWarningMiB")).toInt(), expectedMiB);

            const QString barrier = QStringLiteral("settings-notification-barrier-%1-%2")
                                        .arg(initialMode).arg(changeActiveThreshold);
            window.showWarningNotification(barrier, QString());
            QVERIFY(QTest::qWaitFor([&receiver, &barrier]() {
                return receiver.receivedSummaries.constLast() == barrier;
            }, 1000));
            QCOMPARE(receiver.receivedBodies.size(), messagesBeforeSave + 1 + (changeActiveThreshold ? 1 : 0));
        }
    }
}

void GuiSmokeTest::warningNotificationsRetryAfterTemporaryDeliveryFailure()
{
    if (!qEnvironmentVariableIsSet("MEMONITOR_TEST_NOTIFICATION_BUS")) {
        QSKIP("Notification delivery is checked in a separate private D-Bus session");
    }
    const QString connectionName = QStringLiteral("memonitor-notification-retry-%1")
                                       .arg(QCoreApplication::applicationPid());
    const auto disconnectBus = qScopeGuard([connectionName]() {
        QDBusConnection::disconnectFromBus(connectionName);
    });
    auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, connectionName);
    QVERIFY(bus.isConnected());
    QVERIFY(bus.baseService() != QDBusConnection::sessionBus().baseService());
    QVERIFY(bus.registerService(QStringLiteral("org.freedesktop.Notifications")));
    const auto unregisterService = qScopeGuard([&bus]() {
        bus.unregisterObject(QStringLiteral("/org/freedesktop/Notifications"));
        bus.unregisterService(QStringLiteral("org.freedesktop.Notifications"));
    });
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    delete window.trayIcon_;
    window.trayIcon_ = nullptr;
    window.notificationsEnabled_ = true;
    auto snapshot = syntheticSnapshot(1);
    snapshot.processes[0].pssBytes = snapshot.memoryTotalBytes / 2;
    window.checkWarnings(snapshot);
    QVERIFY(QTest::qWaitFor([&window]() { return window.warnedProcesses_.isEmpty(); }, 1000));

    NotificationReceiver receiver;
    QVERIFY(bus.registerObject(QStringLiteral("/org/freedesktop/Notifications"), &receiver,
                               QDBusConnection::ExportAllSlots));
    window.checkWarnings(snapshot);
    QVERIFY(QTest::qWaitFor([&receiver]() { return receiver.receivedBodies.size() == 1; }, 1000));
    window.checkWarnings(snapshot);
    QCoreApplication::processEvents();
    QCOMPARE(receiver.receivedBodies.size(), 1);
    QCOMPARE(window.warnedProcesses_.size(), 1);

    snapshot.processes[0].pssBytes = 1;
    window.availableMemoryWarningEnabled_ = true;
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes / 20;
    bus.unregisterObject(QStringLiteral("/org/freedesktop/Notifications"));
    window.checkWarnings(snapshot);
    QVERIFY(QTest::qWaitFor([&window]() { return !window.availableMemoryWarningActive_; }, 1000));
    QVERIFY(bus.registerObject(QStringLiteral("/org/freedesktop/Notifications"), &receiver,
                               QDBusConnection::ExportAllSlots));
    window.checkWarnings(snapshot);
    QVERIFY(QTest::qWaitFor([&receiver]() { return receiver.receivedBodies.size() == 2; }, 1000));
    QVERIFY(receiver.receivedBodies.constLast().contains(QStringLiteral("MemAvailable")));
    window.checkWarnings(snapshot);
    QCoreApplication::processEvents();
    QCOMPARE(receiver.receivedBodies.size(), 2);
    QVERIFY(window.availableMemoryWarningActive_);
    QVERIFY(QTest::qWaitFor([&window]() {
        return window.pendingProcessWarningTokens_.isEmpty() && !window.pendingAvailableWarningToken_;
    }, 1000));

    bus.unregisterObject(QStringLiteral("/org/freedesktop/Notifications"));
    NotificationReceiverWithoutIntrospection delayedReceiver;
    delayedReceiver.deferReplies = true;
    QVERIFY(bus.registerVirtualObject(QStringLiteral("/org/freedesktop/Notifications"), &delayedReceiver));
    auto recovered = snapshot;
    recovered.memoryAvailableBytes = recovered.memoryTotalBytes / 2;
    window.checkWarnings(recovered);
    QVERIFY(window.warnedProcesses_.isEmpty());
    QVERIFY(!window.availableMemoryWarningActive_);

    snapshot.processes[0].pssBytes = snapshot.memoryTotalBytes / 2;
    const auto verifyDeferredFailure = [&]() {
        const qsizetype previousMessages = delayedReceiver.notifications.size();
        window.checkWarnings(snapshot);
        QVERIFY(QTest::qWaitFor([&]() {
            return delayedReceiver.notifications.size() == previousMessages + 1;
        }, 1000));
        QCOMPARE(window.pendingProcessWarningTokens_.size(), 1);
        QVERIFY(window.pendingAvailableWarningToken_.has_value());
        const std::uint64_t previousToken = *window.pendingAvailableWarningToken_;
        const QDBusMessage deferredNotification = delayedReceiver.notifications.constLast();

        auto unreadable = recovered;
        unreadable.memoryInfoReadable = false;
        window.checkWarnings(unreadable);
        QCOMPARE(window.pendingProcessWarningTokens_.size(), 1);
        QCOMPARE(window.pendingAvailableWarningToken_.value_or(0), previousToken);

        window.checkWarnings(recovered);
        QVERIFY(window.warnedProcesses_.isEmpty());
        QVERIFY(!window.availableMemoryWarningActive_);
        QVERIFY(window.pendingProcessWarningTokens_.isEmpty());
        QVERIFY(!window.pendingAvailableWarningToken_);

        delayedReceiver.deferReplies = false;
        window.checkWarnings(snapshot);
        QVERIFY(QTest::qWaitFor([&]() {
            return delayedReceiver.notifications.size() == previousMessages + 2
                && window.pendingProcessWarningTokens_.isEmpty() && !window.pendingAvailableWarningToken_;
        }, 1000));
        QCOMPARE(window.warnedProcesses_.size(), 1);
        QVERIFY(window.availableMemoryWarningActive_);

        QVERIFY(bus.send(deferredNotification.createErrorReply(
            QStringLiteral("org.freedesktop.DBus.Error.Failed"), QStringLiteral("Delayed delivery failed"))));
        const auto barrierDelivered = std::make_shared<bool>(false);
        window.showWarningNotification(QStringLiteral("late-failure-barrier"), QString(),
                                       [barrierDelivered](bool delivered) { *barrierDelivered = delivered; });
        QVERIFY(QTest::qWaitFor([barrierDelivered]() { return *barrierDelivered; }, 1000));
        QCOMPARE(window.warnedProcesses_.size(), 1);
        QVERIFY(window.availableMemoryWarningActive_);
        QVERIFY(window.pendingProcessWarningTokens_.isEmpty());
        QVERIFY(!window.pendingAvailableWarningToken_);
        window.checkWarnings(snapshot);
        QVERIFY(window.pendingProcessWarningTokens_.isEmpty());
        QVERIFY(!window.pendingAvailableWarningToken_);
        QCOMPARE(delayedReceiver.notifications.size(), previousMessages + 3);
    };
    verifyDeferredFailure();
}

void GuiSmokeTest::warningNotificationsSkipIntrospection()
{
    if (!qEnvironmentVariableIsSet("MEMONITOR_TEST_NOTIFICATION_BUS")) {
        QSKIP("Notification delivery is checked in a separate private D-Bus session");
    }
    const QDBusConnection senderBus = QDBusConnection::sessionBus();
    QVERIFY(senderBus.isConnected());
    const QString connectionName = QStringLiteral("memonitor-notification-introspection-%1")
                                       .arg(QCoreApplication::applicationPid());
    const auto disconnectBus = qScopeGuard([connectionName]() {
        QDBusConnection::disconnectFromBus(connectionName);
    });
    auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, connectionName);
    QVERIFY(bus.isConnected());
    QVERIFY(bus.baseService() != senderBus.baseService());
    NotificationReceiverWithoutIntrospection receiver;
    QVERIFY(bus.registerService(QStringLiteral("org.freedesktop.Notifications")));
    const auto unregisterService = qScopeGuard([&bus]() {
        bus.unregisterService(QStringLiteral("org.freedesktop.Notifications"));
    });
    QVERIFY(bus.registerVirtualObject(QStringLiteral("/org/freedesktop/Notifications"), &receiver));
    const auto unregisterObject = qScopeGuard([&bus]() {
        bus.unregisterObject(QStringLiteral("/org/freedesktop/Notifications"));
    });
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    delete window.trayIcon_;
    window.trayIcon_ = nullptr;
    const QString title = QStringLiteral("Notification without introspection");
    const QString body = QStringLiteral("fixture <b>%1 & literal</b>");
    window.showWarningNotification(title, body);
    QVERIFY(QTest::qWaitFor([&receiver]() { return !receiver.notifications.isEmpty(); }, 1000));
    QCOMPARE(receiver.introspectionCalls, 0);
    QCOMPARE(receiver.notifications.size(), qsizetype{1});
    const QDBusMessage& notification = receiver.notifications.constFirst();
    QCOMPARE(notification.service(), senderBus.baseService());
    QCOMPARE(notification.signature(), QStringLiteral("susssasa{sv}i"));
    const QVariantList arguments = notification.arguments();
    QCOMPARE(arguments.size(), qsizetype{8});
    QCOMPARE(arguments.at(3).toString(), title);
    QCOMPARE(arguments.at(4).toString(), body.toHtmlEscaped());
}

#include "gui_zram_warnings_test.moc"
