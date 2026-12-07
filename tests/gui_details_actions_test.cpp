#include "gui_test_support.h"

#include <QContextMenuEvent>
#include <QTextBlock>
#include <QTextEdit>
#include <QTextLayout>

void GuiSmokeTest::processDetailsPreserveIdentityAndLiteralText()
{
    auto snapshot = syntheticSnapshot(1);
    auto& process = snapshot.processes[0];
    process.name = QStringLiteral("<b>literal process %1</b>");
    process.command = QStringLiteral("fixture --title '%2 <i>literal</i>'\n--path /tmp/with spaces");
    process.executable = QStringLiteral("/tmp/<literal>%3");
    process.ppid = 4321;
    process.pssBytes = 256 * kMiB;
    process.rssBytes = 320 * kMiB;
    process.swapPssBytes = 64 * kMiB;
    auto associatedWindow = syntheticWindow(process.pid);
    associatedWindow.title = QStringLiteral("<i>Window %4</i>");
    memonitor::ProcessDetailsDialog dialog(process, true);
    dialog.setAttribute(Qt::WA_DeleteOnClose, false);
    dialog.updateSnapshot(snapshot, {associatedWindow}, false);

    auto* name = dialog.findChild<QTextEdit*>(QStringLiteral("processDetailsName"));
    auto* memory = dialog.findChild<QLabel*>(QStringLiteral("processDetailsMemory"));
    auto* swap = dialog.findChild<QLabel*>(QStringLiteral("processDetailsSwap"));
    auto* footprint = dialog.findChild<QLabel*>(QStringLiteral("processDetailsFootprint"));
    auto* status = dialog.findChild<QLabel*>(QStringLiteral("processDetailsStatus"));
    auto* quality = dialog.findChild<QLabel*>(QStringLiteral("processDetailsQuality"));
    auto* executable = dialog.findChild<QLineEdit*>(QStringLiteral("processDetailsExecutable"));
    auto* command = dialog.findChild<QPlainTextEdit*>(QStringLiteral("processDetailsCommand"));
    auto* windows = dialog.findChild<QPlainTextEdit*>(QStringLiteral("processDetailsWindows"));
    auto* copy = dialog.findChild<QPushButton*>(QStringLiteral("copyProcessDetailsButton"));
    QVERIFY(name != nullptr && memory != nullptr && swap != nullptr && footprint != nullptr);
    QVERIFY(status != nullptr && quality != nullptr && executable != nullptr);
    QVERIFY(command != nullptr && windows != nullptr && copy != nullptr);
    QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("processDetailsOwnerNote")) != nullptr);
    QVERIFY(!name->acceptRichText());
    QVERIFY(name->isReadOnly());
    QCOMPARE(name->toPlainText(), process.name);
    QCOMPARE(memory->text(), QStringLiteral("256.0 MiB"));
    QCOMPARE(swap->text(), QStringLiteral("64.0 MiB"));
    QCOMPARE(footprint->text(), QStringLiteral("320.0 MiB"));
    QCOMPARE(memory->accessibleName(), QStringLiteral("内存 · PSS：256.0 MiB"));
    QCOMPARE(swap->accessibleName(), QStringLiteral("交换 · SwapPss：64.0 MiB"));
    QCOMPARE(footprint->accessibleName(), QStringLiteral("总足迹：320.0 MiB"));
    QCOMPARE(executable->text(), process.executable);
    QVERIFY(executable->isReadOnly());
    QVERIFY(executable->toolTip().contains(QStringLiteral("&lt;literal&gt;")));
    QVERIFY(!executable->toolTip().contains(QStringLiteral("<literal>")));
    QVERIFY(command->isReadOnly());
    QVERIFY(command->toolTip().contains(QStringLiteral("未重建 shell 引号")));
    QVERIFY(command->toolTip().contains(QStringLiteral("可执行路径或进程名")));
    QCOMPARE(command->accessibleDescription(), command->toolTip());
    QVERIFY(windows->isReadOnly());
    QCOMPARE(command->toPlainText(), process.command);
    QCOMPARE(windows->toPlainText(), associatedWindow.title);
    QVERIFY(quality->text().contains(QStringLiteral("精确采样")));
    QVERIFY(quality->text().contains(QStringLiteral("PSS：精确采样；SwapPss：精确采样")));
    const QString initialSampleTime = snapshot.timestamp.toLocalTime().toString(QStringLiteral("HH:mm:ss.zzz"));
    QVERIFY(status->text().contains(QStringLiteral("采样于 %1").arg(initialSampleTime)));

    QTextCursor nameCursor = name->textCursor();
    nameCursor.setPosition(0);
    nameCursor.setPosition(3, QTextCursor::KeepAnchor);
    name->setTextCursor(nameCursor);
    executable->setSelection(0, 5);
    QTextCursor cursor = command->textCursor();
    cursor.setPosition(0);
    cursor.setPosition(7, QTextCursor::KeepAnchor);
    command->setTextCursor(cursor);
    snapshot.timestamp = snapshot.timestamp.addSecs(2);
    dialog.updateSnapshot(snapshot, {associatedWindow}, true);
    const QString updatedSampleTime = snapshot.timestamp.toLocalTime().toString(QStringLiteral("HH:mm:ss.zzz"));
    QVERIFY(status->text().contains(QStringLiteral("采样于 %1").arg(updatedSampleTime)));
    QCOMPARE(name->textCursor().selectedText(), process.name.left(3));
    QCOMPARE(executable->selectedText(), process.executable.left(5));
    QCOMPARE(command->textCursor().selectedText(), process.command.left(7));
    QVERIFY(status->text().contains(QStringLiteral("已暂停")));
    copy->click();
    const QString summary = QApplication::clipboard()->text();
    QVERIFY(summary.startsWith(process.name + QLatin1Char('\n')));
    QVERIFY(summary.contains(QStringLiteral("PID: %1\n").arg(process.pid)));
    QVERIFY(summary.contains(QStringLiteral("父进程 PID: 4321\n")));
    QVERIFY(summary.contains(QStringLiteral("PSS: 256.0 MiB\n")));
    QVERIFY(summary.contains(dialog.findChild<QLabel*>(QStringLiteral("processDetailsOwnerNote"))->text()));
    QVERIFY(summary.contains(QStringLiteral("RSS: 320.0 MiB\n")));
    QVERIFY(summary.contains(QStringLiteral("可执行文件: ") + process.executable));
    QVERIFY(summary.contains(QStringLiteral("命令行: ") + process.command));
    QVERIFY(summary.endsWith(QStringLiteral("窗口: ") + associatedWindow.title));

    process.executable = QStringLiteral("/tmp/<updated>&tool");
    dialog.updateSnapshot(snapshot, {associatedWindow}, true);
    QCOMPARE(executable->text(), process.executable);
    QCOMPARE(executable->toolTip(), QStringLiteral("<qt>/tmp/&lt;updated&gt;&amp;tool</qt>"));
    process.executable.clear();
    dialog.updateSnapshot(snapshot, {associatedWindow}, true);
    QVERIFY(executable->text().isEmpty());
    QVERIFY(executable->toolTip().isEmpty());
    QCOMPARE(executable->placeholderText(), QStringLiteral("路径不可读"));
    process.executable = QStringLiteral("/tmp/<restored>");
    dialog.updateSnapshot(snapshot, {associatedWindow}, true);
    QCOMPARE(executable->text(), process.executable);
    QCOMPARE(executable->toolTip(), QStringLiteral("<qt>/tmp/&lt;restored&gt;</qt>"));

    auto unavailable = syntheticSnapshot(1);
    unavailable.processes[0].executable.clear();
    unavailable.processes[0].command.clear();
    memonitor::ProcessDetailsDialog unavailableDialog(unavailable.processes.constFirst(), false);
    auto* unavailableExecutable = unavailableDialog.findChild<QLineEdit*>(QStringLiteral("processDetailsExecutable"));
    auto* unavailableCommand = unavailableDialog.findChild<QPlainTextEdit*>(QStringLiteral("processDetailsCommand"));
    auto* unavailableWindows = unavailableDialog.findChild<QPlainTextEdit*>(QStringLiteral("processDetailsWindows"));
    auto* unavailableCopy = unavailableDialog.findChild<QPushButton*>(QStringLiteral("copyProcessDetailsButton"));
    QVERIFY(unavailableExecutable != nullptr && unavailableCommand != nullptr && unavailableWindows != nullptr);
    QVERIFY(unavailableCopy != nullptr);
    auto emptyTitle = syntheticWindow(unavailable.processes.constFirst().pid);
    emptyTitle.title.clear();
    auto whitespaceTitle = emptyTitle;
    whitespaceTitle.title = QStringLiteral("  \t ");
    unavailableDialog.updateSnapshot(unavailable, {emptyTitle, whitespaceTitle}, false);
    QVERIFY(unavailableExecutable->text().isEmpty());
    QVERIFY(unavailableExecutable->toolTip().isEmpty());
    QVERIFY(unavailableCommand->toPlainText().isEmpty());
    QVERIFY(unavailableWindows->toPlainText().isEmpty());
    QCOMPARE(unavailableWindows->placeholderText(), QStringLiteral("未关联到窗口，或窗口标题不可用"));
    unavailableCopy->click();
    const QString unavailableSummary = QApplication::clipboard()->text();
    QVERIFY(unavailableSummary.contains(QStringLiteral("可执行文件: 路径不可读")));
    QVERIFY(unavailableSummary.contains(QStringLiteral("命令行: 命令行不可读")));
    QVERIFY(unavailableSummary.contains(QStringLiteral("窗口: 未关联到窗口，或窗口标题不可用")));

    process.swapPssExact = false;
    dialog.updateSnapshot(snapshot, {associatedWindow}, false);
    QCOMPARE(memory->text(), QStringLiteral("256.0 MiB"));
    QCOMPARE(swap->text(), QStringLiteral("≈ 64.0 MiB"));
    QVERIFY(quality->text().contains(QStringLiteral("PSS：精确采样；SwapPss：≈ Swap / VmSwap 近似值")));
    copy->click();
    QVERIFY(QApplication::clipboard()->text().contains(quality->text()));

    process.pssExact = false;
    process.swapPssExact = true;
    dialog.updateSnapshot(snapshot, {associatedWindow}, false);
    QCOMPARE(memory->text(), QStringLiteral("≈ 256.0 MiB"));
    QCOMPARE(swap->text(), QStringLiteral("64.0 MiB"));
    QVERIFY(quality->text().contains(QStringLiteral("PSS：≈ RSS 近似值；SwapPss：精确采样")));

    process.pssBytes = 300 * kMiB;
    process.pssExact = false;
    process.swapPssExact = false;
    process.approximate = true;
    process.ppid = 0;
    snapshot.timestamp = snapshot.timestamp.addSecs(2);
    dialog.updateSnapshot(snapshot, {associatedWindow}, false);
    QCOMPARE(memory->text(), QStringLiteral("≈ 300.0 MiB"));
    QCOMPARE(swap->text(), QStringLiteral("≈ 64.0 MiB"));
    QCOMPARE(footprint->text(), QStringLiteral("≈ 364.0 MiB"));
    QCOMPARE(memory->accessibleName(), QStringLiteral("内存 · PSS：≈ 300.0 MiB"));
    QCOMPARE(swap->accessibleName(), QStringLiteral("交换 · SwapPss：≈ 64.0 MiB"));
    QCOMPARE(footprint->accessibleName(), QStringLiteral("总足迹：≈ 364.0 MiB"));
    QVERIFY(quality->text().contains(QStringLiteral("只有精确 PSS")));
    QVERIFY(quality->text().contains(QStringLiteral("PSS：≈ RSS 近似值；SwapPss：≈ Swap / VmSwap 近似值")));
    QCOMPARE(dialog.findChild<QLabel*>(QStringLiteral("processDetailsParentPid"))->text(), QStringLiteral("0"));

    auto missing = snapshot;
    missing.timestamp = missing.timestamp.addSecs(2);
    missing.processes.clear();
    dialog.updateSnapshot(missing, {}, false);
    QVERIFY(status->text().contains(QStringLiteral("未读到")));
    QCOMPARE(memory->text(), QStringLiteral("≈ 300.0 MiB"));
    QCOMPARE(memory->accessibleName(), QStringLiteral("内存 · PSS：≈ 300.0 MiB"));
    QCOMPARE(command->toPlainText(), process.command);
    QCOMPARE(windows->toPlainText(), associatedWindow.title);

    auto replacement = snapshot;
    replacement.processes[0].startTimeTicks += 1000;
    replacement.processes[0].name = QStringLiteral("replacement-process");
    replacement.processes[0].pssBytes = kGiB;
    dialog.updateSnapshot(replacement, {}, false);
    QVERIFY(status->text().contains(QStringLiteral("PID 已被复用")));
    QCOMPARE(name->toPlainText(), process.name);
    QCOMPARE(memory->text(), QStringLiteral("≈ 300.0 MiB"));
    QCOMPARE(memory->accessibleName(), QStringLiteral("内存 · PSS：≈ 300.0 MiB"));
    snapshot.processes[0].pssBytes = 2 * kGiB;
    dialog.updateSnapshot(snapshot, {}, false);
    QCOMPARE(memory->text(), QStringLiteral("≈ 300.0 MiB"));
    QVERIFY(status->text().contains(QStringLiteral("PID 已被复用")));
}

void GuiSmokeTest::processDetailsPreserveRawTextAcrossRefresh_data()
{
    QTest::addColumn<QString>("rawText");
    QTest::newRow("no-break-space") << QStringLiteral("value\u00a0tail");
    QTest::newRow("line-separator") << QStringLiteral("value\u2028tail");
    QTest::newRow("paragraph-separator") << QStringLiteral("value\u2029tail");
}

void GuiSmokeTest::processDetailsPreserveRawTextAcrossRefresh()
{
    QFETCH(QString, rawText);
    auto snapshot = syntheticSnapshot(1);
    auto& process = snapshot.processes[0];
    process.name = rawText;
    process.userName = rawText;
    process.command = QStringLiteral("fixture --value '") + rawText + QStringLiteral("'\nlast  line\tend ");
    auto associatedWindow = syntheticWindow(process.pid);
    associatedWindow.title = QStringLiteral("Window ") + rawText + QStringLiteral("  ");
    memonitor::ProcessDetailsDialog dialog(process, false);
    dialog.setAttribute(Qt::WA_DeleteOnClose, false);
    QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("processDetailsOwnerNote")) == nullptr);
    dialog.updateSnapshot(snapshot, {associatedWindow}, false);
    auto* ownerNote = dialog.findChild<QLabel*>(QStringLiteral("processDetailsOwnerNote"));
    QVERIFY(ownerNote != nullptr);

    auto* command = dialog.findChild<QPlainTextEdit*>(QStringLiteral("processDetailsCommand"));
    auto* windows = dialog.findChild<QPlainTextEdit*>(QStringLiteral("processDetailsWindows"));
    auto* name = dialog.findChild<QTextEdit*>(QStringLiteral("processDetailsName"));
    auto* user = dialog.findChild<QTextEdit*>(QStringLiteral("processDetailsUser"));
    auto* copy = dialog.findChild<QPushButton*>(QStringLiteral("copyProcessDetailsButton"));
    QVERIFY(command != nullptr && windows != nullptr && name != nullptr && user != nullptr && copy != nullptr);
    QVERIFY(command->toPlainText().startsWith(QStringLiteral("fixture --value '")));
    QVERIFY(windows->toPlainText().startsWith(QStringLiteral("Window ")));
    QVERIFY(command->toPlainText() != process.command);
    QVERIFY(windows->toPlainText() != associatedWindow.title);
    for (QPlainTextEdit* field : {command, windows}) {
        QTextCursor cursor = field->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(4, QTextCursor::KeepAnchor);
        field->setTextCursor(cursor);
    }
    for (QTextEdit* field : {name, user}) {
        QTextCursor cursor = field->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(4, QTextCursor::KeepAnchor);
        field->setTextCursor(cursor);
    }
    QSignalSpy commandChanges(command, &QPlainTextEdit::textChanged);
    QSignalSpy windowChanges(windows, &QPlainTextEdit::textChanged);
    QSignalSpy nameChanges(name, &QTextEdit::textChanged);
    QSignalSpy userChanges(user, &QTextEdit::textChanged);
    QVERIFY(commandChanges.isValid());
    QVERIFY(windowChanges.isValid());
    QVERIFY(nameChanges.isValid());
    QVERIFY(userChanges.isValid());

    for (const bool paused : {false, true, false}) {
        snapshot.timestamp = snapshot.timestamp.addSecs(2);
        dialog.updateSnapshot(snapshot, {associatedWindow}, paused);
        QCOMPARE(commandChanges.count(), 0);
        QCOMPARE(windowChanges.count(), 0);
        QCOMPARE(nameChanges.count(), 0);
        QCOMPARE(userChanges.count(), 0);
        QCOMPARE(command->textCursor().selectedText(), QStringLiteral("fixt"));
        QCOMPARE(windows->textCursor().selectedText(), QStringLiteral("Wind"));
        QCOMPARE(name->textCursor().selectedText(), QStringLiteral("valu"));
        QCOMPARE(user->textCursor().selectedText(), QStringLiteral("valu"));
        QCOMPARE(dialog.findChildren<QLabel*>(QStringLiteral("processDetailsOwnerNote")).size(), 1);
        copy->click();
        const QString summary = QApplication::clipboard()->text();
        QVERIFY(summary.startsWith(process.name + QLatin1Char('\n')));
        QVERIFY(summary.contains(QStringLiteral("用户: ") + process.userName + QStringLiteral(" · UID ")));
        QVERIFY(summary.contains(ownerNote->text()));
        QVERIFY(summary.contains(QStringLiteral("命令行: ") + process.command + QLatin1Char('\n')));
        QVERIFY(summary.endsWith(QStringLiteral("窗口: ") + associatedWindow.title));
    }

    process.name += QStringLiteral("updated");
    process.userName += QStringLiteral("updated");
    process.command += QStringLiteral("updated");
    associatedWindow.title += QStringLiteral("updated");
    dialog.updateSnapshot(snapshot, {associatedWindow}, false);
    QCOMPARE(commandChanges.count(), 1);
    QCOMPARE(windowChanges.count(), 1);
    QCOMPARE(nameChanges.count(), 1);
    QCOMPARE(userChanges.count(), 1);
    QVERIFY(name->toPlainText().endsWith(QStringLiteral("updated")));
    QVERIFY(user->toPlainText().contains(QStringLiteral("updated · UID ")));
    QVERIFY(command->toPlainText().endsWith(QStringLiteral("updated")));
    QVERIFY(windows->toPlainText().endsWith(QStringLiteral("updated")));

    auto missing = snapshot;
    missing.processes.clear();
    dialog.updateSnapshot(missing, {}, false);
    QCOMPARE(commandChanges.count(), 1);
    QCOMPARE(windowChanges.count(), 1);
    QCOMPARE(nameChanges.count(), 1);
    QCOMPARE(userChanges.count(), 1);
    copy->click();
    const QString summary = QApplication::clipboard()->text();
    QVERIFY(summary.contains(QStringLiteral("命令行: ") + process.command + QLatin1Char('\n')));
    QVERIFY(summary.endsWith(QStringLiteral("窗口: ") + associatedWindow.title));
}

void GuiSmokeTest::processDetailsOpenFromTreeAndReleaseWithWindow()
{
    auto window = std::make_unique<memonitor::MainWindow>(nullptr, false);
    stopAutomaticRefresh(*window);
    auto snapshot = syntheticSnapshot(2);
    const auto owner = snapshot.processes.at(0);
    const auto child = snapshot.processes.at(1);
    window->windows_ = {syntheticWindow(owner.pid)};
    window->applySnapshot(snapshot);
    window->show();
    window->activateWindow();
    QCoreApplication::processEvents();
    auto* tree = window->processTree_;
    auto* application = tree->topLevelItem(0);
    QVERIFY(application != nullptr);
    application->setExpanded(true);
    auto* ownerItem = findProcess(tree, owner.pid);
    auto* childItem = findProcess(tree, child.pid);
    QVERIFY(ownerItem != nullptr && childItem != nullptr);
    tree->setCurrentItem(application);
    tree->setFocus();
    QTest::keyClick(tree, Qt::Key_Return);
    QVERIFY(QTest::qWaitFor([&window]() { return window->processDetails_.size() == 1; }, 1000));
    QPointer<memonitor::ProcessDetailsDialog> ownerDialog = window->processDetails_.constBegin().value();
    QVERIFY(ownerDialog != nullptr);
    QVERIFY(ownerDialog->isVisible());
    QVERIFY(!ownerDialog->isModal());
    QVERIFY(ownerDialog->findChild<QLabel*>(QStringLiteral("processDetailsOwnerNote")) != nullptr);
    QCOMPARE(ownerDialog->findChild<QLabel*>(QStringLiteral("processDetailsMemory"))->text(),
             QStringLiteral("512.0 KiB"));
    QVERIFY(application->text(2) != QStringLiteral("512.0 KiB"));

    window->showProcessDetails(owner.pid, owner.startTimeTicks, false);
    QCOMPARE(window->processDetails_.size(), 1);
    ownerDialog->showMaximized();
    QVERIFY(QTest::qWaitFor([&]() { return ownerDialog->isMaximized(); }, 1000));
    ownerDialog->showMinimized();
    QVERIFY(QTest::qWaitFor([&]() { return ownerDialog->isMinimized(); }, 1000));
    window->showProcessDetails(owner.pid, owner.startTimeTicks, false);
    QVERIFY(QTest::qWaitFor([&]() {
        return ownerDialog->isVisible() && ownerDialog->isMaximized() && !ownerDialog->isMinimized();
    }, 1000));
    QCOMPARE(window->processDetails_.size(), 1);
    QCOMPARE(window->processDetails_.constBegin().value().data(), ownerDialog.data());

    ownerDialog->showNormal();
    QVERIFY(QTest::qWaitFor([&]() { return !ownerDialog->isMaximized() && !ownerDialog->isMinimized(); }, 1000));
    ownerDialog->showMinimized();
    QVERIFY(QTest::qWaitFor([&]() { return ownerDialog->isMinimized(); }, 1000));
    window->showProcessDetails(owner.pid, owner.startTimeTicks, false);
    QVERIFY(QTest::qWaitFor([&]() {
        return ownerDialog->isVisible() && !ownerDialog->isMaximized() && !ownerDialog->isMinimized();
    }, 1000));
    QCOMPARE(window->processDetails_.size(), 1);
    QCOMPARE(window->processDetails_.constBegin().value().data(), ownerDialog.data());

    window->activateWindow();
    tree->setCurrentItem(application);
    tree->setFocus();
    QCoreApplication::processEvents();
    QTest::keyClick(tree, Qt::Key_C, Qt::ControlModifier);
    QStringList cells;
    for (int column = 0; column < tree->columnCount(); ++column) {
        cells.push_back(application->text(column));
    }
    QCOMPARE(QApplication::clipboard()->text(), cells.join(QLatin1Char('\t')));

    ownerItem->setExpanded(true);
    tree->setCurrentItem(childItem);
    tree->scrollToItem(childItem);
    QCoreApplication::processEvents();
    const QRect childRect = tree->visualItemRect(childItem);
    QVERIFY(!childRect.isEmpty());
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, childRect.center());
    QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, childRect.center());
    QVERIFY(QTest::qWaitFor([&window]() { return window->processDetails_.size() == 2; }, 1000));
    QPointer<memonitor::ProcessDetailsDialog> childDialog;
    for (const auto& dialog : std::as_const(window->processDetails_)) {
        if (dialog != ownerDialog) {
            childDialog = dialog;
        }
    }
    QVERIFY(childDialog != nullptr);
    QVERIFY(childDialog->findChild<QLabel*>(QStringLiteral("processDetailsOwnerNote")) == nullptr);
    const QString childIdentity = QStringLiteral("%1:%2").arg(child.pid).arg(child.startTimeTicks);
    for (int attempt = 0; attempt < 2; ++attempt) {
        window->showProcessDetails(child.pid, child.startTimeTicks, true);
        QCOMPARE(window->processDetails_.size(), 2);
        QCOMPARE(window->processDetails_.value(childIdentity).data(), childDialog.data());
        QCOMPARE(childDialog->findChildren<QLabel*>(QStringLiteral("processDetailsOwnerNote")).size(), 1);
    }
    window->setSamplingPaused(true);
    QVERIFY(childDialog->findChild<QLabel*>(QStringLiteral("processDetailsStatus"))->text().contains(QStringLiteral("已暂停")));

    auto renamedWindow = syntheticWindow(owner.pid);
    renamedWindow.title = QStringLiteral("renamed while paused");
    window->statusLabel_->setText(QStringLiteral("stale window count"));
    window->updateTrackedWindows({renamedWindow});
    QCOMPARE(ownerDialog->findChild<QPlainTextEdit*>(QStringLiteral("processDetailsWindows"))->toPlainText(),
             renamedWindow.title);
    QCOMPARE(window->processTree_->topLevelItem(0)->text(0), renamedWindow.title);
    QVERIFY(!window->statusLabel_->text().contains(QStringLiteral("stale window count")));
    QVERIFY(window->statusLabel_->text().contains(QStringLiteral("已暂停")));
    QVERIFY(window->statusLabel_->text().contains(QStringLiteral("窗口标题不可用")));
    window->statusLabel_->setText(QStringLiteral("stale tracker state"));
    window->updateTrackedWindows({renamedWindow});
    QVERIFY(!window->statusLabel_->text().contains(QStringLiteral("stale tracker state")));

    snapshot.processes[0].pssBytes = 5 * kMiB;
    window->applySnapshot(snapshot);
    QCOMPARE(ownerDialog->findChild<QLabel*>(QStringLiteral("processDetailsMemory"))->text(),
             QStringLiteral("5.00 MiB"));
    QPointer<memonitor::ProcessDetailsDialog> closingOwnerDialog = ownerDialog;
    ownerDialog->close();
    QVERIFY(closingOwnerDialog != nullptr);
    QVERIFY(!closingOwnerDialog->isVisible());
    QCOMPARE(window->processDetails_.size(), 1);
    window->showProcessDetails(owner.pid, owner.startTimeTicks, false);
    const QString ownerIdentity = QStringLiteral("%1:%2").arg(owner.pid).arg(owner.startTimeTicks);
    ownerDialog = window->processDetails_.value(ownerIdentity);
    QVERIFY(ownerDialog != nullptr);
    QVERIFY(ownerDialog != closingOwnerDialog);
    QVERIFY(ownerDialog->isVisible());
    QCOMPARE(window->processDetails_.size(), 2);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(closingOwnerDialog == nullptr);
    QVERIFY(ownerDialog != nullptr);
    QCOMPARE(window->processDetails_.value(ownerIdentity).data(), ownerDialog.data());
    QCOMPARE(window->processDetails_.size(), 2);
    snapshot.processes[0].pssBytes = 6 * kMiB;
    window->applySnapshot(snapshot);
    QCOMPARE(ownerDialog->findChild<QLabel*>(QStringLiteral("processDetailsMemory"))->text(),
             QStringLiteral("6.00 MiB"));

    ownerDialog->close();
    QCOMPARE(window->processDetails_.size(), 1);
    window.reset();
    QVERIFY(ownerDialog == nullptr);
    QVERIFY(childDialog == nullptr);
}

void GuiSmokeTest::processDetailsScopePreservesReusedPid()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.defaultProcessScope_ = 0;
    auto snapshot = syntheticSnapshot(2);
    const auto original = snapshot.processes.at(1);
    window.applySnapshot(snapshot);
    window.showProcessDetails(original.pid, original.startTimeTicks, false);
    QCOMPARE(window.processDetails_.size(), 1);
    QPointer<memonitor::ProcessDetailsDialog> originalDialog = window.processDetails_.constBegin().value();
    QVERIFY(originalDialog != nullptr);

    const std::uint64_t otherUid = original.uid == 0 ? std::uint64_t{1} : std::uint64_t{0};
    snapshot.processes[0].startTimeTicks = original.startTimeTicks;
    snapshot.processes[0].uid = otherUid;
    window.applySnapshot(snapshot);
    QVERIFY(originalDialog != nullptr);
    QCOMPARE(window.processDetails_.size(), 1);

    snapshot.processes[1].startTimeTicks += 1;
    snapshot.processes[1].uid = otherUid;
    window.applySnapshot(snapshot);
    QVERIFY(originalDialog != nullptr);
    QCOMPARE(window.processDetails_.size(), 1);
    QVERIFY(originalDialog->findChild<QLabel*>(QStringLiteral("processDetailsStatus"))->text()
                .contains(QStringLiteral("PID 已被复用")));
    window.closeOutOfScopeProcessDetails(true);
    QVERIFY(originalDialog == nullptr);
    QVERIFY(window.processDetails_.isEmpty());

    snapshot.processes[1] = original;
    window.applySnapshot(snapshot);
    window.showProcessDetails(original.pid, original.startTimeTicks, false);
    QCOMPARE(window.processDetails_.size(), 1);
    originalDialog = window.processDetails_.constBegin().value();
    snapshot.processes[1].uid = otherUid;
    window.applySnapshot(snapshot);
    QVERIFY(originalDialog == nullptr);
    QVERIFY(window.processDetails_.isEmpty());
}

void GuiSmokeTest::processReadOnlyActionsCaptureIdentity()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(40);
    snapshot.processes[0].name = QStringLiteral("<b>fixture %1 parent</b>");
    snapshot.processes[0].uid = static_cast<std::uint64_t>(::getuid());
    snapshot.processes[0].command = QStringLiteral("original-parent --title '<b>%2</b>'");
    const auto parent = snapshot.processes.at(0);
    window.applySnapshot(snapshot);
    window.show();
    QCoreApplication::processEvents();
    auto* item = findProcess(window.processTree_, parent.pid);
    QVERIFY(item != nullptr);
    QVERIFY(item->toolTip(0).contains(QStringLiteral("&lt;b&gt;fixture %1 parent&lt;/b&gt;")));
    QVERIFY(!item->toolTip(0).contains(QStringLiteral("<b>fixture %1 parent</b>")));
    QVERIFY(item->toolTip(0).contains(QStringLiteral("&lt;b&gt;%2&lt;/b&gt;")));
    QVERIFY(item->toolTip(5).contains(QStringLiteral("&lt;b&gt;%2&lt;/b&gt;")));
    QVERIFY(item->toolTip(5).contains(QStringLiteral("用户：%1 · UID %2")
                                          .arg(parent.userName).arg(parent.uid)));
    QCOMPARE(window.processForItem(item)->pid, parent.pid);
    const QRect itemRect = window.processTree_->visualItemRect(item);
    QVERIFY(!itemRect.isEmpty());
    bool menuOpened = false;
    bool actionsCorrect = false;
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
        menuOpened = true;
        QStringList labels;
        for (const QAction* action : menu->actions()) {
            if (!action->isSeparator()) {
                labels.push_back(action->text());
            }
        }
        actionsCorrect = labels == QStringList{QStringLiteral("查看进程详情"), QStringLiteral("复制 PID"),
                                              QStringLiteral("复制命令行"), QStringLiteral("结束进程"),
                                              QStringLiteral("结束进程及子进程"), QStringLiteral("强制结束进程"),
                                              QStringLiteral("强制结束进程及子进程")};
        if (auto* copyPid = menu->findChild<QAction*>(QStringLiteral("copyProcessPidAction"))) {
            copyPid->trigger();
        }
        menu->close();
    });
    menuTimeout.start(2000);
    window.showProcessContextMenu(itemRect.center());
    menuTimeout.stop();
    QVERIFY(menuOpened);
    QVERIFY(actionsCorrect);
    QCOMPARE(QApplication::clipboard()->text(), QString::number(parent.pid));

    auto* tree = window.processTree_;
    auto* otherItem = findProcess(tree, snapshot.processes.at(1).pid);
    QVERIFY(otherItem != nullptr);
    for (auto* ancestor = otherItem->parent(); ancestor != nullptr; ancestor = ancestor->parent()) {
        ancestor->setExpanded(true);
    }
    tree->scrollToItem(otherItem);
    QCoreApplication::processEvents();
    const QPoint otherPosition = tree->visualItemRect(otherItem).center();
    QCOMPARE(tree->itemAt(otherPosition), otherItem);
    const auto sendContextMenu = [&](QWidget* receiver, QContextMenuEvent::Reason reason,
                                     const QPoint& position) {
        menuOpened = false;
        QApplication::clipboard()->setText(QStringLiteral("unchanged clipboard"));
        QTimer menuObserver;
        menuObserver.setSingleShot(true);
        connect(&menuObserver, &QTimer::timeout, &window, [&]() {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (menu == nullptr) {
                return;
            }
            menuOpened = true;
            if (auto* copyPid = menu->findChild<QAction*>(QStringLiteral("copyProcessPidAction"))) {
                copyPid->trigger();
            }
            menu->close();
        });
        menuObserver.start(0);
        menuTimeout.start(2000);
        QContextMenuEvent event(reason, position, receiver->mapToGlobal(position));
        QApplication::sendEvent(receiver, &event);
        menuObserver.stop();
        menuTimeout.stop();
    };
    for (QWidget* receiver : {static_cast<QWidget*>(tree), tree->viewport()}) {
        for (const QPoint position : {receiver->mapFromGlobal(tree->viewport()->mapToGlobal(otherPosition)),
                                      QPoint(-1, -1)}) {
            tree->setCurrentItem(item);
            sendContextMenu(receiver, QContextMenuEvent::Keyboard, position);
            QVERIFY(menuOpened);
            QCOMPARE(QApplication::clipboard()->text(), QString::number(parent.pid));
            QCOMPARE(tree->currentItem(), item);
        }
    }
    tree->setCurrentItem(item);
    sendContextMenu(tree->viewport(), QContextMenuEvent::Mouse, otherPosition);
    QVERIFY(menuOpened);
    QCOMPARE(QApplication::clipboard()->text(), QString::number(snapshot.processes.at(1).pid));
    QCOMPARE(tree->currentItem(), otherItem);
    for (QWidget* receiver : {static_cast<QWidget*>(tree), tree->viewport()}) {
        tree->setCurrentItem(nullptr);
        sendContextMenu(receiver, QContextMenuEvent::Keyboard, QPoint(0, 0));
        QVERIFY(!menuOpened);
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("unchanged clipboard"));
    }
    auto* lastItem = findProcess(tree, snapshot.processes.constLast().pid);
    QVERIFY(lastItem != nullptr);
    tree->expandAll();
    tree->sortItems(1, Qt::AscendingOrder);
    tree->setCurrentItem(lastItem);
    tree->scrollToItem(lastItem);
    QCoreApplication::processEvents();
    tree->verticalScrollBar()->setValue(0);
    QVERIFY(!tree->visualItemRect(lastItem).intersects(tree->viewport()->rect()));
    sendContextMenu(tree, QContextMenuEvent::Keyboard, QPoint(-1, -1));
    QVERIFY(menuOpened);
    QCOMPARE(QApplication::clipboard()->text(), QString::number(snapshot.processes.constLast().pid));
    QCOMPARE(tree->currentItem(), lastItem);
    QVERIFY(tree->visualItemRect(lastItem).intersects(tree->viewport()->rect()));
    for (int hiddenState = 0; hiddenState < 3; ++hiddenState) {
        tree->setCurrentItem(otherItem);
        auto* ancestor = otherItem->parent();
        if (hiddenState == 0) {
            otherItem->setHidden(true);
        } else if (hiddenState == 1) {
            ancestor->setHidden(true);
        } else {
            ancestor->setExpanded(false);
        }
        for (QWidget* receiver : {static_cast<QWidget*>(tree), tree->viewport()}) {
            sendContextMenu(receiver, QContextMenuEvent::Keyboard, QPoint(0, 0));
            QVERIFY(!menuOpened);
            QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("unchanged clipboard"));
            QCOMPARE(tree->currentItem(), otherItem);
        }
        otherItem->setHidden(false);
        ancestor->setHidden(false);
        ancestor->setExpanded(true);
    }
    tree->scrollToItem(item);
    QCoreApplication::processEvents();
    const QRect updatedItemRect = tree->visualItemRect(item);
    QVERIFY(!updatedItemRect.isEmpty());

    bool commandCaptured = false;
    bool commandExplanationVisible = false;
    QTimer::singleShot(0, &window, [&]() {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu == nullptr) {
            return;
        }
        window.processTreeIdleTimer_->start(10000);
        auto replacement = snapshot;
        replacement.processes[0].startTimeTicks += 10000;
        replacement.processes[0].command = QStringLiteral("replacement-command");
        window.applySnapshot(replacement);
        if (auto* action = menu->findChild<QAction*>(QStringLiteral("copyProcessCommandAction"))) {
            commandExplanationVisible = menu->toolTipsVisible()
                && action->toolTip().contains(QStringLiteral("未重建 shell 引号"))
                && action->toolTip().contains(QStringLiteral("可执行路径或进程名"));
            action->trigger();
            commandCaptured = true;
        }
        menu->close();
    });
    menuTimeout.start(2000);
    window.showProcessContextMenu(updatedItemRect.center());
    menuTimeout.stop();
    QVERIFY(commandCaptured);
    QVERIFY(commandExplanationVisible);
    QCOMPARE(QApplication::clipboard()->text(), parent.command);
    QVERIFY(window.processForItem(item) == nullptr);
    window.showProcessDetails(parent.pid, parent.startTimeTicks, false);
    QVERIFY(window.processDetails_.isEmpty());
    window.processTreeIdleTimer_->stop();
    window.processTreeUpdatePending_ = false;
}

void GuiSmokeTest::processTreeSortIsStableForEqualValues()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(3);
    for (auto& process : snapshot.processes) {
        process.pssBytes = 8 * kMiB;
        process.swapPssBytes = 4 * kMiB;
    }
    window.applySnapshot(snapshot);
    window.processTree_->sortItems(2, Qt::AscendingOrder);

    const auto childOrder = [&window]() {
        QStringList identities;
        const auto* group = window.processTree_->topLevelItem(0);
        const auto* root = group->child(0);
        for (int index = 0; index < root->childCount(); ++index) {
            identities.push_back(root->child(index)->data(0, kProcessIdentityRole).toString());
        }
        return identities;
    };
    const QStringList firstOrder = childOrder();
    QVERIFY(std::is_sorted(firstOrder.cbegin(), firstOrder.cend()));

    std::reverse(snapshot.processes.begin(), snapshot.processes.end());
    window.applySnapshot(snapshot);
    QCOMPARE(childOrder(), firstOrder);
}

void GuiSmokeTest::processGroupContextMenuProvidesReadOnlyActions()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.applySnapshot(syntheticSnapshot(2));
    window.show();
    QCoreApplication::processEvents();
    auto* tree = window.processTree_;
    auto* group = tree->topLevelItem(0);
    QVERIFY(group != nullptr);
    QCOMPARE(group->text(0), QStringLiteral("后台与未关联应用进程"));
    QVERIFY(group->isExpanded());
    QVERIFY(tree->toolTip().contains(QStringLiteral("后台汇总行除外")));
    const QRect itemRect = tree->visualItemRect(group);
    QVERIFY(!itemRect.isEmpty());

    bool menuOpened = false;
    bool actionsCorrect = false;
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
        menuOpened = true;
        QStringList labels;
        for (const QAction* action : menu->actions()) {
            if (!action->isSeparator()) {
                labels.push_back(action->text());
            }
        }
        actionsCorrect = labels == QStringList{QStringLiteral("复制汇总行"), QStringLiteral("收起全部进程")};
        if (auto* copy = menu->findChild<QAction*>(QStringLiteral("copyProcessSummaryAction"))) {
            copy->trigger();
        }
        if (auto* collapse = menu->findChild<QAction*>(QStringLiteral("toggleProcessGroupExpansionAction"))) {
            group->setExpanded(false);
            collapse->trigger();
        }
        menu->close();
    });
    menuTimeout.start(2000);
    window.showProcessContextMenu(itemRect.center());
    menuTimeout.stop();
    QVERIFY(menuOpened);
    QVERIFY(actionsCorrect);
    QStringList cells;
    for (int column = 0; column < tree->columnCount(); ++column) {
        cells.push_back(group->text(column));
    }
    QCOMPARE(QApplication::clipboard()->text(), cells.join(QLatin1Char('\t')));
    QVERIFY(!group->isExpanded());
    QVERIFY(!group->child(0)->isExpanded());

    const QRect collapsedRect = tree->visualItemRect(group);
    QVERIFY(!collapsedRect.isEmpty());
    bool expanded = false;
    QTimer::singleShot(0, &window, [&]() {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            if (auto* expand = menu->findChild<QAction*>(QStringLiteral("toggleProcessGroupExpansionAction"))) {
                expanded = expand->text() == QStringLiteral("展开全部进程");
                group->setExpanded(true);
                expand->trigger();
            }
            menu->close();
        }
    });
    menuTimeout.start(2000);
    window.showProcessContextMenu(collapsedRect.center());
    menuTimeout.stop();
    QVERIFY(expanded);
    QVERIFY(group->isExpanded());
    QVERIFY(group->child(0)->isExpanded());
}

void GuiSmokeTest::overviewSidebarStaysVisible()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.applySnapshot(syntheticSnapshot(2));
    window.resize(800, 600);
    window.show();
    window.activateWindow();
    QCoreApplication::processEvents();
    auto* splitter = window.findChild<QSplitter*>(QStringLiteral("mainSplitter"));
    QVERIFY(splitter != nullptr);
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("toggleOverviewButton")) == nullptr);
    QVERIFY(splitter->widget(0)->isVisible());
    const int initialWidth = window.processTree_->width();
    QTest::keyClick(&window, Qt::Key_B, Qt::ControlModifier);
    QCoreApplication::processEvents();
    QVERIFY(splitter->widget(0)->isVisible());
    QVERIFY(window.processTree_->width() <= initialWidth + 2);
    {
        memonitor::MainWindow restored(nullptr, false);
        stopAutomaticRefresh(restored);
        restored.show();
        QCoreApplication::processEvents();
        auto* restoredSplitter = restored.findChild<QSplitter*>(QStringLiteral("mainSplitter"));
        QVERIFY(restoredSplitter != nullptr);
        QVERIFY(restoredSplitter->widget(0)->isVisible());
    }
}

void GuiSmokeTest::processDetailsFitDarkAndLightPalettes_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<QSize>("dialogSize");
    QTest::addColumn<bool>("largeFont");
    QTest::newRow("dark-default") << true << QSize(560, 600) << false;
    QTest::newRow("light-default") << false << QSize(560, 600) << false;
    QTest::newRow("dark-small") << true << QSize(400, 400) << false;
    QTest::newRow("light-large-font") << false << QSize(400, 400) << true;
}

void GuiSmokeTest::processDetailsFitDarkAndLightPalettes()
{
    QFETCH(bool, dark);
    QFETCH(QSize, dialogSize);
    QFETCH(bool, largeFont);
    const QPalette savedPalette = qApp->palette();
    const QFont savedFont = qApp->font();
    const auto restoreAppearance = qScopeGuard([savedPalette, savedFont]() {
        qApp->setPalette(savedPalette);
        qApp->setFont(savedFont);
    });
    QPalette palette = savedPalette;
    const QColor background = dark ? QColor(35, 38, 41) : QColor(239, 240, 241);
    const QColor text = dark ? QColor(239, 240, 241) : QColor(35, 38, 41);
    palette.setColor(QPalette::Window, background);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::Button, background);
    palette.setColor(QPalette::Base, dark ? QColor(27, 30, 32) : QColor(252, 252, 252));
    qApp->setPalette(palette);
    if (largeFont) {
        QFont enlarged = savedFont;
        enlarged.setPointSizeF(std::max(16.0, savedFont.pointSizeF() + 6.0));
        qApp->setFont(enlarged);
    }
    auto snapshot = syntheticSnapshot(1);
    snapshot.processes[0].name = QStringLiteral("browser-renderer");
    snapshot.processes[0].pssBytes = 768 * kMiB;
    snapshot.processes[0].swapPssBytes = 2 * kGiB;
    snapshot.processes[0].command = QStringLiteral("/usr/lib/browser/browser --type=renderer --profile-directory='Profile 1' --lang=zh-CN --enable-features=SharedMemory");
    memonitor::ProcessDetailsDialog dialog(snapshot.processes.at(0), true);
    dialog.setAttribute(Qt::WA_DeleteOnClose, false);
    dialog.updateSnapshot(snapshot, {syntheticWindow(snapshot.processes.at(0).pid)}, false);
    dialog.resize(dialogSize);
    dialog.show();
    QCoreApplication::processEvents();
    QCOMPARE(dialog.size(), dialogSize);
    auto* scroll = dialog.findChild<QScrollArea*>(QStringLiteral("processDetailsScroll"));
    auto* copy = dialog.findChild<QPushButton*>(QStringLiteral("copyProcessDetailsButton"));
    auto* command = dialog.findChild<QPlainTextEdit*>(QStringLiteral("processDetailsCommand"));
    auto* windows = dialog.findChild<QPlainTextEdit*>(QStringLiteral("processDetailsWindows"));
    QVERIFY(scroll != nullptr && copy != nullptr && command != nullptr && windows != nullptr);
    QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
    QVERIFY(dialog.rect().contains(QRect(copy->mapTo(&dialog, QPoint()), copy->size())));
    QVERIFY(copy->mapTo(&dialog, QPoint()).y() > scroll->mapTo(&dialog, scroll->rect().bottomLeft()).y());
    for (const QString& objectName : {QStringLiteral("processDetailsMemory"), QStringLiteral("processDetailsSwap"),
                                     QStringLiteral("processDetailsFootprint")}) {
        auto* value = dialog.findChild<QLabel*>(objectName);
        QVERIFY(value != nullptr);
        QVERIFY2(value->width() >= value->fontMetrics().horizontalAdvance(value->text()), qPrintable(objectName));
    }
    for (QWidget* field : std::array<QWidget*, 2>{command, windows}) {
        scroll->ensureVisible(field->mapTo(scroll->widget(), field->rect().center()).x(),
                              field->mapTo(scroll->widget(), field->rect().center()).y(),
                              (field->width() + 1) / 2 + 2, (field->height() + 1) / 2 + 2);
        QCoreApplication::processEvents();
        const QRect bounds(field->mapTo(scroll->viewport(), QPoint()), field->size());
        QVERIFY2(scroll->viewport()->rect().contains(bounds),
                 qPrintable(QStringLiteral("%1: field %2,%3 %4x%5; viewport %6x%7")
                                .arg(field->objectName()).arg(bounds.x()).arg(bounds.y())
                                .arg(bounds.width()).arg(bounds.height())
                                .arg(scroll->viewport()->width()).arg(scroll->viewport()->height())));
    }
    scroll->verticalScrollBar()->setValue(0);
    const QPixmap rendered = dialog.grab();
    QVERIFY(!rendered.isNull());
    const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
    if (!screenshotRoot.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshotRoot));
        const QString filename = QStringLiteral("details-%1-%2x%3%4.png")
                                     .arg(dark ? QStringLiteral("dark") : QStringLiteral("light"))
                                     .arg(dialogSize.width()).arg(dialogSize.height())
                                     .arg(largeFont ? QStringLiteral("-large-font") : QString());
        QVERIFY(rendered.save(QDir(screenshotRoot).filePath(filename)));
    }
}

void GuiSmokeTest::processDetailsFieldsTrackFontChanges_data()
{
    QTest::addColumn<bool>("applicationFont");
    QTest::addColumn<bool>("smallValues");
    QTest::newRow("dialog-font") << false << false;
    QTest::newRow("application-font") << true << false;
    QTest::newRow("dialog-font-small-values") << false << true;
    QTest::newRow("application-font-small-values") << true << true;
}

void GuiSmokeTest::processDetailsFieldsTrackFontChanges()
{
    QFETCH(bool, applicationFont);
    QFETCH(bool, smallValues);
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    auto snapshot = syntheticSnapshot(1);
    snapshot.processes[0].name = QString(15, QLatin1Char('W'));
    snapshot.processes[0].userName = QString(32, QLatin1Char('w'));
    snapshot.processes[0].pssBytes = smallValues ? 1 : 768 * kMiB;
    snapshot.processes[0].swapPssBytes = smallValues ? 0 : 2 * kGiB;
    snapshot.processes[0].command = QStringLiteral("fixture --profile 'with spaces'\n--lang=zh-CN");
    auto associatedWindow = syntheticWindow(snapshot.processes.constFirst().pid);
    associatedWindow.title = QStringLiteral("Fixture window");
    memonitor::ProcessDetailsDialog dialog(snapshot.processes.constFirst(), false);
    dialog.setAttribute(Qt::WA_DeleteOnClose, false);
    dialog.updateSnapshot(snapshot, {associatedWindow}, true);
    auto* command = dialog.findChild<QPlainTextEdit*>(QStringLiteral("processDetailsCommand"));
    auto* windows = dialog.findChild<QPlainTextEdit*>(QStringLiteral("processDetailsWindows"));
    auto* name = dialog.findChild<QTextEdit*>(QStringLiteral("processDetailsName"));
    auto* user = dialog.findChild<QTextEdit*>(QStringLiteral("processDetailsUser"));
    auto* scroll = dialog.findChild<QScrollArea*>(QStringLiteral("processDetailsScroll"));
    auto* copy = dialog.findChild<QPushButton*>(QStringLiteral("copyProcessDetailsButton"));
    QVERIFY(command != nullptr && windows != nullptr && name != nullptr && user != nullptr && scroll != nullptr && copy != nullptr);
    auto* buttons = dialog.findChild<QDialogButtonBox*>();
    QVERIFY(buttons != nullptr && buttons->button(QDialogButtonBox::Close) != nullptr);
    std::array<QLabel*, 3> metrics{
        dialog.findChild<QLabel*>(QStringLiteral("processDetailsMemory")),
        dialog.findChild<QLabel*>(QStringLiteral("processDetailsSwap")),
        dialog.findChild<QLabel*>(QStringLiteral("processDetailsFootprint")),
    };
    for (const QLabel* metric : metrics) {
        QVERIFY(metric != nullptr);
    }
    dialog.resize(400, 400);
    dialog.show();
    QCoreApplication::processEvents();
    for (QPlainTextEdit* field : {command, windows}) {
        QTextCursor cursor = field->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(7, QTextCursor::KeepAnchor);
        field->setTextCursor(cursor);
    }
    const QString commandSelection = command->textCursor().selectedText();
    const QString windowSelection = windows->textCursor().selectedText();
    const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
    QStringList fontMismatches;
    QStringList layoutMismatches;
    QFont changedFont = dialog.font();
    for (const int pointSize : {10, 26, 10}) {
        changedFont.setPointSize(pointSize);
        if (applicationFont) {
            qApp->setFont(changedFont);
        } else {
            dialog.setFont(changedFont);
        }
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QCoreApplication::processEvents();
        QCOMPARE(buttons->button(QDialogButtonBox::Close)->text(), QStringLiteral("关闭"));
        for (QTextEdit* field : {name, user}) {
            const QPoint center = field->mapTo(scroll->widget(), field->rect().center());
            scroll->ensureVisible(center.x(), center.y(),
                                  (field->width() + 1) / 2 + 2, (field->height() + 1) / 2 + 2);
            QCoreApplication::processEvents();
            const QRect bounds(field->mapTo(scroll->viewport(), QPoint()), field->size());
            QVERIFY2(scroll->viewport()->rect().contains(bounds),
                     qPrintable(QStringLiteral("%1 must fit at %2pt: field %3,%4 %5x%6, viewport %7x%8")
                                    .arg(field->objectName()).arg(pointSize).arg(bounds.x()).arg(bounds.y())
                                    .arg(field->width()).arg(field->height())
                                    .arg(scroll->viewport()->width()).arg(scroll->viewport()->height())));
            QCOMPARE(field->horizontalScrollBar()->maximum(), 0);
            QCOMPARE(field->verticalScrollBar()->maximum(), 0);
            QVERIFY(field->document()->size().height() <= field->viewport()->height());
            for (QTextBlock block = field->document()->begin(); block.isValid(); block = block.next()) {
                const QTextLayout* textLayout = block.layout();
                for (int lineIndex = 0; lineIndex < textLayout->lineCount(); ++lineIndex) {
                    const QTextLine line = textLayout->lineAt(lineIndex);
                    QVERIFY2(line.naturalTextWidth() <= line.width() + 1,
                             "Every line of a process name or user identity must fit without clipping.");
                }
            }
        }
        QCOMPARE(name->toPlainText(), snapshot.processes.constFirst().name);
        QCOMPARE(name->font().pointSizeF(), std::max(14, pointSize + 4));
        QCOMPARE(name->font().weight(), QFont::DemiBold);
        for (const QLabel* label : metrics) {
            const qreal expectedSize = pointSize + 2;
            if (label->font().pointSizeF() != expectedSize) {
                fontMismatches.push_back(QStringLiteral("%1 at %2 pt: expected %3, got %4")
                                            .arg(label->objectName()).arg(pointSize)
                                            .arg(expectedSize).arg(label->font().pointSizeF()));
            }
            QCOMPARE(label->font().weight(), QFont::DemiBold);
        }
        for (QLabel* metric : metrics) {
            scroll->ensureWidgetVisible(metric);
            QCoreApplication::processEvents();
            if (metric->width() < metric->fontMetrics().horizontalAdvance(metric->text())) {
                layoutMismatches.push_back(QStringLiteral("%1 at %2 pt: width %3, needs %4")
                                              .arg(metric->objectName()).arg(pointSize).arg(metric->width())
                                              .arg(metric->fontMetrics().horizontalAdvance(metric->text())));
            }
            const QRect metricBounds(metric->mapTo(scroll->viewport(), QPoint()), metric->size());
            QVERIFY2(scroll->viewport()->rect().contains(metricBounds), qPrintable(metric->objectName()));
            const auto captions = metric->parentWidget()->findChildren<QLabel*>(QString(), Qt::FindDirectChildrenOnly);
            for (QLabel* caption : captions) {
                if (caption == metric) {
                    continue;
                }
                const int requiredHeight = caption->heightForWidth(caption->width());
                if (caption->width() < caption->minimumSizeHint().width() || caption->height() < requiredHeight) {
                    layoutMismatches.push_back(QStringLiteral("%1 at %2 pt: caption %3x%4, minimum width %5, required height %6")
                                                  .arg(caption->text()).arg(pointSize)
                                                  .arg(caption->width()).arg(caption->height())
                                                  .arg(caption->minimumSizeHint().width()).arg(requiredHeight));
                }
            }
        }
        QVERIFY(scroll->widget()->width() <= scroll->viewport()->width());
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        QVERIFY(dialog.rect().contains(QRect(copy->mapTo(&dialog, QPoint()), copy->size())));
        if (!screenshotRoot.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshotRoot));
            QVERIFY(dialog.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("details-metrics-%1-%2pt%3.png")
                    .arg(applicationFont ? QStringLiteral("application") : QStringLiteral("dialog")).arg(pointSize)
                    .arg(smallValues ? QStringLiteral("-small-values") : QString()))));
            scroll->verticalScrollBar()->setValue(0);
            QVERIFY(dialog.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("details-font-%1-%2pt%3.png")
                    .arg(applicationFont ? QStringLiteral("application") : QStringLiteral("dialog")).arg(pointSize)
                    .arg(smallValues ? QStringLiteral("-small-values") : QString()))));
        }
        for (QPlainTextEdit* field : {command, windows}) {
            const int lines = field == command ? 3 : 2;
            QCOMPARE(field->font().pointSize(), pointSize);
            QCOMPARE(field->minimumHeight(), field->fontMetrics().lineSpacing() * lines + 16);
            QCOMPARE(field->maximumHeight(), field->fontMetrics().lineSpacing() * (lines + 2) + 16);
            QVERIFY(field->isReadOnly());
            QVERIFY(field->tabChangesFocus());
        }
        QCOMPARE(command->toPlainText(), snapshot.processes.constFirst().command);
        QCOMPARE(windows->toPlainText(), associatedWindow.title);
        QCOMPARE(command->textCursor().selectedText(), commandSelection);
        QCOMPARE(windows->textCursor().selectedText(), windowSelection);
    }
    QVERIFY2(fontMismatches.isEmpty(), qPrintable(fontMismatches.join(QLatin1Char('\n'))));
    QVERIFY2(layoutMismatches.isEmpty(), qPrintable(layoutMismatches.join(QLatin1Char('\n'))));
}

void GuiSmokeTest::dialogButtonCaptionsSurviveAppearanceChanges()
{
    const auto verifyCaptions = [](QDialog* dialog, bool settings) {
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(buttons != nullptr);
        const auto verify = [buttons, settings]() {
            if (settings) {
                QCOMPARE(buttons->button(QDialogButtonBox::Ok)->text(), QStringLiteral("保存"));
                QCOMPARE(buttons->button(QDialogButtonBox::Cancel)->text(), QStringLiteral("取消"));
            } else {
                QCOMPARE(buttons->button(QDialogButtonBox::Close)->text(), QStringLiteral("关闭"));
            }
        };
        verify();
        for (const auto type : {QEvent::StyleChange, QEvent::LanguageChange}) {
            QEvent event(type);
            QApplication::sendEvent(buttons, &event);
            QCoreApplication::processEvents();
            verify();
        }
    };
    auto snapshot = syntheticSnapshot(1);
    memonitor::ProcessDetailsDialog details(snapshot.processes.constFirst(), false);
    details.setAttribute(Qt::WA_DeleteOnClose, false);
    details.show();
    QCoreApplication::processEvents();
    verifyCaptions(&details, false);
    details.close();

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.applySnapshot(snapshot);
    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    for (const bool settings : {false, true}) {
        bool inspected = false;
        QTimer::singleShot(0, &window, [&]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog != nullptr);
            const auto closeDialog = qScopeGuard([dialog]() { dialog->reject(); });
            verifyCaptions(dialog, settings);
            inspected = true;
        });
        modalTimeout.start(2000);
        if (settings) {
            window.showSettings();
        } else {
            window.showOverviewDetails(QStringLiteral("内存详情"), window.overviewDetails_);
        }
        modalTimeout.stop();
        QVERIFY(inspected);
    }
}

void GuiSmokeTest::applicationContextMenuTargetsOwner()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.show();
    auto snapshot = syntheticSnapshot(2);
    snapshot.processes[0].name = QStringLiteral("<b>fixture application owner %1</b>");
    snapshot.processes[1].name = QStringLiteral("fixture-application-child");
    auto trackedWindow = syntheticWindow(snapshot.processes.constFirst().pid);
    trackedWindow.title = QStringLiteral("<i>owner window %2</i>");
    window.windows_ = {trackedWindow};
    window.applySnapshot(snapshot);
    QCoreApplication::processEvents();
    QTreeWidgetItem* application = window.processTree_->topLevelItem(0);
    QVERIFY(application != nullptr);
    QVERIFY(application->toolTip(0).contains(QStringLiteral("&lt;b&gt;fixture application owner %1&lt;/b&gt;")));
    QVERIFY(!application->toolTip(0).contains(QStringLiteral("<b>fixture application owner %1</b>")));
    QVERIFY(application->toolTip(0).contains(QStringLiteral("&lt;i&gt;owner window %2&lt;/i&gt;")));
    QVERIFY(!application->toolTip(0).contains(QStringLiteral("<i>owner window %2</i>")));
    const QRect itemRect = window.processTree_->visualItemRect(application);
    QVERIFY(!itemRect.isEmpty());
    bool menuOpened = false;
    bool actionsCorrect = false;
    QTimer menuTimeout;
    menuTimeout.setSingleShot(true);
    connect(&menuTimeout, &QTimer::timeout, &window, []() {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            menu->close();
        }
    });
    QTimer::singleShot(0, &window, [&menuOpened, &actionsCorrect]() {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu == nullptr) {
            return;
        }
        menuOpened = true;
        QStringList labels;
        for (const QAction* action : menu->actions()) {
            if (!action->isSeparator()) {
                labels.push_back(action->text());
            }
        }
        actionsCorrect = labels == QStringList{QStringLiteral("查看进程详情"), QStringLiteral("复制 PID"),
                                              QStringLiteral("复制命令行"), QStringLiteral("结束应用"),
                                              QStringLiteral("强制结束应用")};
        menu->close();
    });
    menuTimeout.start(2000);
    window.showProcessContextMenu(itemRect.center());
    menuTimeout.stop();
    QVERIFY(menuOpened);
    QVERIFY(actionsCorrect);
    QCOMPARE(window.processTree_->currentItem(), application);

    bool confirmationObserved = false;
    bool confirmationHasOwner = false;
    QTimer dismissConfirmation;
    dismissConfirmation.setInterval(10);
    connect(&dismissConfirmation, &QTimer::timeout, &window, [&]() {
        if (auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            confirmationObserved = true;
            confirmationHasOwner = dialog->text().contains(snapshot.processes.at(0).name)
                && dialog->text().contains(QString::number(snapshot.processes.at(0).pid))
                && dialog->textFormat() == Qt::PlainText;
            dialog->done(QMessageBox::Cancel);
        }
    });
    QTimer::singleShot(0, &window, []() {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            if (auto* action = menu->findChild<QAction*>(QStringLiteral("terminateApplicationAction"))) {
                menu->setActiveAction(action);
                QTest::keyClick(menu, Qt::Key_Return);
            } else {
                menu->close();
            }
        }
    });
    menuTimeout.start(2000);
    dismissConfirmation.start();
    window.showProcessContextMenu(itemRect.center());
    dismissConfirmation.stop();
    menuTimeout.stop();
    QVERIFY(confirmationObserved);
    QVERIFY(confirmationHasOwner);

    bool scopedConfirmationObserved = false;
    bool scopedConfirmationCorrect = false;
    bool confirmationSubmitted = false;
    QTimer dismissScopedConfirmation;
    dismissScopedConfirmation.setInterval(10);
    connect(&dismissScopedConfirmation, &QTimer::timeout, &window, [&]() {
        if (auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            if (dialog->windowTitle() == QStringLiteral("确认结束任务") && !confirmationSubmitted) {
                confirmationSubmitted = true;
                scopedConfirmationCorrect = dialog->text().contains(QStringLiteral("应用分组内的 2 个进程"));
                window.updateTrackedWindows({syntheticWindow(snapshot.processes.at(0).pid),
                                             syntheticWindow(snapshot.processes.at(1).pid)});
                if (auto* confirm = dialog->button(QMessageBox::Yes)) {
                    confirm->click();
                }
            } else if (dialog->windowTitle() == QStringLiteral("应用范围已变化")) {
                scopedConfirmationObserved = true;
                scopedConfirmationCorrect = scopedConfirmationCorrect
                    && dialog->text().contains(QStringLiteral("确认期间应用进程归属发生变化"))
                    && dialog->text().contains(QStringLiteral("未发送信号"));
                dialog->done(QMessageBox::Cancel);
            }
        }
    });
    QTimer::singleShot(0, &window, []() {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            if (auto* action = menu->findChild<QAction*>(QStringLiteral("terminateApplicationAction"))) {
                menu->setActiveAction(action);
                QTest::keyClick(menu, Qt::Key_Return);
            } else {
                menu->close();
            }
        }
    });
    dismissScopedConfirmation.start();
    window.showProcessContextMenu(itemRect.center());
    dismissScopedConfirmation.stop();
    QVERIFY(confirmationSubmitted);
    QVERIFY(scopedConfirmationObserved);
    QVERIFY(scopedConfirmationCorrect);
}

void GuiSmokeTest::terminationSignalsOwnedHelper_data()
{
    QTest::addColumn<bool>("force");
    QTest::addColumn<bool>("staleIdentity");
    QTest::newRow("sigterm") << false << false;
    QTest::newRow("sigkill") << true << false;
    QTest::newRow("changed-identity-is-rejected") << false << true;
}

void GuiSmokeTest::processTreeTerminationListsAllDescendants()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(20);
    for (int index = 1; index < snapshot.processes.size(); ++index) {
        snapshot.processes[index].ppid = snapshot.processes.at(index - 1).pid;
    }
    window.applySnapshot(snapshot);

    bool confirmationObserved = false;
    bool scopeCorrect = false;
    QTimer dismissConfirmation;
    dismissConfirmation.setInterval(10);
    connect(&dismissConfirmation, &QTimer::timeout, &window, [&]() {
        if (auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            confirmationObserved = dialog->windowTitle() == QStringLiteral("确认结束任务");
            scopeCorrect = dialog->text().contains(QStringLiteral("进程及其 19 个子进程"));
            dialog->done(QMessageBox::Cancel);
        }
    });
    QTimer timeout;
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    dismissConfirmation.start();
    timeout.start(3000);
    window.terminateProcessItem(snapshot.processes.constFirst().pid,
                                snapshot.processes.constFirst().startTimeTicks, true, false);
    dismissConfirmation.stop();
    timeout.stop();
    QVERIFY(confirmationObserved);
    QVERIFY(scopeCorrect);
}

void GuiSmokeTest::trackedWindowOrderIsStable()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(1);
    const auto process = snapshot.processes.constFirst();
    auto first = syntheticWindow(process.pid);
    first.title = QStringLiteral("First window");
    auto second = first;
    second.title = QStringLiteral("Second window");
    window.applySnapshot(snapshot);

    window.updateTrackedWindows({second, first});
    const QVector<memonitor::WindowInfo> initialOrder = window.windows_;
    QCOMPARE(initialOrder.size(), qsizetype{2});
    QCOMPARE(initialOrder.at(0).title, QStringLiteral("First window"));
    QCOMPARE(initialOrder.at(1).title, QStringLiteral("Second window"));
    QCOMPARE(window.processTree_->topLevelItem(0)->text(0), QStringLiteral("First window / Second window"));

    window.updateTrackedWindows({first, second});
    QVERIFY(window.windows_.size() == initialOrder.size());
    for (int index = 0; index < initialOrder.size(); ++index) {
        QCOMPARE(window.windows_.at(index).pid, initialOrder.at(index).pid);
        QCOMPARE(window.windows_.at(index).title, initialOrder.at(index).title);
    }
    QCOMPARE(window.processTree_->topLevelItem(0)->text(0), QStringLiteral("First window / Second window"));
}

void GuiSmokeTest::terminationSignalsOwnedHelper()
{
    QFETCH(bool, force);
    QFETCH(bool, staleIdentity);
    QProcess helper;
    helper.start(QStringLiteral("/bin/sleep"), {QStringLiteral("30")});
    QVERIFY(helper.waitForStarted(2000));
    const qint64 helperPid = helper.processId();
    const auto live = memonitor::MemorySampler::collect();
    const auto sampledHelper = std::find_if(live.processes.cbegin(), live.processes.cend(), [helperPid](const auto& process) {
        return process.pid == helperPid;
    });
    QVERIFY(sampledHelper != live.processes.cend());
    QVERIFY(sampledHelper->startTimeTicks > 0);
    auto snapshot = syntheticSnapshot(0);
    snapshot.processes = {*sampledHelper};
    if (staleIdentity) {
        ++snapshot.processes[0].startTimeTicks;
    }
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.applySnapshot(snapshot);

    bool confirmed = false;
    bool resultObserved = false;
    bool timedOut = false;
    QString resultText;
    QTimer dialogAutomation;
    dialogAutomation.setInterval(10);
    connect(&dialogAutomation, &QTimer::timeout, &window, [&]() {
        auto* message = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (message == nullptr) {
            return;
        }
        if (message->windowTitle() == QStringLiteral("确认结束任务")) {
            confirmed = message->text().contains(QString::number(helperPid));
            if (auto* button = message->button(QMessageBox::Yes)) {
                button->click();
            }
        } else if (message->windowTitle() == QStringLiteral("结束任务")) {
            resultText = message->text();
            resultObserved = true;
            message->accept();
        } else {
            message->reject();
        }
    });
    QTimer dialogTimeout;
    dialogTimeout.setSingleShot(true);
    connect(&dialogTimeout, &QTimer::timeout, &window, [&]() {
        timedOut = true;
        if (auto* message = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            message->reject();
        }
    });
    dialogAutomation.start();
    dialogTimeout.start(3000);
    window.terminateProcessItem(helperPid, snapshot.processes.constFirst().startTimeTicks, false, force);
    dialogAutomation.stop();
    dialogTimeout.stop();
    QVERIFY(!timedOut);
    QVERIFY(confirmed);
    QVERIFY(resultObserved);
    if (staleIdentity) {
        QVERIFY(resultText.contains(QStringLiteral("已发送 0 个信号")));
        QVERIFY(resultText.contains(QStringLiteral("未发送信号")));
        QCOMPARE(helper.state(), QProcess::Running);
        QVERIFY(!helper.waitForFinished(100));
        helper.terminate();
        QVERIFY(helper.waitForFinished(2000));
    } else {
        QVERIFY2(resultText.contains(QStringLiteral("已发送 1 个信号")), qPrintable(resultText));
        QVERIFY(helper.state() == QProcess::NotRunning || helper.waitForFinished(2000));
        QCOMPARE(helper.exitStatus(), QProcess::CrashExit);
        QCOMPARE(helper.exitCode(), force ? SIGKILL : SIGTERM);
    }
}

void GuiSmokeTest::processSelectionSurvivesSearchRefresh()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(3);
    window.applySnapshot(snapshot);
    auto* tree = window.processTree_;
    QTreeWidgetItem* selected = findProcess(tree, snapshot.processes.at(2).pid);
    QTreeWidgetItem* current = findProcess(tree, snapshot.processes.at(1).pid);
    QVERIFY(selected != nullptr && current != nullptr);
    tree->setCurrentItem(selected);
    tree->setCurrentItem(current, 3, QItemSelectionModel::NoUpdate);
    window.processFilter_->setText(QStringLiteral("fixture-that-does-not-exist"));
    QVERIFY(selected->isHidden());
    QVERIFY(selected->isSelected());
    QVERIFY(tree->selectedItems().isEmpty());

    for (const bool associated : {true, false}) {
        window.windows_.clear();
        if (associated) {
            window.windows_.push_back(syntheticWindow(snapshot.processes.constFirst().pid));
        }
        snapshot.processes[2].pssBytes += 4096;
        window.applySnapshot(snapshot);
        QCOMPARE(findProcess(tree, snapshot.processes.at(2).pid), selected);
        QVERIFY(selected->isHidden());
        QVERIFY(selected->isSelected());
        QCOMPARE(tree->currentItem(), current);
        QCOMPARE(tree->currentColumn(), 3);
        const QModelIndexList selectedRows = tree->selectionModel()->selectedRows();
        QCOMPARE(selectedRows.size(), 1);
        QCOMPARE(selectedRows.constFirst().data(kProcessIdentityRole).toString(),
                 selected->data(0, kProcessIdentityRole).toString());
    }
    window.processFilter_->clear();
    QVERIFY(!selected->isHidden());
    QCOMPARE(tree->selectedItems().size(), 1);
    QCOMPARE(tree->selectedItems().constFirst(), selected);
    QCOMPARE(tree->currentItem(), current);
    QCOMPARE(tree->currentColumn(), 3);

    tree->clearSelection();
    window.processFilter_->setText(QStringLiteral("fixture-that-does-not-exist"));
    window.applySnapshot(snapshot);
    window.processFilter_->clear();
    QVERIFY(tree->selectionModel()->selectedRows().isEmpty());
    QCOMPARE(tree->currentItem(), current);
    QCOMPARE(tree->currentColumn(), 3);
}

void GuiSmokeTest::clearingSearchRestoresExpansionAndScroll()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.show();
    auto snapshot = syntheticSnapshot(160);
    window.windows_ = {syntheticWindow(snapshot.processes.constFirst().pid)};
    window.applySnapshot(snapshot);
    QCoreApplication::processEvents();
    QTreeWidget* tree = window.processTree_;
    QTreeWidgetItem* owner = findProcess(tree, snapshot.processes.at(0).pid);
    QTreeWidgetItem* parent = findProcess(tree, snapshot.processes.at(16).pid);
    QVERIFY(owner != nullptr);
    QVERIFY(parent != nullptr);
    owner->setExpanded(true);
    parent->setExpanded(false);
    tree->scrollToItem(parent, QAbstractItemView::PositionAtTop);
    QCoreApplication::processEvents();
    const int originalScroll = tree->verticalScrollBar()->value();
    window.processTreeIdleTimer_->stop();
    window.processFilter_->setText(QString::number(snapshot.processes.at(17).pid));
    QVERIFY(parent->isExpanded());
    snapshot.processes[17].pssBytes += 4096;
    window.updateProcessTree(snapshot);
    QVERIFY(parent->isExpanded());
    window.processFilter_->clear();
    QVERIFY(!parent->isExpanded());
    QVERIFY(owner->isExpanded());
    QCOMPARE(tree->verticalScrollBar()->value(), originalScroll);

    QTreeWidgetItem* application = owner->parent();
    QVERIFY(application != nullptr);
    application->setExpanded(false);
    window.processFilter_->setText(window.windows_.constFirst().title);
    QVERIFY(application->isExpanded());
    window.processFilter_->clear();
    QVERIFY(!application->isExpanded());
}

void GuiSmokeTest::clearingSearchRestoresExpansionAfterWindowAssociationChanges_data()
{
    QTest::addColumn<bool>("expanded");
    QTest::newRow("expanded-parent") << true;
    QTest::newRow("collapsed-parent") << false;
}

void GuiSmokeTest::clearingSearchRestoresExpansionAfterWindowAssociationChanges()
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
        window.processFilter_->setText(QString::number(snapshot.processes.at(3).pid));
        QVERIFY(parent->isExpanded());
        QVERIFY(nested->isExpanded());
        window.windows_ = windows;
        window.updateProcessTree(snapshot);
        QCOMPARE(findProcess(tree, snapshot.processes.at(0).pid), root);
        QCOMPARE(findProcess(tree, snapshot.processes.at(1).pid), parent);
        QCOMPARE(findProcess(tree, snapshot.processes.at(2).pid), nested);
        QCOMPARE(findProcess(tree, snapshot.processes.at(3).pid), leaf);
        QCOMPARE(nested->parent(), parent);
        QCOMPARE(leaf->parent(), nested);
        QVERIFY(parent->isExpanded());
        QVERIFY(nested->isExpanded());
        QVERIFY(!leaf->isHidden());

        window.processFilter_->clear();
        QVERIFY(root->isExpanded());
        QCOMPARE(parent->isExpanded(), expanded);
        QCOMPARE(nested->isExpanded(), !expanded);
        QVERIFY(!root->isHidden());
        QVERIFY(!leaf->isHidden());
        QVERIFY(window.expansionBeforeSearch_.isEmpty());
    }
}

void GuiSmokeTest::clearingSearchRestoresNewRowsAndPrunesExitedState()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(1);
    window.applySnapshot(snapshot);
    auto* tree = window.processTree_;
    QTreeWidgetItem* root = findProcess(tree, snapshot.processes.at(0).pid);
    QVERIFY(root != nullptr);
    root->setExpanded(true);
    window.processFilter_->setText(QStringLiteral("new-search-leaf"));

    snapshot = syntheticSnapshot(3);
    snapshot.processes[2].ppid = snapshot.processes.at(1).pid;
    snapshot.processes[2].name = QStringLiteral("new-search-leaf");
    window.applySnapshot(snapshot);
    QTreeWidgetItem* parent = findProcess(tree, snapshot.processes.at(1).pid);
    QTreeWidgetItem* leaf = findProcess(tree, snapshot.processes.at(2).pid);
    QVERIFY(parent != nullptr && leaf != nullptr);
    QCOMPARE(leaf->parent(), parent);
    QVERIFY(parent->isExpanded());
    const QString parentIdentity = parent->data(0, kProcessIdentityRole).toString();
    QVERIFY(window.expansionBeforeSearch_.contains(parentIdentity));
    QVERIFY(!window.expansionBeforeSearch_.value(parentIdentity));
    QCOMPARE(window.expansionBeforeSearch_.size(), window.processItems_.size());

    snapshot.processes[1].pssBytes += 4096;
    window.applySnapshot(snapshot);
    QVERIFY(parent->isExpanded());
    QVERIFY(!window.expansionBeforeSearch_.value(parentIdentity));

    ++snapshot.processes[1].startTimeTicks;
    window.applySnapshot(snapshot);
    parent = findProcess(tree, snapshot.processes.at(1).pid);
    QVERIFY(parent != nullptr);
    const QString replacementIdentity = parent->data(0, kProcessIdentityRole).toString();
    QVERIFY(replacementIdentity != parentIdentity);
    QVERIFY(!window.expansionBeforeSearch_.contains(parentIdentity));
    QVERIFY(window.expansionBeforeSearch_.contains(replacementIdentity));
    QVERIFY(!window.expansionBeforeSearch_.value(replacementIdentity));
    QCOMPARE(window.expansionBeforeSearch_.size(), window.processItems_.size());
    QVERIFY(parent->isExpanded());
    QCOMPARE(leaf->parent(), parent);

    window.processFilter_->clear();
    QVERIFY(root->isExpanded());
    QVERIFY(!parent->isExpanded());
    QCOMPARE(findProcess(tree, snapshot.processes.at(2).pid), leaf);
    QVERIFY(!leaf->isHidden());
    QVERIFY(window.expansionBeforeSearch_.isEmpty());
}

void GuiSmokeTest::clearingSearchKeepsCollapsedParentWhenScrollAnchorMoves()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(64);
    for (int index = 2; index < snapshot.processes.size(); ++index) {
        snapshot.processes[index].ppid = snapshot.processes.at(1).pid;
    }
    const auto firstWindow = syntheticWindow(snapshot.processes.at(0).pid);
    const auto secondWindow = syntheticWindow(snapshot.processes.at(1).pid);
    window.windows_ = {firstWindow, secondWindow};
    window.applySnapshot(snapshot);
    window.show();
    QCoreApplication::processEvents();
    auto* tree = window.processTree_;
    QTreeWidgetItem* root = findProcess(tree, snapshot.processes.at(0).pid);
    QTreeWidgetItem* parent = findProcess(tree, snapshot.processes.at(1).pid);
    QTreeWidgetItem* anchor = findProcess(tree, snapshot.processes.at(32).pid);
    QVERIFY(root != nullptr && parent != nullptr && anchor != nullptr);
    root->setExpanded(false);
    parent->setExpanded(true);
    tree->scrollToItem(anchor, QAbstractItemView::PositionAtTop);
    QCoreApplication::processEvents();
    QCOMPARE(tree->itemAt(QPoint(0, 0)), anchor);
    QVERIFY(!root->isExpanded());
    window.processTreeIdleTimer_->stop();

    window.processFilter_->setText(QString::number(snapshot.processes.at(32).pid));
    QCOMPARE(window.scrollAnchorBeforeSearch_, anchor->data(0, kProcessIdentityRole).toString());
    window.windows_ = {firstWindow};
    window.updateProcessTree(snapshot);
    QCOMPARE(parent->parent(), root);
    QCOMPARE(anchor->parent(), parent);
    QVERIFY(root->isExpanded());
    QVERIFY(parent->isExpanded());

    window.processFilter_->clear();
    QCOMPARE(findProcess(tree, snapshot.processes.at(32).pid), anchor);
    QVERIFY(!root->isExpanded());
    QVERIFY(parent->isExpanded());
    QVERIFY(tree->visualItemRect(anchor).isEmpty());
    QVERIFY(window.expansionBeforeSearch_.isEmpty());
    QVERIFY(window.scrollAnchorBeforeSearch_.isEmpty());
}
