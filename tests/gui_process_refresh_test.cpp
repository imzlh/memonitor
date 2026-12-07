#include "gui_test_support.h"
#include "window_list_parser.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

void GuiSmokeTest::windowTitlesAndChildProcessIcons()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(2);
    snapshot.processes[0].name = QStringLiteral("fixture-browser");
    snapshot.processes[1].name = QStringLiteral("fixture-renderer");
    auto trackedWindow = syntheticWindow(snapshot.processes.constFirst().pid);
    for (const QString& iconName : {QStringLiteral("utilities-terminal"), QStringLiteral("system-file-manager"),
                                    QStringLiteral("text-editor"), QStringLiteral("application-x-executable")}) {
        if (QIcon::hasThemeIcon(iconName) && !QIcon::fromTheme(iconName).pixmap(20, 20).isNull()) {
            trackedWindow.iconName = iconName;
            break;
        }
    }
    window.windows_ = {trackedWindow};
    window.applySnapshot(snapshot);

    QTreeWidget* tree = window.processTree_;
    QCOMPARE(tree->topLevelItemCount(), 1);
    QTreeWidgetItem* windowRow = tree->topLevelItem(0);
    QCOMPARE(windowRow->text(0), trackedWindow.title);
    QCOMPARE(windowRow->childCount(), 1);
    QVERIFY(!windowRow->icon(0).isNull());
    if (!trackedWindow.iconName.isEmpty()) {
        QVERIFY(!windowRow->icon(0).isNull());
        QVERIFY(!windowRow->icon(0).pixmap(20, 20).isNull());
    }
    QTreeWidgetItem* owner = findProcess(tree, snapshot.processes.at(0).pid);
    QTreeWidgetItem* descendant = findProcess(tree, snapshot.processes.at(1).pid);
    QVERIFY(owner != nullptr);
    QVERIFY(descendant != nullptr);
    QCOMPARE(owner->parent(), windowRow);
    QCOMPARE(descendant->parent(), owner);
    QCOMPARE(owner->text(0), snapshot.processes.at(0).name);
    QCOMPARE(descendant->text(0), snapshot.processes.at(1).name);
    QVERIFY(owner->icon(0).isNull());
    QVERIFY(descendant->icon(0).isNull());
    QVERIFY(!owner->text(0).contains(trackedWindow.title));
    QVERIFY(!descendant->text(0).contains(trackedWindow.title));

    window.processFilter_->setText(trackedWindow.title);
    QVERIFY(!windowRow->isHidden());
    QVERIFY(!owner->isHidden());
    QVERIFY(!descendant->isHidden());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 2 个进程 · 1 个应用"));
    QVERIFY(window.processEmptyLabel_->isHidden());
    window.processFilter_->setText(snapshot.processes.at(1).name);
    QVERIFY(!windowRow->isHidden());
    QVERIFY(!owner->isHidden());
    QVERIFY(!descendant->isHidden());
    QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("匹配 1 个进程 · 1 个应用"));
    window.processFilter_->clear();

    const QPersistentModelIndex windowIndex(tree->indexFromItem(windowRow));
    const QPersistentModelIndex ownerIndex(tree->indexFromItem(owner));
    const QPersistentModelIndex descendantIndex(tree->indexFromItem(descendant));
    snapshot.processes[1].pssBytes += 4096;
    window.applySnapshot(snapshot);
    QVERIFY(windowIndex.isValid());
    QVERIFY(ownerIndex.isValid());
    QVERIFY(descendantIndex.isValid());
    QCOMPARE(windowRow->text(0), trackedWindow.title);
    QCOMPARE(owner->text(0), snapshot.processes.at(0).name);
    QCOMPARE(descendant->text(0), snapshot.processes.at(1).name);
    QVERIFY(owner->icon(0).isNull());
    QVERIFY(descendant->icon(0).isNull());
    for (const QString& title : {QStringLiteral(""), QStringLiteral(" \t ")}) {
        const QJsonObject untitledWindow{
            {QStringLiteral("pid"), static_cast<qint64>(trackedWindow.pid)},
            {QStringLiteral("title"), title},
            {QStringLiteral("appId"), trackedWindow.appId},
            {QStringLiteral("iconName"), trackedWindow.iconName},
        };
        QVector<memonitor::WindowInfo> windows;
        QString error;
        QVERIFY2(memonitor::parseWindowListJson(
                     QJsonDocument(QJsonArray{untitledWindow}).toJson(QJsonDocument::Compact), windows, error),
                 qPrintable(error));
        QCOMPARE(windows.size(), qsizetype(1));
        window.updateTrackedWindows(std::move(windows));
        window.applySnapshot(snapshot);
        QCOMPARE(window.processTree_->topLevelItemCount(), 1);
        windowRow = window.processTree_->topLevelItem(0);
        QCOMPARE(windowRow->text(0), snapshot.processes.at(0).name);
        QVERIFY(windowRow->toolTip(0).contains(QStringLiteral("窗口：标题不可用")));
        QVERIFY(!windowRow->icon(0).isNull());
        QCOMPARE(window.tableSummaryLabel_->text(), QStringLiteral("2 个进程 · 1 个应用"));
        owner = findProcess(tree, snapshot.processes.at(0).pid);
        descendant = findProcess(tree, snapshot.processes.at(1).pid);
        QVERIFY(owner != nullptr);
        QVERIFY(descendant != nullptr);
        QCOMPARE(owner->parent(), windowRow);
        QCOMPARE(descendant->parent(), owner);
    }
}

void GuiSmokeTest::approximateProcessValuesRemainVisibleAndSortable()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(3);
    snapshot.processes[0].pssBytes = 3 * kGiB;
    snapshot.processes[1].pssBytes = 2 * kGiB;
    snapshot.processes[1].pssExact = false;
    snapshot.processes[1].approximate = true;
    snapshot.processes[2].swapPssExact = false;
    snapshot.processes[2].approximate = true;
    window.windows_ = {syntheticWindow(snapshot.processes.constFirst().pid)};
    window.applySnapshot(snapshot);
    auto* exact = findProcess(window.processTree_, snapshot.processes.at(0).pid);
    auto* residentEstimate = findProcess(window.processTree_, snapshot.processes.at(1).pid);
    auto* swapEstimate = findProcess(window.processTree_, snapshot.processes.at(2).pid);
    QVERIFY(exact != nullptr);
    QVERIFY(residentEstimate != nullptr);
    QVERIFY(swapEstimate != nullptr);
    auto* application = exact->parent();
    QVERIFY(application != nullptr);
    QVERIFY(!exact->text(2).startsWith(QStringLiteral("≈")));
    QVERIFY(residentEstimate->text(2).startsWith(QStringLiteral("≈")));
    QVERIFY(!residentEstimate->text(3).startsWith(QStringLiteral("≈")));
    QVERIFY(residentEstimate->text(4).startsWith(QStringLiteral("≈")));
    QVERIFY(residentEstimate->toolTip(2).contains(QStringLiteral("RSS")));
    QVERIFY(residentEstimate->toolTip(2).contains(QStringLiteral("不触发告警")));
    QVERIFY(!swapEstimate->text(2).startsWith(QStringLiteral("≈")));
    QVERIFY(swapEstimate->text(3).startsWith(QStringLiteral("≈")));
    QVERIFY(swapEstimate->text(4).startsWith(QStringLiteral("≈")));
    for (int column = 2; column <= 4; ++column) {
        QVERIFY(application->text(column).startsWith(QStringLiteral("≈")));
    }
    const auto residentIndex = QPersistentModelIndex(window.processTree_->indexFromItem(residentEstimate));
    QCOMPARE(residentEstimate->data(2, Qt::UserRole).toULongLong(), 2 * kGiB);
    window.processTree_->sortItems(2, Qt::DescendingOrder);
    QCOMPARE(exact->child(0), residentEstimate);
    QCOMPARE(exact->child(1), swapEstimate);

    snapshot.processes[1].pssExact = true;
    snapshot.processes[1].approximate = false;
    snapshot.processes[2].swapPssExact = true;
    snapshot.processes[2].approximate = false;
    window.applySnapshot(snapshot);
    QVERIFY(residentIndex.isValid());
    QCOMPARE(QPersistentModelIndex(window.processTree_->indexFromItem(residentEstimate)), residentIndex);
    for (int column = 2; column <= 4; ++column) {
        QVERIFY(!residentEstimate->text(column).startsWith(QStringLiteral("≈")));
        QVERIFY(!swapEstimate->text(column).startsWith(QStringLiteral("≈")));
        QVERIFY(!application->text(column).startsWith(QStringLiteral("≈")));
    }
    QVERIFY(!residentEstimate->toolTip(2).contains(QStringLiteral("RSS")));
}

void GuiSmokeTest::processWarningsKeepReadableForeground_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

void GuiSmokeTest::processWarningsKeepReadableForeground()
{
    QFETCH(bool, dark);
    const QPalette savedPalette = qApp->palette();
    const auto restorePalette = qScopeGuard([savedPalette]() { qApp->setPalette(savedPalette); });
    QPalette palette = savedPalette;
    palette.setColor(QPalette::Base, dark ? QColor(27, 30, 32) : QColor(252, 252, 252));
    palette.setColor(QPalette::AlternateBase, dark ? QColor(42, 46, 50) : QColor(247, 247, 247));
    palette.setColor(QPalette::Text, dark ? QColor(239, 240, 241) : QColor(35, 38, 41));
    palette.setColor(QPalette::BrightText, Qt::white);
    qApp->setPalette(palette);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(3);
    snapshot.processes[0].pssBytes = 8 * kGiB;
    snapshot.processes[1].pssBytes = 8 * kGiB;
    snapshot.processes[1].pssExact = false;
    snapshot.processes[1].approximate = true;
    snapshot.processes[2].uid = snapshot.processes[0].uid == 0 ? std::uint64_t{1} : std::uint64_t{0};
    snapshot.processes[2].ppid = -1;
    snapshot.processes[0].ppid = snapshot.processes[2].pid;
    window.applySnapshot(snapshot);
    QTreeWidgetItem* highMemory = findProcess(window.processTree_, snapshot.processes[0].pid);
    QTreeWidgetItem* approximate = findProcess(window.processTree_, snapshot.processes[1].pid);
    QTreeWidgetItem* filteredParent = findProcess(window.processTree_, snapshot.processes[2].pid);
    QVERIFY(highMemory != nullptr && approximate != nullptr && filteredParent != nullptr);
    QCOMPARE(filteredParent->text(0), QStringLiteral("范围外父进程"));
    const QPersistentModelIndex highMemoryIndex(window.processTree_->indexFromItem(highMemory));
    const qsizetype historySize = window.historyChart_->samples_.size();
    window.setSamplingPaused(true);
    const auto luminance = [](const QColor& color) {
        const auto linearChannel = [](double channel) {
            return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linearChannel(color.redF()) + 0.7152 * linearChannel(color.greenF())
            + 0.0722 * linearChannel(color.blueF());
    };
    for (const bool currentDark : {dark, !dark, dark}) {
        QPalette theme = palette;
        theme.setColor(QPalette::Base, currentDark ? QColor(27, 30, 32) : QColor(252, 252, 252));
        theme.setColor(QPalette::AlternateBase, currentDark ? QColor(42, 46, 50) : QColor(247, 247, 247));
        theme.setColor(QPalette::Text, currentDark ? QColor(239, 240, 241) : QColor(35, 38, 41));
        theme.setColor(QPalette::PlaceholderText, currentDark ? QColor(161, 169, 177) : QColor(98, 104, 110));
        qApp->setPalette(theme);
        QCoreApplication::processEvents();
        QCOMPARE(QPersistentModelIndex(window.processTree_->indexFromItem(highMemory)), highMemoryIndex);
        QCOMPARE(window.historyChart_->samples_.size(), historySize);
        for (const int column : {0, 2}) {
            QVERIFY(highMemory->foreground(column).style() != Qt::NoBrush);
            const double foreground = luminance(highMemory->foreground(column).color());
            for (const QPalette::ColorRole role : {QPalette::Base, QPalette::AlternateBase}) {
                const double background = luminance(window.processTree_->palette().color(role));
                const double contrast = (std::max(foreground, background) + 0.05)
                    / (std::min(foreground, background) + 0.05);
                QVERIFY2(contrast >= 4.5, qPrintable(QStringLiteral("contrast %1").arg(contrast)));
            }
            QCOMPARE(approximate->foreground(column).style(), Qt::NoBrush);
            QCOMPARE(filteredParent->foreground(column),
                     QBrush(window.processTree_->palette().color(QPalette::PlaceholderText)));
        }
    }

    snapshot.processes[0].pssBytes = 4 * kGiB;
    window.applySnapshot(snapshot);
    QCOMPARE(highMemory->foreground(0).style(), Qt::NoBrush);
    QCOMPARE(highMemory->foreground(2).style(), Qt::NoBrush);
}

void GuiSmokeTest::windowOwnersWithSharedAppIdRemainIndependent()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(4);
    snapshot.processes[2].ppid = -1;
    snapshot.processes[3].ppid = snapshot.processes.at(2).pid;
    auto firstWindow = syntheticWindow(snapshot.processes.at(0).pid);
    firstWindow.title = QStringLiteral("First document — shared application");
    auto secondWindow = syntheticWindow(snapshot.processes.at(2).pid);
    secondWindow.title = QStringLiteral("Second document — shared application");
    auto additionalCaption = firstWindow;
    additionalCaption.title = QStringLiteral("Another view — first owner");
    window.windows_ = {firstWindow, secondWindow, additionalCaption};
    window.applySnapshot(snapshot);

    QTreeWidget* tree = window.processTree_;
    QCOMPARE(tree->topLevelItemCount(), 2);
    for (const int ownerOffset : {0, 2}) {
        const auto& ownerProcess = snapshot.processes.at(ownerOffset);
        const auto& childProcess = snapshot.processes.at(ownerOffset + 1);
        QTreeWidgetItem* owner = findProcess(tree, ownerProcess.pid);
        QTreeWidgetItem* child = findProcess(tree, childProcess.pid);
        QVERIFY(owner != nullptr);
        QVERIFY(child != nullptr);
        QTreeWidgetItem* windowRow = owner->parent();
        QVERIFY(windowRow != nullptr);
        QVERIFY(windowRow->parent() == nullptr);
        QCOMPARE(windowRow->childCount(), 1);
        QCOMPARE(owner->childCount(), 1);
        QCOMPARE(child->parent(), owner);
        const QString expectedTitle = ownerOffset == 0
            ? QStringList{firstWindow.title, additionalCaption.title}.join(QStringLiteral(" / "))
            : secondWindow.title;
        QCOMPARE(windowRow->text(0), expectedTitle);
        QCOMPARE(owner->text(0), ownerProcess.name);
        QCOMPARE(child->text(0), childProcess.name);
        QVERIFY(owner->icon(0).isNull());
        QVERIFY(child->icon(0).isNull());
        QCOMPARE(windowRow->data(1, Qt::UserRole).toULongLong(), std::uint64_t{2});
        QCOMPARE(windowRow->data(2, Qt::UserRole).toULongLong(), ownerProcess.pssBytes + childProcess.pssBytes);
        QCOMPARE(windowRow->data(3, Qt::UserRole).toULongLong(), ownerProcess.swapPssBytes + childProcess.swapPssBytes);
        QCOMPARE(windowRow->data(4, Qt::UserRole).toULongLong(),
                 ownerProcess.footprintBytes() + childProcess.footprintBytes());
    }

    QHash<qint64, int> displayedProcessCounts;
    for (QTreeWidgetItemIterator iterator(tree); *iterator != nullptr; ++iterator) {
        const qint64 pid = (*iterator)->data(0, kProcessPidRole).toLongLong();
        if (pid > 0) {
            ++displayedProcessCounts[pid];
        }
    }
    QCOMPARE(displayedProcessCounts.size(), snapshot.processes.size());
    for (const auto& process : snapshot.processes) {
        QCOMPARE(displayedProcessCounts.value(process.pid), 1);
    }
    std::uint64_t topLevelPss = 0;
    for (int index = 0; index < tree->topLevelItemCount(); ++index) {
        topLevelPss += tree->topLevelItem(index)->data(2, Qt::UserRole).toULongLong();
    }
    QCOMPARE(topLevelPss, snapshot.processes.at(0).pssBytes + snapshot.processes.at(1).pssBytes
                              + snapshot.processes.at(2).pssBytes + snapshot.processes.at(3).pssBytes);
}

void GuiSmokeTest::windowOwnerAssociationIgnoresSnapshotOrder()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(4);
    snapshot.processes[2].ppid = -1;
    snapshot.processes[3].ppid = snapshot.processes.at(2).pid;
    const auto firstOwner = snapshot.processes.at(0);
    const auto firstChild = snapshot.processes.at(1);
    const auto secondOwner = snapshot.processes.at(2);
    const auto secondChild = snapshot.processes.at(3);
    snapshot.processes = {firstChild, secondChild, secondOwner, firstOwner};

    auto firstWindow = syntheticWindow(firstOwner.pid);
    firstWindow.title = QStringLiteral("First owner");
    auto secondWindow = syntheticWindow(secondOwner.pid);
    secondWindow.title = QStringLiteral("Second owner");
    window.windows_ = {firstWindow, secondWindow};
    window.applySnapshot(snapshot);

    QTreeWidgetItem* firstOwnerItem = findProcess(window.processTree_, firstOwner.pid);
    QTreeWidgetItem* firstChildItem = findProcess(window.processTree_, firstChild.pid);
    QTreeWidgetItem* secondOwnerItem = findProcess(window.processTree_, secondOwner.pid);
    QTreeWidgetItem* secondChildItem = findProcess(window.processTree_, secondChild.pid);
    QVERIFY(firstOwnerItem != nullptr && firstChildItem != nullptr);
    QVERIFY(secondOwnerItem != nullptr && secondChildItem != nullptr);
    QCOMPARE(firstOwnerItem->parent()->text(0), firstWindow.title);
    QCOMPARE(secondOwnerItem->parent()->text(0), secondWindow.title);
    QCOMPARE(firstChildItem->parent(), firstOwnerItem);
    QCOMPARE(secondChildItem->parent(), secondOwnerItem);
    QCOMPARE(window.processTree_->topLevelItemCount(), 2);
}

void GuiSmokeTest::processSelectionSurvivesWindowAssociationChanges()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(3);
    snapshot.processes[2].ppid = snapshot.processes[1].pid;
    window.applySnapshot(snapshot);
    auto* tree = window.processTree_;
    QTreeWidgetItem* selected = findProcess(tree, snapshot.processes[2].pid);
    QVERIFY(selected != nullptr);
    tree->setCurrentItem(selected, 3);
    selected->setSelected(true);

    const auto firstWindow = syntheticWindow(snapshot.processes[0].pid);
    const auto secondWindow = syntheticWindow(snapshot.processes[1].pid);
    const QVector<QVector<memonitor::WindowInfo>> associations{
        {firstWindow}, {firstWindow, secondWindow}, {secondWindow}, {},
    };
    std::uint64_t expectedPss = 0;
    std::uint64_t expectedSwapPss = 0;
    std::uint64_t expectedFootprint = 0;
    for (const auto& process : snapshot.processes) {
        expectedPss += process.pssBytes;
        expectedSwapPss += process.swapPssBytes;
        expectedFootprint += process.footprintBytes();
    }
    for (const auto& windows : associations) {
        window.windows_ = windows;
        window.updateProcessTree(snapshot);
        QCOMPARE(findProcess(tree, snapshot.processes[2].pid), selected);
        QCOMPARE(tree->currentItem(), selected);
        QCOMPARE(tree->currentColumn(), 3);
        QCOMPARE(tree->selectedItems().size(), 1);
        QCOMPARE(tree->selectedItems().constFirst(), selected);
        QCOMPARE(window.tableSummaryLabel_->text(),
                 QStringLiteral("3 个进程 · %1 个应用").arg(windows.size()));

        QHash<qint64, int> displayedProcessCounts;
        for (QTreeWidgetItemIterator iterator(tree); *iterator != nullptr; ++iterator) {
            const qint64 pid = (*iterator)->data(0, kProcessPidRole).toLongLong();
            if (pid > 0) {
                ++displayedProcessCounts[pid];
            }
        }
        QCOMPARE(displayedProcessCounts.size(), snapshot.processes.size());
        for (const auto& process : snapshot.processes) {
            QCOMPARE(displayedProcessCounts.value(process.pid), 1);
        }

        std::uint64_t displayedPss = 0;
        std::uint64_t displayedSwapPss = 0;
        std::uint64_t displayedFootprint = 0;
        for (int index = 0; index < tree->topLevelItemCount(); ++index) {
            const QTreeWidgetItem* group = tree->topLevelItem(index);
            displayedPss += group->data(2, Qt::UserRole).toULongLong();
            displayedSwapPss += group->data(3, Qt::UserRole).toULongLong();
            displayedFootprint += group->data(4, Qt::UserRole).toULongLong();
        }
        QCOMPARE(displayedPss, expectedPss);
        QCOMPARE(displayedSwapPss, expectedSwapPss);
        QCOMPARE(displayedFootprint, expectedFootprint);
    }

    tree->clearSelection();
    window.windows_ = {firstWindow};
    window.updateProcessTree(snapshot);
    QCOMPARE(tree->currentItem(), selected);
    QCOMPARE(tree->currentColumn(), 3);
    QVERIFY(tree->selectedItems().isEmpty());

    auto independent = syntheticSnapshot(96);
    for (auto& process : independent.processes) {
        process.ppid = -1;
    }
    window.windows_.clear();
    window.updateProcessTree(independent);
    window.resize(1120, 760);
    window.show();
    QCoreApplication::processEvents();
    tree->sortItems(4, Qt::AscendingOrder);
    QScrollBar* scrollBar = tree->verticalScrollBar();
    QVERIFY(scrollBar->maximum() > 0);
    scrollBar->setValue(scrollBar->maximum() / 3);
    QTreeWidgetItem* anchor = tree->itemAt(QPoint(0, 0));
    QVERIFY(anchor != nullptr);
    const qint64 anchorPid = anchor->data(0, kProcessPidRole).toLongLong();
    QVERIFY(anchorPid > 0);
    const QString anchorIdentity = anchor->data(0, kProcessIdentityRole).toString();
    tree->setCurrentItem(anchor, 3);
    tree->scrollToItem(anchor, QAbstractItemView::PositionAtTop);
    scrollBar->setValue(scrollBar->value() + 3);
    const int anchorOffset = tree->visualItemRect(anchor).top();
    QCOMPARE(anchorOffset, -3);
    QCOMPARE(tree->itemAt(QPoint(0, 0)), anchor);
    tree->setColumnWidth(0, tree->viewport()->width() * 2);
    QCoreApplication::processEvents();
    QScrollBar* horizontalScrollBar = tree->horizontalScrollBar();
    QVERIFY(horizontalScrollBar->maximum() > 0);
    horizontalScrollBar->setValue(horizontalScrollBar->maximum());
    const int horizontalPosition = horizontalScrollBar->value();
    QVERIFY(horizontalPosition > 0);
    QVERIFY(tree->indexAt(QPoint(0, 0)).isValid());
    QCOMPARE(tree->itemAt(QPoint(0, 0)), anchor);
    for (const bool associated : {true, false}) {
        const QPersistentModelIndex oldIndex(tree->indexFromItem(anchor));
        window.windows_ = associated ? QVector<memonitor::WindowInfo>{syntheticWindow(anchorPid)}
                                     : QVector<memonitor::WindowInfo>{};
        window.updateProcessTree(independent);
        QVERIFY(!oldIndex.isValid());
        QCOMPARE(findProcess(tree, anchorPid), anchor);
        QCOMPARE(tree->itemAt(QPoint(0, 0)), anchor);
        QCOMPARE(tree->visualItemRect(anchor).top(), anchorOffset);
        QCOMPARE(anchor->data(0, kProcessIdentityRole).toString(), anchorIdentity);
        QCOMPARE(tree->currentItem(), anchor);
        QCOMPARE(tree->currentColumn(), 3);
        QCOMPARE(tree->selectedItems().size(), 1);
        QCOMPARE(tree->selectedItems().constFirst(), anchor);
        QCOMPARE(horizontalScrollBar->value(), horizontalPosition);
    }

    tree->setColumnWidth(0, tree->viewport()->width() / 2);
    tree->setColumnWidth(2, tree->viewport()->width() * 2);
    QCoreApplication::processEvents();
    horizontalScrollBar->setValue(horizontalScrollBar->maximum());
    const int numericColumnPosition = horizontalScrollBar->value();
    QVERIFY(tree->indexAt(QPoint(0, 0)).column() > 0);
    QCOMPARE(tree->itemAt(QPoint(0, 0)), anchor);
    independent.processes.first().pssBytes = 2 * kMiB;
    window.updateProcessTree(independent);
    QCOMPARE(tree->itemAt(QPoint(0, 0)), anchor);
    QCOMPARE(tree->visualItemRect(anchor).top(), anchorOffset);
    QCOMPARE(horizontalScrollBar->value(), numericColumnPosition);

    const int positionBeforeReuse = scrollBar->value();
    const QPersistentModelIndex oldIdentityIndex(tree->indexFromItem(anchor));
    for (auto& process : independent.processes) {
        if (process.pid == anchorPid) {
            ++process.startTimeTicks;
            process.pssBytes = 1;
        }
    }
    window.updateProcessTree(independent);
    QVERIFY(!oldIdentityIndex.isValid());
    QVERIFY(!window.processItems_.contains(anchorIdentity));
    QTreeWidgetItem* reused = findProcess(tree, anchorPid);
    QVERIFY(reused != nullptr);
    QVERIFY(reused->data(0, kProcessIdentityRole).toString() != anchorIdentity);
    QVERIFY(!reused->isSelected());
    QCOMPARE(scrollBar->value(), std::min(positionBeforeReuse, scrollBar->maximum()));
    QVERIFY(tree->itemAt(QPoint(0, 0)) != reused);

    const QTreeWidgetItem* exitingAnchor = tree->itemAt(QPoint(0, 0));
    QVERIFY(exitingAnchor != nullptr);
    const qint64 exitingPid = exitingAnchor->data(0, kProcessPidRole).toLongLong();
    QVERIFY(exitingPid > 0);
    const QString exitingIdentity = exitingAnchor->data(0, kProcessIdentityRole).toString();
    const int positionBeforeExit = scrollBar->value();
    independent.processes.removeIf([exitingPid](const auto& process) { return process.pid == exitingPid; });
    window.updateProcessTree(independent);
    QVERIFY(!window.processItems_.contains(exitingIdentity));
    QVERIFY(findProcess(tree, exitingPid) == nullptr);
    QCOMPARE(scrollBar->value(), std::min(positionBeforeExit, scrollBar->maximum()));
}

void GuiSmokeTest::processExpansionSurvivesWindowAssociationChanges_data()
{
    QTest::addColumn<bool>("expanded");
    QTest::newRow("expanded-parent") << true;
    QTest::newRow("collapsed-parent") << false;
}

void GuiSmokeTest::processExpansionSurvivesWindowAssociationChanges()
{
    QFETCH(bool, expanded);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(4);
    snapshot.processes[2].ppid = snapshot.processes.at(1).pid;
    snapshot.processes[3].ppid = snapshot.processes.at(2).pid;
    window.applySnapshot(snapshot);
    auto* tree = window.processTree_;
    QTreeWidgetItem* root = findProcess(tree, snapshot.processes.at(0).pid);
    QTreeWidgetItem* parent = findProcess(tree, snapshot.processes.at(1).pid);
    QTreeWidgetItem* nested = findProcess(tree, snapshot.processes.at(2).pid);
    QTreeWidgetItem* leaf = findProcess(tree, snapshot.processes.at(3).pid);
    QVERIFY(root != nullptr && parent != nullptr && nested != nullptr && leaf != nullptr);
    root->setExpanded(true);
    parent->setExpanded(expanded);
    nested->setExpanded(!expanded);

    const auto firstWindow = syntheticWindow(snapshot.processes.at(0).pid);
    const auto secondWindow = syntheticWindow(snapshot.processes.at(1).pid);
    const QVector<QVector<memonitor::WindowInfo>> associations{
        {firstWindow}, {firstWindow, secondWindow}, {secondWindow}, {},
    };
    for (const auto& windows : associations) {
        window.windows_ = windows;
        window.updateProcessTree(snapshot);
        QCOMPARE(findProcess(tree, snapshot.processes.at(0).pid), root);
        QCOMPARE(findProcess(tree, snapshot.processes.at(1).pid), parent);
        QCOMPARE(findProcess(tree, snapshot.processes.at(2).pid), nested);
        QCOMPARE(findProcess(tree, snapshot.processes.at(3).pid), leaf);
        QVERIFY(root->isExpanded());
        QCOMPARE(parent->isExpanded(), expanded);
        QCOMPARE(nested->isExpanded(), !expanded);
        QCOMPARE(nested->parent(), parent);
        QCOMPARE(leaf->parent(), nested);
    }

    snapshot.processes.removeFirst();
    window.updateProcessTree(snapshot);
    QVERIFY(findProcess(tree, firstWindow.pid) == nullptr);
    QCOMPARE(parent->isExpanded(), expanded);
    QCOMPARE(nested->isExpanded(), !expanded);
    QCOMPARE(leaf->parent(), nested);
}

void GuiSmokeTest::inPlaceRefreshRetainsRowsAndInvalidatesExitedIdentities()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(5);
    snapshot.processes[2].ppid = snapshot.processes.at(1).pid;
    const qint64 ownerPid = snapshot.processes.at(0).pid;
    const qint64 selectedPid = snapshot.processes.at(1).pid;
    const qint64 removedPid = snapshot.processes.at(3).pid;
    const qint64 reusedPid = snapshot.processes.at(4).pid;
    window.windows_ = {syntheticWindow(ownerPid)};
    window.applySnapshot(snapshot);
    QTreeWidget* tree = window.processTree_;
    QTreeWidgetItem* owner = findProcess(tree, ownerPid);
    QTreeWidgetItem* selected = findProcess(tree, selectedPid);
    QTreeWidgetItem* removed = findProcess(tree, removedPid);
    QTreeWidgetItem* reused = findProcess(tree, reusedPid);
    QVERIFY(owner != nullptr);
    QVERIFY(selected != nullptr);
    QVERIFY(removed != nullptr);
    QVERIFY(reused != nullptr);
    QTreeWidgetItem* application = tree->topLevelItem(0);
    application->setExpanded(true);
    owner->setExpanded(true);
    selected->setExpanded(false);
    tree->setCurrentItem(selected);
    selected->setSelected(true);
    const QPersistentModelIndex applicationIndex(tree->indexFromItem(application));
    const QPersistentModelIndex ownerIndex(tree->indexFromItem(owner));
    const QPersistentModelIndex selectedIndex(tree->indexFromItem(selected));
    const QPersistentModelIndex removedIndex(tree->indexFromItem(removed));
    const QPersistentModelIndex reusedIndex(tree->indexFromItem(reused));
    QSignalSpy resetSpy(tree->model(), &QAbstractItemModel::modelReset);
    QVERIFY(resetSpy.isValid());

    for (int refreshIndex = 0; refreshIndex < 3; ++refreshIndex) {
        snapshot.processes[1].pssBytes += std::uint64_t{64} * kKiB;
        snapshot.processes[1].swapPssBytes += 1024;
        window.applySnapshot(snapshot);
        QCOMPARE(resetSpy.count(), 0);
        QVERIFY(applicationIndex.isValid());
        QVERIFY(ownerIndex.isValid());
        QVERIFY(selectedIndex.isValid());
        QCOMPARE(QPersistentModelIndex(tree->indexFromItem(application)), applicationIndex);
        QCOMPARE(QPersistentModelIndex(tree->indexFromItem(owner)), ownerIndex);
        QCOMPARE(QPersistentModelIndex(tree->indexFromItem(selected)), selectedIndex);
        QCOMPARE(selected->data(2, Qt::UserRole).toULongLong(), snapshot.processes.at(1).pssBytes);
        QCOMPARE(selected->data(3, Qt::UserRole).toULongLong(), snapshot.processes.at(1).swapPssBytes);
        QCOMPARE(tree->currentItem(), selected);
        QCOMPARE(tree->selectedItems().size(), 1);
        QCOMPARE(tree->selectedItems().constFirst(), selected);
        QVERIFY(application->isExpanded());
        QVERIFY(owner->isExpanded());
        QVERIFY(!selected->isExpanded());
    }

    snapshot.processes.removeAt(3);
    snapshot.processes.last().startTimeTicks += 10000;
    snapshot.processes.last().name = QStringLiteral("replacement-process");
    window.applySnapshot(snapshot);
    QCOMPARE(resetSpy.count(), 0);
    QVERIFY(!removedIndex.isValid());
    QVERIFY(!reusedIndex.isValid());
    QVERIFY(findProcess(tree, removedPid) == nullptr);
    QTreeWidgetItem* replacement = findProcess(tree, reusedPid);
    QVERIFY(replacement != nullptr);
    QCOMPARE(replacement->data(0, kProcessStartTimeRole).toULongLong(),
             snapshot.processes.constLast().startTimeTicks);
    QCOMPARE(replacement->text(0), QStringLiteral("replacement-process"));
    QVERIFY(!replacement->isSelected());
    QVERIFY(selectedIndex.isValid());
    QCOMPARE(tree->currentItem(), selected);
    QVERIFY(selected->isSelected());
    QVERIFY(owner->isExpanded());
    QVERIFY(!selected->isExpanded());

    tree->setCurrentItem(replacement);
    const QPersistentModelIndex replacementIndex(tree->indexFromItem(replacement));
    snapshot.processes.last().startTimeTicks += 10000;
    window.applySnapshot(snapshot);
    QVERIFY(!replacementIndex.isValid());
    QTreeWidgetItem* nextReplacement = findProcess(tree, reusedPid);
    QVERIFY(nextReplacement != nullptr);
    QVERIFY(!nextReplacement->isSelected());
    QVERIFY(applicationIndex.isValid());
    QVERIFY(ownerIndex.isValid());
    QVERIFY(selectedIndex.isValid());
    QCOMPARE(resetSpy.count(), 0);
}

void GuiSmokeTest::scrollingDefersOnlyTheTreeAndAppliesLatestSnapshot()
{
    memonitor::MainWindow window(nullptr, false);
    window.show();
    stopAutomaticRefresh(window);
    auto initial = syntheticSnapshot(96);
    for (auto& process : initial.processes) {
        process.ppid = -1;
    }
    initial.processes[0].name = QStringLiteral("initial-tree-row");
    window.applySnapshot(initial);
    QCoreApplication::processEvents();
    QTreeWidget* tree = window.processTree_;
    QScrollBar* scrollBar = tree->verticalScrollBar();
    QCOMPARE(tree->verticalScrollMode(), QAbstractItemView::ScrollPerPixel);
    QCOMPARE(window.processTreeIdleTimer_->interval(), 900);
    window.processTreeIdleTimer_->setInterval(40);
    QVERIFY(scrollBar->maximum() > 0);
    QTreeWidgetItem* watched = findProcess(tree, initial.processes.constFirst().pid);
    QVERIFY(watched != nullptr);
    const QPersistentModelIndex watchedIndex(tree->indexFromItem(watched));
    const QString originalOverview = window.physicalValue_->text();
    QSignalSpy dataSpy(tree->model(), &QAbstractItemModel::dataChanged);
    QSignalSpy resetSpy(tree->model(), &QAbstractItemModel::modelReset);
    QSignalSpy idleSpy(window.processTreeIdleTimer_, &QTimer::timeout);
    QVERIFY(dataSpy.isValid());
    QVERIFY(resetSpy.isValid());
    QVERIFY(idleSpy.isValid());
    QStringList observedNames;
    QObject observationContext;
    connect(tree->model(), &QAbstractItemModel::dataChanged, &observationContext, [&observedNames, &watchedIndex]() {
        observedNames.push_back(watchedIndex.data().toString());
    });

    scrollBar->setValue(std::max(1, scrollBar->maximum() / 3));
    QVERIFY(window.processTreeIdleTimer_->isActive());
    const int pausedScrollPosition = scrollBar->value();
    auto intermediate = initial;
    intermediate.memoryUsedBytes = 8 * kGiB;
    intermediate.memoryAvailableBytes = 8 * kGiB;
    intermediate.processes[0].name = QStringLiteral("intermediate-tree-row");
    intermediate.processes[0].pssBytes += 4096;
    auto intermediateOnly = intermediate.processes.constLast();
    intermediateOnly.pid += 1000;
    intermediateOnly.name = QStringLiteral("intermediate-only-process");
    intermediate.processes.push_back(intermediateOnly);
    window.applySnapshot(intermediate);
    QCOMPARE(window.physicalProgress_->value(), 500);
    QVERIFY(window.physicalValue_->text() != originalOverview);
    QCOMPARE(watchedIndex.data().toString(), QStringLiteral("initial-tree-row"));
    QCOMPARE(watched->data(2, Qt::UserRole).toULongLong(), initial.processes.constFirst().pssBytes);
    QVERIFY(findProcess(tree, intermediateOnly.pid) == nullptr);
    QVERIFY(window.processTreeUpdatePending_);

    intermediate.memoryUsedBytes = 10 * kGiB;
    intermediate.memoryAvailableBytes = 6 * kGiB;
    window.applySnapshot(intermediate);
    QCOMPARE(window.physicalProgress_->value(), 625);
    QCOMPARE(dataSpy.count(), 0);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(scrollBar->value(), pausedScrollPosition);

    scrollBar->setSliderDown(true);
    QVERIFY(!window.processTreeIdleTimer_->isActive());
    auto latest = initial;
    latest.memoryUsedBytes = 12 * kGiB;
    latest.memoryAvailableBytes = 4 * kGiB;
    latest.processes[0].name = QStringLiteral("latest-tree-row");
    latest.processes[0].pssBytes += 8192;
    auto latestOnly = latest.processes.constLast();
    latestOnly.pid += 2000;
    latestOnly.name = QStringLiteral("latest-only-process");
    latest.processes.push_back(latestOnly);
    window.applySnapshot(latest);
    QCOMPARE(window.physicalProgress_->value(), 750);
    QCOMPARE(window.latestSnapshot_.processes.constFirst().name, QStringLiteral("latest-tree-row"));
    QCOMPARE(watchedIndex.data().toString(), QStringLiteral("initial-tree-row"));
    QVERIFY(window.processTreeUpdatePending_);
    QCOMPARE(dataSpy.count(), 0);

    scrollBar->setValue(pausedScrollPosition + 1);
    QVERIFY(window.processTreeIdleTimer_->isActive());
    QVERIFY(QTest::qWaitFor([&idleSpy]() { return idleSpy.count() > 0; }, 2000));
    QVERIFY(scrollBar->isSliderDown());
    QVERIFY(window.processTreeUpdatePending_);
    QCOMPARE(watchedIndex.data().toString(), QStringLiteral("initial-tree-row"));
    QCOMPARE(dataSpy.count(), 0);
    QVERIFY(findProcess(tree, latestOnly.pid) == nullptr);

    scrollBar->setSliderDown(false);
    QVERIFY(window.processTreeIdleTimer_->isActive());
    QCOMPARE(watchedIndex.data().toString(), QStringLiteral("initial-tree-row"));
    QVERIFY(QTest::qWaitFor([&watchedIndex]() {
        return watchedIndex.data().toString() == QStringLiteral("latest-tree-row");
    }, 2000));
    QVERIFY(watchedIndex.isValid());
    QCOMPARE(watched->data(2, Qt::UserRole).toULongLong(), latest.processes.constFirst().pssBytes);
    QVERIFY(findProcess(tree, latestOnly.pid) != nullptr);
    QVERIFY(findProcess(tree, intermediateOnly.pid) == nullptr);
    QVERIFY(!observedNames.contains(QStringLiteral("intermediate-tree-row")));
    QCOMPARE(tree->topLevelItemCount(), 1);
    QVERIFY(!window.processTreeUpdatePending_);
    QVERIFY(!window.processTreeIdleTimer_->isActive());
    QCOMPARE(window.physicalProgress_->value(), 750);
    QCOMPARE(resetSpy.count(), 0);
}

void GuiSmokeTest::hiddenWindowDefersDisplayRefreshUntilShown()
{
    memonitor::MainWindow window(nullptr, false);
    window.show();
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(2);
    memonitor::ZramDevice device;
    device.name = QStringLiteral("zram0");
    snapshot.zramDevices = {device};
    window.windows_ = {syntheticWindow(snapshot.processes.constFirst().pid)};
    window.applySnapshot(snapshot);
    QCoreApplication::processEvents();
    auto* tree = window.processTree_;
    auto* original = findProcess(tree, snapshot.processes.constLast().pid);
    QVERIFY(original != nullptr);
    const QPersistentModelIndex originalIndex(tree->indexFromItem(original));
    const QString originalName = original->text(0);
    const QString originalMemory = window.physicalValue_->text();
    const QString originalDevice = window.zramTable_->item(0, 0)->text();
    const qsizetype originalHistorySize = window.historyChart_->samples_.size();
    QSignalSpy treeChanges(tree->model(), &QAbstractItemModel::dataChanged);
    QSignalSpy zramChanges(window.zramTable_->model(), &QAbstractItemModel::dataChanged);
    QVERIFY(treeChanges.isValid());
    QVERIFY(zramChanges.isValid());
    window.processTreeIdleTimer_->start();
    window.hide();
    QVERIFY(window.displayUpdatesDeferred_);
    QVERIFY(!window.processTreeIdleTimer_->isActive());

    for (int sampleIndex = 1; sampleIndex <= 3; ++sampleIndex) {
        snapshot.timestamp = snapshot.timestamp.addSecs(2);
        snapshot.memoryUsedBytes += kGiB;
        snapshot.memoryAvailableBytes -= kGiB;
        snapshot.processes.last().name = QStringLiteral("hidden-sample-%1").arg(sampleIndex);
        snapshot.zramDevices[0].name = QStringLiteral("zram%1").arg(sampleIndex);
        window.applySnapshot(snapshot);
    }
    auto trackedWindow = syntheticWindow(snapshot.processes.constFirst().pid);
    trackedWindow.title = QStringLiteral("latest hidden window title");
    window.updateTrackedWindows({trackedWindow});
    QVERIFY(QMetaObject::invokeMethod(window.processTreeIdleTimer_, "timeout", Qt::DirectConnection));
    QCoreApplication::processEvents();
    QVERIFY(originalIndex.isValid());
    QCOMPARE(originalIndex.data().toString(), originalName);
    QCOMPARE(window.physicalValue_->text(), originalMemory);
    QCOMPARE(window.zramTable_->item(0, 0)->text(), originalDevice);
    QCOMPARE(treeChanges.count(), 0);
    QCOMPARE(zramChanges.count(), 0);
    QCOMPARE(window.latestSnapshot_.processes.constLast().name, QStringLiteral("hidden-sample-3"));
    QCOMPARE(window.historyChart_->samples_.size(), originalHistorySize + 3);
    QVERIFY(window.processTreeUpdatePending_);

    window.show();
    QCoreApplication::processEvents();
    QVERIFY(!window.displayUpdatesDeferred_);
    QVERIFY(!window.processTreeUpdatePending_);
    QVERIFY(originalIndex.isValid());
    QCOMPARE(originalIndex.data().toString(), QStringLiteral("hidden-sample-3"));
    QCOMPARE(window.physicalProgress_->value(), 438);
    QCOMPARE(window.zramTable_->item(0, 0)->text(), QStringLiteral("zram3"));
    QVERIFY(treeChanges.count() > 0);
    QVERIFY(zramChanges.count() > 0);
    QVERIFY(!window.refreshTimer_->isActive());
}

void GuiSmokeTest::largeProcessTreeWarmRefresh_data()
{
    QTest::addColumn<int>("processCount");
    QTest::newRow("2000-processes") << 2000;
    QTest::newRow("3000-processes") << 3000;
}

void GuiSmokeTest::largeProcessTreeWarmRefresh()
{
    QFETCH(int, processCount);
    memonitor::MainWindow window(nullptr, false);
    window.show();
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(processCount);
    window.windows_ = {syntheticWindow(snapshot.processes.constFirst().pid)};
    window.applySnapshot(snapshot);
    window.processTree_->expandAll();
    QCoreApplication::processEvents();
    window.latestSnapshot_ = snapshot;
    window.hasSnapshot_ = true;
    window.updateProcessTree(snapshot);
    QTreeWidget* tree = window.processTree_;
    QTreeWidgetItem* watched = findProcess(tree, snapshot.processes.constLast().pid);
    QVERIFY(watched != nullptr);
    const QPersistentModelIndex watchedIndex(tree->indexFromItem(watched));
    QSignalSpy resetSpy(tree->model(), &QAbstractItemModel::modelReset);
    QVERIFY(resetSpy.isValid());
    for (int refreshIndex = 0; refreshIndex < 3; ++refreshIndex) {
        for (auto& process : snapshot.processes) {
            process.pssBytes += 4096;
            process.swapPssBytes += 1024;
        }
        window.latestSnapshot_ = snapshot;
        QElapsedTimer refreshTimer;
        refreshTimer.start();
        window.updateProcessTree(snapshot);
        const qint64 elapsedNanoseconds = refreshTimer.nsecsElapsed();
        const double elapsedMilliseconds = static_cast<double>(elapsedNanoseconds) / 1000000.0;
        qInfo().nospace() << "In-place warm refresh: " << processCount << " processes, pass "
                          << refreshIndex + 1 << ", " << elapsedMilliseconds << " ms";
        QVERIFY2(elapsedNanoseconds < 500000000,
                 qPrintable(QStringLiteral("%1-process warm refresh took %2 ms (limit 500 ms)")
                                .arg(processCount).arg(elapsedMilliseconds, 0, 'f', 2)));
        QVERIFY(watchedIndex.isValid());
        QCOMPARE(QPersistentModelIndex(tree->indexFromItem(watched)), watchedIndex);
        QCOMPARE(watched->data(2, Qt::UserRole).toULongLong(), snapshot.processes.constLast().pssBytes);
        QCOMPARE(watched->data(3, Qt::UserRole).toULongLong(), snapshot.processes.constLast().swapPssBytes);
        QCOMPARE(resetSpy.count(), 0);
    }
    int displayedProcesses = 0;
    for (QTreeWidgetItemIterator iterator(tree); *iterator != nullptr; ++iterator) {
        if ((*iterator)->data(0, kProcessPidRole).toLongLong() > 0) {
            ++displayedProcesses;
        }
    }
    QCOMPARE(displayedProcesses, processCount);
}
