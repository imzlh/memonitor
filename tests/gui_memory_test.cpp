#include "gui_test_support.h"

#include <QPromise>

#include <QAccessible>
#include <QCursor>
#include <QEvent>
#include <QHeaderView>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QToolButton>
#include <QToolTip>
#include <QtTest/qtestwheel.h>

namespace {

template<typename Predicate>
bool waitForStableOverview(QScrollArea* scroll, Predicate ready)
{
    QList<QRect> previousGeometry;
    QElapsedTimer stableDuration;
    stableDuration.start();
    int geometryChanges = 0;
    const bool settled = QTest::qWaitFor([scroll, &ready, &previousGeometry, &stableDuration, &geometryChanges]() {
        bool labelsFit = true;
        QList<QRect> geometry{scroll->viewport()->geometry(), scroll->widget()->geometry(),
                              QRect(0, 0, scroll->verticalScrollBar()->maximum(),
                                    scroll->horizontalScrollBar()->maximum())};
        for (const auto* child : scroll->widget()->findChildren<QWidget*>()) {
            if (child->isVisible()) {
                geometry.append(child->geometry());
                const auto* label = qobject_cast<const QLabel*>(child);
                if (label == nullptr || label->text().isEmpty()) {
                    continue;
                }
                const int requiredHeight = label->wordWrap()
                    ? label->heightForWidth(label->width()) : label->sizeHint().height();
                labelsFit = labelsFit && label->height() >= requiredHeight;
                for (const QWidget* ancestor = label->parentWidget(); ancestor != nullptr;
                     ancestor = ancestor->parentWidget()) {
                    labelsFit = labelsFit && ancestor->rect().contains(
                        QRect(label->mapTo(ancestor, QPoint()), label->size()));
                    if (ancestor == scroll->widget()) {
                        break;
                    }
                }
            }
        }
        if (geometry != previousGeometry || !ready() || !labelsFit) {
            geometryChanges += geometry != previousGeometry ? 1 : 0;
            previousGeometry = geometry;
            stableDuration.restart();
            return false;
        }
        return stableDuration.elapsed() >= 150;
    }, 1500);
    if (!settled) {
        QStringList failures;
        for (const auto* label : scroll->widget()->findChildren<QLabel*>()) {
            if (!label->isVisible() || label->text().isEmpty()) {
                continue;
            }
            const int requiredHeight = label->wordWrap()
                ? label->heightForWidth(label->width()) : label->sizeHint().height();
            if (label->height() < requiredHeight) {
                failures.append(QStringLiteral("%1: height %2 < %3 at width %4")
                                    .arg(label->text()).arg(label->height()).arg(requiredHeight).arg(label->width()));
            }
            for (const QWidget* ancestor = label->parentWidget(); ancestor != nullptr;
                 ancestor = ancestor->parentWidget()) {
                const QRect bounds(label->mapTo(ancestor, QPoint()), label->size());
                if (!ancestor->rect().contains(bounds)) {
                    failures.append(QStringLiteral("%1: bounds %2,%3 %4x%5 exceed %6 %7x%8")
                                        .arg(label->text()).arg(bounds.x()).arg(bounds.y())
                                        .arg(bounds.width()).arg(bounds.height())
                                        .arg(ancestor->objectName().isEmpty()
                                                 ? QString::fromLatin1(ancestor->metaObject()->className())
                                                 : ancestor->objectName())
                                        .arg(ancestor->width()).arg(ancestor->height()));
                    break;
                }
                if (ancestor == scroll->widget()) {
                    break;
                }
            }
        }
        qWarning().noquote() << QStringLiteral("Overview layout failed: ready=%1 changes=%2 stable=%3ms; %4")
                                   .arg(ready()).arg(geometryChanges).arg(stableDuration.elapsed())
                                   .arg(failures.join(QStringLiteral("; ")));
    }
    return settled;
}

}

void GuiSmokeTest::windowLayoutPersistsAcrossInstances()
{
    QSettings settings(QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
    const bool hadGeometry = settings.contains(QStringLiteral("windowGeometry"));
    const QVariant oldGeometry = settings.value(QStringLiteral("windowGeometry"));
    const bool hadSplitterState = settings.contains(QStringLiteral("mainSplitterState"));
    const QVariant oldSplitterState = settings.value(QStringLiteral("mainSplitterState"));
    const auto restoreSettings = qScopeGuard([&settings, hadGeometry, oldGeometry, hadSplitterState, oldSplitterState]() {
        if (hadGeometry) {
            settings.setValue(QStringLiteral("windowGeometry"), oldGeometry);
        } else {
            settings.remove(QStringLiteral("windowGeometry"));
        }
        if (hadSplitterState) {
            settings.setValue(QStringLiteral("mainSplitterState"), oldSplitterState);
        } else {
            settings.remove(QStringLiteral("mainSplitterState"));
        }
        settings.sync();
    });
    settings.remove(QStringLiteral("windowGeometry"));
    settings.remove(QStringLiteral("mainSplitterState"));
    settings.sync();

    const QRect availableGeometry = QApplication::primaryScreen() != nullptr
        ? QApplication::primaryScreen()->availableGeometry() : QRect(0, 0, 1120, 760);
    const auto sizeWithinScreen = [&availableGeometry](const QSize& requested) {
        return requested.boundedTo(availableGeometry.size()).expandedTo(QSize(800, 600));
    };
    const QSize savedSize = sizeWithinScreen(QSize(960, 640));
    QByteArray savedSplitterState;
    {
        memonitor::MainWindow first(nullptr, false);
        stopAutomaticRefresh(first);
        first.resize(savedSize);
        first.move(availableGeometry.center() - QPoint(savedSize.width() / 2, savedSize.height() / 2));
        auto* splitter = first.findChild<QSplitter*>(QStringLiteral("mainSplitter"));
        QVERIFY(splitter != nullptr);
        splitter->setSizes({320, 600});
        first.saveSettings();
        savedSplitterState = settings.value(QStringLiteral("mainSplitterState")).toByteArray();
        QCOMPARE(settings.value(QStringLiteral("windowGeometry")).toByteArray(), first.saveGeometry());
        QVERIFY(!savedSplitterState.isEmpty());
    }

    {
        memonitor::MainWindow restored(nullptr, false);
        stopAutomaticRefresh(restored);
        QCOMPARE(restored.size(), savedSize);
        auto* splitter = restored.findChild<QSplitter*>(QStringLiteral("mainSplitter"));
        QVERIFY(splitter != nullptr);
        QCOMPARE(splitter->saveState(), savedSplitterState);
    }

    settings.setValue(QStringLiteral("windowGeometry"), QByteArrayLiteral("not-a-geometry"));
    settings.remove(QStringLiteral("mainSplitterState"));
    settings.sync();
    {
        memonitor::MainWindow fallback(nullptr, false);
        stopAutomaticRefresh(fallback);
        QCOMPARE(fallback.size(), sizeWithinScreen(QSize(1120, 760)));
        auto* splitter = fallback.findChild<QSplitter*>(QStringLiteral("mainSplitter"));
        QVERIFY(splitter != nullptr);
        QVERIFY(splitter->sizes().at(0) <= 360);
    }

    {
        memonitor::MainWindow first(nullptr, false);
        stopAutomaticRefresh(first);
        first.move(availableGeometry.right() + 10000, availableGeometry.bottom() + 10000);
        first.saveSettings();
    }
    {
        memonitor::MainWindow restored(nullptr, false);
        stopAutomaticRefresh(restored);
        QVERIFY(availableGeometry.intersects(restored.frameGeometry()));
        QCOMPARE(restored.size(), sizeWithinScreen(QSize(1120, 760)));
    }
}

void GuiSmokeTest::createsNativeMonitorAndRefreshes()
{
    QSettings savedSettings(QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
    savedSettings.remove(QStringLiteral("closeToTray"));
    savedSettings.sync();
    QCOMPARE(savedSettings.status(), QSettings::NoError);
    QVERIFY(!savedSettings.contains(QStringLiteral("closeToTray")));

    memonitor::MainWindow window(nullptr, false);
    QVERIFY(window.closeToTray_);
    delete window.trayIcon_;
    window.trayIcon_ = nullptr;
    window.show();

    QVERIFY(window.isVisible());
    QCOMPARE(window.findChildren<QTabWidget*>().size(), 1);
    QCOMPARE(window.findChildren<QTableWidget*>().size(), 1);
    QCOMPARE(window.findChildren<QTreeWidget*>().size(), 1);
    QSplitter* mainSplitter = window.findChild<QSplitter*>(QStringLiteral("mainSplitter"));
    QVERIFY(mainSplitter != nullptr);

    QProgressBar* memoryProgress = window.findChild<QProgressBar*>(QStringLiteral("memoryProgress"));
    QVERIFY(memoryProgress != nullptr);
    QWidget* memoryChart = window.findChild<QWidget*>(QStringLiteral("memoryPieChart"));
    QVERIFY(memoryChart != nullptr);
    QVERIFY(window.findChildren<QComboBox*>().isEmpty());
    QCOMPARE(window.defaultProcessScope_, 0);
    QCOMPARE(window.findChildren<QLineEdit*>().size(), 1);
    QLineEdit* processFilter = window.findChild<QLineEdit*>(QStringLiteral("processFilter"));
    QVERIFY(processFilter != nullptr);
    QTreeWidget* processTree = window.findChild<QTreeWidget*>(QStringLiteral("processTree"));
    QVERIFY(processTree != nullptr);
    QVERIFY(processTree->parentWidget()->isAncestorOf(processFilter));
    auto* processScroll = window.findChild<QScrollArea*>(QStringLiteral("processScroll"));
    QVERIFY(processScroll != nullptr);
    QCOMPARE(processScroll->widget(), processTree->parentWidget());
    QVERIFY(window.findChild<QTabWidget*>()->indexOf(processScroll) >= 0);
    QPushButton* settingsButton = window.findChild<QPushButton*>(QStringLiteral("settingsButton"));
    QVERIFY(settingsButton != nullptr);
    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    modalTimeout.setInterval(2000);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    bool settingsApplied = false;
    bool closeToTrayReadBack = false;
    bool scopeLabelReadBack = false;
    QTimer::singleShot(0, &window, [&settingsApplied, &closeToTrayReadBack, &scopeLabelReadBack]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        auto* refreshInterval = dialog->findChild<QSpinBox*>(QStringLiteral("refreshIntervalSetting"));
        auto* defaultScope = dialog->findChild<QComboBox*>(QStringLiteral("defaultProcessScopeSetting"));
        auto* notifications = dialog->findChild<QCheckBox*>(QStringLiteral("notificationsSetting"));
        auto* closeToTray = dialog->findChild<QCheckBox*>(QStringLiteral("closeToTraySetting"));
        auto* form = dialog->findChild<QFormLayout*>();
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        if (refreshInterval == nullptr || defaultScope == nullptr || notifications == nullptr
            || closeToTray == nullptr || form == nullptr || buttons == nullptr
            || buttons->button(QDialogButtonBox::Ok) == nullptr) {
            dialog->reject();
            return;
        }
        const auto* scopeLabel = qobject_cast<QLabel*>(form->labelForField(defaultScope));
        scopeLabelReadBack = scopeLabel != nullptr && scopeLabel->text() == QStringLiteral("进程范围");
        refreshInterval->setValue(2500);
        defaultScope->setCurrentIndex(1);
        notifications->setChecked(false);
        closeToTrayReadBack = closeToTray->isChecked() && !closeToTray->isEnabled();
        settingsApplied = true;
        buttons->button(QDialogButtonBox::Ok)->click();
    });
    modalTimeout.start();
    settingsButton->click();
    modalTimeout.stop();
    QVERIFY(settingsApplied);
    QVERIFY(closeToTrayReadBack);
    QVERIFY(scopeLabelReadBack);
    QVERIFY(window.closeToTray_);
    QCOMPARE(window.defaultProcessScope_, 1);
    QCOMPARE(window.refreshIntervalMs_, 2500);
    QCOMPARE(window.refreshTimer_->interval(), 2500);
    savedSettings.sync();
    QCOMPARE(savedSettings.status(), QSettings::NoError);
    QCOMPARE(savedSettings.value(QStringLiteral("refreshIntervalMs")).toInt(), 2500);
    QCOMPARE(savedSettings.value(QStringLiteral("defaultProcessScope")).toInt(), 1);
    QVERIFY(!savedSettings.value(QStringLiteral("notificationsEnabled")).toBool());
    QVERIFY(savedSettings.value(QStringLiteral("closeToTray")).toBool());

    QVariantMap settingsBeforeCancel;
    for (const QString& key : savedSettings.allKeys()) {
        settingsBeforeCancel.insert(key, savedSettings.value(key));
    }
    bool settingsCancelled = false;
    QTimer::singleShot(0, &window, [&settingsCancelled]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        auto* refreshInterval = dialog->findChild<QSpinBox*>(QStringLiteral("refreshIntervalSetting"));
        auto* defaultScope = dialog->findChild<QComboBox*>(QStringLiteral("defaultProcessScopeSetting"));
        auto* notifications = dialog->findChild<QCheckBox*>(QStringLiteral("notificationsSetting"));
        auto* closeToTray = dialog->findChild<QCheckBox*>(QStringLiteral("closeToTraySetting"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        if (refreshInterval == nullptr || defaultScope == nullptr || notifications == nullptr
            || closeToTray == nullptr || buttons == nullptr || buttons->button(QDialogButtonBox::Cancel) == nullptr) {
            dialog->reject();
            return;
        }
        refreshInterval->setValue(10000);
        defaultScope->setCurrentIndex(0);
        notifications->setChecked(true);
        closeToTray->setChecked(false);
        settingsCancelled = true;
        buttons->button(QDialogButtonBox::Cancel)->click();
    });
    modalTimeout.start();
    settingsButton->click();
    modalTimeout.stop();
    QVERIFY(settingsCancelled);
    QCOMPARE(window.refreshIntervalMs_, 2500);
    QCOMPARE(window.refreshTimer_->interval(), 2500);
    QCOMPARE(window.defaultProcessScope_, 1);
    QVERIFY(!window.notificationsEnabled_);
    QVERIFY(window.closeToTray_);
    savedSettings.sync();
    QCOMPARE(savedSettings.status(), QSettings::NoError);
    QVariantMap settingsAfterCancel;
    for (const QString& key : savedSettings.allKeys()) {
        settingsAfterCancel.insert(key, savedSettings.value(key));
    }
    QCOMPARE(settingsAfterCancel, settingsBeforeCancel);
    {
        memonitor::MainWindow restoredWindow(nullptr, false);
        QVERIFY(restoredWindow.findChildren<QComboBox*>().isEmpty());
        QCOMPARE(restoredWindow.defaultProcessScope_, 1);
        QCOMPARE(restoredWindow.refreshIntervalMs_, 2500);
        QCOMPARE(restoredWindow.refreshTimer_->interval(), 2500);
        QVERIFY(restoredWindow.closeToTray_);
    }

    QLabel* status = window.findChild<QLabel*>(QStringLiteral("statusLabel"));
    QVERIFY(status != nullptr);
    QElapsedTimer refreshTimeout;
    refreshTimeout.start();
    while ((!status->text().contains(QStringLiteral("更新于")) || memoryProgress->value() == 0
            || processTree->topLevelItemCount() == 0)
           && refreshTimeout.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    QVERIFY(status->text().contains(QStringLiteral("更新于")));
    QVERIFY(memoryProgress->value() > 0);
    QVERIFY(processTree->topLevelItemCount() > 0);

    QLabel* processSummary = window.findChild<QLabel*>(QStringLiteral("processSummary"));
    QVERIFY(processSummary != nullptr);
    processFilter->setText(QString::number(QCoreApplication::applicationPid()));
    QVERIFY(processSummary->text().startsWith(QStringLiteral("匹配")));
    processFilter->clear();

    window.resize(900, 700);
    QCoreApplication::processEvents();
    QVERIFY(memoryProgress->isHidden());
    QVERIFY(mainSplitter->sizes().at(0) < mainSplitter->sizes().at(1));

    window.resize(1200, 760);
    QCoreApplication::processEvents();
    QVERIFY(memoryProgress->isHidden());
    QVERIFY(mainSplitter->sizes().at(0) < mainSplitter->sizes().at(1));
    QVERIFY(mainSplitter->sizes().at(0) <= 340);
}

void GuiSmokeTest::warningSettingsFitSmallWindows_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("largeFont");
    QTest::newRow("light-default-font") << false << false;
    QTest::newRow("dark-default-font") << true << false;
    QTest::newRow("light-large-font") << false << true;
    QTest::newRow("dark-large-font") << true << true;
}

void GuiSmokeTest::warningSettingsFitSmallWindows()
{
    QFETCH(bool, dark);
    QFETCH(bool, largeFont);
    const QFont savedFont = qApp->font();
    const QPalette savedPalette = qApp->palette();
    const auto restoreAppearance = qScopeGuard([savedFont, savedPalette]() {
        qApp->setFont(savedFont);
        qApp->setPalette(savedPalette);
    });
    if (largeFont) {
        QFont font = savedFont;
        font.setPointSize(18);
        qApp->setFont(font);
    }
    QPalette palette = savedPalette;
    const QColor text = dark ? QColor(239, 240, 241) : QColor(35, 38, 41);
    palette.setColor(QPalette::Window, dark ? QColor(35, 38, 41) : QColor(239, 240, 241));
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::Button, palette.color(QPalette::Window));
    palette.setColor(QPalette::Base, dark ? QColor(27, 30, 32) : QColor(252, 252, 252));
    palette.setColor(QPalette::PlaceholderText, dark ? QColor(161, 169, 177) : QColor(98, 104, 110));
    qApp->setPalette(palette);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    bool inspected = false;
    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    QTimer::singleShot(0, &window, [&inspected, dark, largeFont]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog != nullptr);
        const auto closeDialog = qScopeGuard([dialog]() { dialog->reject(); });
        dialog->resize(380, 420);
        QCoreApplication::processEvents();
        auto* scroll = dialog->findChild<QScrollArea*>(QStringLiteral("settingsScroll"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(scroll != nullptr && buttons != nullptr);
        auto* refreshInterval = dialog->findChild<QSpinBox*>(QStringLiteral("refreshIntervalSetting"));
        auto* processScope = dialog->findChild<QComboBox*>(QStringLiteral("defaultProcessScopeSetting"));
        QVERIFY(refreshInterval != nullptr && processScope != nullptr);
        for (const auto* spinBox : dialog->findChildren<QSpinBox*>()) {
            QCOMPARE(spinBox->focusPolicy(), Qt::StrongFocus);
        }
        for (const auto* comboBox : dialog->findChildren<QComboBox*>()) {
            QCOMPARE(comboBox->focusPolicy(), Qt::StrongFocus);
        }
        const auto sendWheel = [](QWidget* control) {
            QWidget* window = control->window();
            const QPointF position(control->mapTo(window, control->rect().center()));
            QTest::wheelEvent(window->windowHandle(), position, QPoint(0, -120));
        };
        dialog->activateWindow();
        auto* cancelButton = buttons->button(QDialogButtonBox::Cancel);
        QVERIFY(cancelButton != nullptr);
        scroll->verticalScrollBar()->setValue(0);
        cancelButton->setFocus();
        QCoreApplication::processEvents();
        QVERIFY(!refreshInterval->hasFocus());
        const int previousInterval = refreshInterval->value();
        const int previousScroll = scroll->verticalScrollBar()->value();
        sendWheel(refreshInterval);
        QCOMPARE(refreshInterval->value(), previousInterval);
        QVERIFY(scroll->verticalScrollBar()->value() > previousScroll);
        scroll->ensureWidgetVisible(processScope);
        cancelButton->setFocus();
        QCoreApplication::processEvents();
        const int previousScope = processScope->currentIndex();
        sendWheel(processScope);
        QCOMPARE(processScope->currentIndex(), previousScope);
        scroll->ensureWidgetVisible(refreshInterval);
        refreshInterval->setFocus();
        QCoreApplication::processEvents();
        QVERIFY(refreshInterval->hasFocus());
        sendWheel(refreshInterval);
        QCOMPARE(refreshInterval->value(), previousInterval - refreshInterval->singleStep());
        refreshInterval->setValue(previousInterval);
        QTest::keyClick(refreshInterval, Qt::Key_Down);
        QCOMPARE(refreshInterval->value(), previousInterval - refreshInterval->singleStep());
        refreshInterval->setValue(previousInterval);
        scroll->ensureWidgetVisible(processScope);
        processScope->setFocus();
        QCoreApplication::processEvents();
        QVERIFY(processScope->hasFocus());
        sendWheel(processScope);
        QCOMPARE(processScope->currentIndex(), previousScope + 1);
        processScope->setCurrentIndex(previousScope);
        QTest::keyClick(processScope, Qt::Key_Down);
        QCOMPARE(processScope->currentIndex(), previousScope + 1);
        processScope->setCurrentIndex(previousScope);
        cancelButton->setFocus();
        scroll->verticalScrollBar()->setValue(0);
        QCoreApplication::processEvents();
        const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
        if (!screenshotRoot.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshotRoot));
            const QString filename = QStringLiteral("settings-%1-%2.png")
                .arg(dark ? QStringLiteral("dark") : QStringLiteral("light"),
                     largeFont ? QStringLiteral("large-font") : QStringLiteral("default-font"));
            QVERIFY(dialog->grab().save(QDir(screenshotRoot).filePath(filename)));
        }
        QCOMPARE(dialog->size(), QSize(380, 420));
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        auto* protection = dialog->findChild<QCheckBox*>(QStringLiteral("abnormalProcessTerminationSetting"));
        QVERIFY(protection != nullptr);
        QCOMPARE(protection->accessibleName(), QStringLiteral("自动结束当前用户的异常内存进程"));
        scroll->ensureWidgetVisible(protection);
        QCoreApplication::processEvents();
        QVERIFY(protection->width() >= protection->minimumSizeHint().width());
        const QRect protectionBounds(protection->mapTo(scroll->viewport(), QPoint()), protection->size());
        QVERIFY(scroll->viewport()->rect().contains(protectionBounds));
        if (protection->isEnabled()) {
            const bool wasChecked = protection->isChecked();
            protection->setFocus();
            QTest::keyClick(protection, Qt::Key_Space);
            QCOMPARE(protection->isChecked(), !wasChecked);
            QTest::keyClick(protection, Qt::Key_Space);
            QCOMPARE(protection->isChecked(), wasChecked);
        }
        auto* availability = dialog->findChild<QLabel*>(QStringLiteral("abnormalProtectionAvailability"));
        auto* explanation = dialog->findChild<QLabel*>(QStringLiteral("abnormalProtectionExplanation"));
        QVERIFY(availability != nullptr && explanation != nullptr);
        scroll->ensureWidgetVisible(availability);
        QCoreApplication::processEvents();
        if (!screenshotRoot.isEmpty()) {
            const QString filename = QStringLiteral("settings-protection-%1-%2.png")
                .arg(dark ? QStringLiteral("dark") : QStringLiteral("light"),
                     largeFont ? QStringLiteral("large-font") : QStringLiteral("default-font"));
            QVERIFY(dialog->grab().save(QDir(screenshotRoot).filePath(filename)));
        }
        QCOMPARE(availability->geometry().left(), explanation->geometry().left());
        QCOMPARE(availability->width(), explanation->width());
        auto* form = qobject_cast<QFormLayout*>(availability->parentWidget()->layout());
        QVERIFY(form != nullptr);
        for (auto* label : {availability, explanation}) {
            int row = -1;
            QFormLayout::ItemRole role = QFormLayout::FieldRole;
            form->getWidgetPosition(label, &row, &role);
            QVERIFY(row >= 0);
            QCOMPARE(role, QFormLayout::SpanningRole);
            QVERIFY(label->height() >= label->heightForWidth(label->width()));
            const QRect bounds(label->mapTo(scroll->widget(), QPoint()), label->size());
            QVERIFY(scroll->widget()->rect().contains(bounds));
            scroll->ensureVisible(bounds.center().x(), bounds.top(), 1, 1);
            QCoreApplication::processEvents();
            QVERIFY(scroll->viewport()->rect().contains(label->mapTo(scroll->viewport(), QPoint())));
            scroll->ensureVisible(bounds.center().x(), bounds.bottom(), 1, 1);
            QCoreApplication::processEvents();
            QVERIFY(scroll->viewport()->rect().contains(
                label->mapTo(scroll->viewport(), QPoint(0, label->height() - 1))));
            if (label == explanation && !screenshotRoot.isEmpty()) {
                const QString filename = QStringLiteral("settings-protection-explanation-%1-%2.png")
                    .arg(dark ? QStringLiteral("dark") : QStringLiteral("light"),
                         largeFont ? QStringLiteral("large-font") : QStringLiteral("default-font"));
                QVERIFY(dialog->grab().save(QDir(screenshotRoot).filePath(filename)));
            }
        }
        auto* availableMode = dialog->findChild<QComboBox*>(QStringLiteral("availableMemoryWarningModeSetting"));
        auto* availableMiB = dialog->findChild<QSpinBox*>(QStringLiteral("availableMemoryWarningMiBSetting"));
        QVERIFY(availableMode != nullptr && availableMiB != nullptr);
        availableMode->setCurrentIndex(1);
        availableMiB->setValue(availableMiB->maximum());
        QCoreApplication::processEvents();
        scroll->ensureWidgetVisible(availableMiB->parentWidget());
        QCoreApplication::processEvents();
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        QVERIFY(availableMiB->isVisible());
        QVERIFY(availableMiB->width() >= availableMiB->minimumSizeHint().width());
        const QRect thresholdBounds(availableMiB->parentWidget()->mapTo(scroll->viewport(), QPoint()),
                                    availableMiB->parentWidget()->size());
        QVERIFY(scroll->viewport()->rect().contains(thresholdBounds));
        if (!screenshotRoot.isEmpty()) {
            const QString filename = QStringLiteral("settings-mib-%1-%2.png")
                .arg(dark ? QStringLiteral("dark") : QStringLiteral("light"),
                     largeFont ? QStringLiteral("large-font") : QStringLiteral("default-font"));
            QVERIFY(dialog->grab().save(QDir(screenshotRoot).filePath(filename)));
        }
        for (auto* button : buttons->buttons()) {
            const QRect bounds(button->mapTo(dialog, QPoint()), button->size());
            QVERIFY(dialog->rect().contains(bounds));
            QVERIFY(button->isVisible());
        }
        auto* closeToTray = dialog->findChild<QCheckBox*>(QStringLiteral("closeToTraySetting"));
        QVERIFY(closeToTray != nullptr);
        scroll->ensureWidgetVisible(closeToTray);
        QCoreApplication::processEvents();
        const QRect bounds(closeToTray->mapTo(scroll->viewport(), QPoint()), closeToTray->size());
        QVERIFY(scroll->viewport()->rect().contains(bounds));
        inspected = true;
    });
    modalTimeout.start(3000);
    window.showSettings();
    modalTimeout.stop();
    QVERIFY(inspected);
}

void GuiSmokeTest::windowChromeKeepsControlsAndResizeHandlesInPlace()
{
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    QFont testFont = savedFont;
    testFont.setPointSize(10);
    qApp->setFont(testFont);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    QVERIFY(window.windowFlags().testFlag(Qt::FramelessWindowHint));
    auto* header = window.findChild<QWidget*>(QStringLiteral("windowHeader"));
    QVERIFY(header != nullptr);
    auto* title = window.findChild<QLabel*>(QStringLiteral("windowTitleLabel"));
    QVERIFY(title != nullptr);
    QCOMPARE(title->text(), window.windowTitle());
    QVERIFY(header->isAncestorOf(title));
    auto* minimizeButton = window.findChild<QAbstractButton*>(QStringLiteral("minimizeWindowButton"));
    QVERIFY(minimizeButton != nullptr);
    auto* maximizeButton = window.findChild<QAbstractButton*>(QStringLiteral("maximizeWindowButton"));
    QVERIFY(maximizeButton != nullptr);
    auto* closeButton = window.findChild<QAbstractButton*>(QStringLiteral("closeWindowButton"));
    QVERIFY(closeButton != nullptr);
    auto* settingsButton = window.findChild<QAbstractButton*>(QStringLiteral("settingsButton"));
    QVERIFY(settingsButton != nullptr);
    auto* aboutButton = window.findChild<QAbstractButton*>(QStringLiteral("aboutButton"));
    QVERIFY(aboutButton != nullptr);
    auto* mainSplitter = window.findChild<QSplitter*>(QStringLiteral("mainSplitter"));
    QVERIFY(mainSplitter != nullptr);
    auto* processFilter = window.findChild<QLineEdit*>(QStringLiteral("processFilter"));
    QVERIFY(processFilter != nullptr);
    auto* processTree = window.findChild<QTreeWidget*>(QStringLiteral("processTree"));
    QVERIFY(processTree != nullptr);

    std::array<QWidget*, 8> resizeHandles{};
    for (std::size_t index = 0; index < resizeHandles.size(); ++index) {
        resizeHandles[index] = window.findChild<QWidget*>(QStringLiteral("windowResizeHandle%1").arg(index));
        QVERIFY2(resizeHandles[index] != nullptr,
                 qPrintable(QStringLiteral("Missing windowResizeHandle%1").arg(index)));
    }
    const std::array<QAbstractButton*, 5> headerButtons{
        minimizeButton, maximizeButton, closeButton, settingsButton, aboutButton,
    };
    const std::array<QWidget*, 9> unobscuredWidgets{
        title, minimizeButton, maximizeButton, closeButton, settingsButton, aboutButton,
        mainSplitter, processFilter, processTree->viewport(),
    };
    window.show();
    for (const QSize windowSize : {QSize(900, 700), QSize(1200, 760)}) {
        window.resize(windowSize);
        QCoreApplication::processEvents();
        QCOMPARE(window.size(), windowSize);
        const QRect headerBounds(header->mapTo(&window, QPoint()), header->size());
        const QRect titleBounds(title->mapTo(&window, QPoint()), title->size());
        QVERIFY(window.rect().contains(headerBounds));
        QCOMPARE(headerBounds.top(), 0);
        QCOMPARE(headerBounds.left(), 0);
        QCOMPARE(headerBounds.right(), window.rect().right());
        QCOMPARE(headerBounds.height(), 40);
        QVERIFY(headerBounds.contains(titleBounds));
        QVERIFY(headerBounds.bottom() < mainSplitter->mapTo(&window, QPoint()).y());
        for (QAbstractButton* button : headerButtons) {
            QVERIFY(header->isAncestorOf(button));
            QVERIFY(button->isVisible());
            QVERIFY(button->isEnabled());
            QVERIFY(!button->icon().isNull());
            QVERIFY(!button->icon().pixmap(24, 24).isNull());
            const QRect buttonBounds(button->mapTo(&window, QPoint()), button->size());
            QVERIFY(headerBounds.contains(buttonBounds));
            QVERIFY(buttonBounds.top() <= titleBounds.center().y());
            QVERIFY(buttonBounds.bottom() >= titleBounds.center().y());
        }
        QVERIFY(title->mapTo(&window, title->rect().center()).x()
                < minimizeButton->mapTo(&window, minimizeButton->rect().center()).x());
        QVERIFY(minimizeButton->mapTo(&window, minimizeButton->rect().center()).x()
                < maximizeButton->mapTo(&window, maximizeButton->rect().center()).x());
        QVERIFY(maximizeButton->mapTo(&window, maximizeButton->rect().center()).x()
                < closeButton->mapTo(&window, closeButton->rect().center()).x());

        const QRect minimizeBounds(minimizeButton->mapTo(&window, QPoint()), minimizeButton->size());
        const QRect maximizeBounds(maximizeButton->mapTo(&window, QPoint()), maximizeButton->size());
        const QRect closeBounds(closeButton->mapTo(&window, QPoint()), closeButton->size());
        QCOMPARE(closeBounds.top(), 0);
        QCOMPARE(closeBounds.right(), window.rect().right());
        QCOMPARE(minimizeBounds.size(), QSize(46, 40));
        QCOMPARE(maximizeBounds.size(), minimizeBounds.size());
        QCOMPARE(closeBounds.size(), minimizeBounds.size());
        QCOMPARE(minimizeBounds.top(), closeBounds.top());
        QCOMPARE(maximizeBounds.top(), closeBounds.top());
        QCOMPARE(maximizeBounds.left(), minimizeBounds.right() + 1);
        QCOMPARE(closeBounds.left(), maximizeBounds.right() + 1);

        for (QWidget* handle : resizeHandles) {
            QVERIFY(handle->isVisible());
            const QRect bounds(handle->mapTo(&window, QPoint()), handle->size());
            QVERIFY(!bounds.isEmpty());
            QVERIFY(window.rect().contains(bounds));
            QWidget* hit = window.childAt(bounds.center());
            QVERIFY(hit == handle || handle->isAncestorOf(hit));
        }
        const QRect bounds = window.rect();
        const std::array<QPoint, 8> edgePoints{
            bounds.topLeft(), QPoint(bounds.center().x(), bounds.top()), bounds.topRight(),
            QPoint(bounds.right(), bounds.center().y()), bounds.bottomRight(),
            QPoint(bounds.center().x(), bounds.bottom()), bounds.bottomLeft(),
            QPoint(bounds.left(), bounds.center().y()),
        };
        for (const QPoint& point : edgePoints) {
            QWidget* hit = window.childAt(point);
            QVERIFY(std::any_of(resizeHandles.cbegin(), resizeHandles.cend(), [hit](QWidget* handle) {
                return hit == handle || handle->isAncestorOf(hit);
            }));
        }
        for (QWidget* widget : unobscuredWidgets) {
            QVERIFY(widget->isVisible());
            QWidget* hit = window.childAt(widget->mapTo(&window, widget->rect().center()));
            QVERIFY2(hit == widget || widget->isAncestorOf(hit), qPrintable(widget->objectName()));
        }
    }

    testFont.setPointSize(36);
    qApp->setFont(testFont);
    memonitor::MainWindow largeFontWindow(nullptr, false);
    stopAutomaticRefresh(largeFontWindow);
    largeFontWindow.applySnapshot(syntheticSnapshot(3));
    largeFontWindow.resize(800, 600);
    largeFontWindow.show();
    QCoreApplication::processEvents();
    auto* largeTitle = largeFontWindow.findChild<QLabel*>(QStringLiteral("windowTitleLabel"));
    QVERIFY(largeTitle != nullptr);
    const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
    if (!screenshotRoot.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshotRoot));
        QVERIFY(largeFontWindow.grab().save(QDir(screenshotRoot).filePath(QStringLiteral("header-startup-36pt.png"))));
    }
    const int titleInkHeight = largeTitle->fontMetrics().tightBoundingRect(largeTitle->text()).height();
    QVERIFY2(largeTitle->contentsRect().height() >= titleInkHeight,
             qPrintable(QStringLiteral("Title text needs %1 px, but only %2 px is available at startup.")
                            .arg(titleInkHeight).arg(largeTitle->contentsRect().height())));
    for (const bool applicationFont : {true, false}) {
        for (const int pointSize : {26, 18, 10, 36, 10}) {
            testFont.setPointSize(pointSize);
            if (applicationFont) {
                qApp->setFont(testFont);
            } else {
                largeFontWindow.setFont(testFont);
            }
            QCoreApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
            QCoreApplication::processEvents();
            auto* largeHeader = largeFontWindow.findChild<QWidget*>(QStringLiteral("windowHeader"));
            QVERIFY(largeHeader != nullptr);
            QCOMPARE(largeTitle->font().pointSizeF(), std::max(15.0, pointSize + 5.0));
            QVERIFY(largeTitle->contentsRect().height() >= largeTitle->fontMetrics().height());
            QVERIFY(largeTitle->contentsRect().width() >= largeTitle->fontMetrics().horizontalAdvance(largeTitle->text()));
            QCOMPARE(largeFontWindow.size(), QSize(800, 600));
            if (pointSize == 10) {
                QCOMPARE(largeHeader->height(), 40);
            }
            for (const QString& buttonName : {QStringLiteral("minimizeWindowButton"),
                                             QStringLiteral("maximizeWindowButton"),
                                             QStringLiteral("closeWindowButton")}) {
                auto* button = largeFontWindow.findChild<QAbstractButton*>(buttonName);
                QVERIFY(button != nullptr);
                QCOMPARE(button->mapTo(largeHeader, QPoint()).y(), 0);
                QCOMPARE(button->size(), QSize(46, largeHeader->height()));
                QWidget* hit = largeFontWindow.childAt(button->mapTo(&largeFontWindow, button->rect().center()));
                QVERIFY(hit == button || button->isAncestorOf(hit));
            }
        }
    }
}

void GuiSmokeTest::windowChromeUpdatesMaximizeAndMinimizeState()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto* header = window.findChild<QWidget*>(QStringLiteral("windowHeader"));
    QVERIFY(header != nullptr);
    auto* title = window.findChild<QLabel*>(QStringLiteral("windowTitleLabel"));
    QVERIFY(title != nullptr);
    auto* maximizeButton = window.findChild<QAbstractButton*>(QStringLiteral("maximizeWindowButton"));
    QVERIFY(maximizeButton != nullptr);
    auto* minimizeButton = window.findChild<QAbstractButton*>(QStringLiteral("minimizeWindowButton"));
    QVERIFY(minimizeButton != nullptr);
    std::array<QWidget*, 8> resizeHandles{};
    for (std::size_t index = 0; index < resizeHandles.size(); ++index) {
        resizeHandles[index] = window.findChild<QWidget*>(QStringLiteral("windowResizeHandle%1").arg(index));
        QVERIFY(resizeHandles[index] != nullptr);
    }
    window.show();
    QCoreApplication::processEvents();
    QVERIFY(!window.isMaximized());
    QCOMPARE(maximizeButton->accessibleName(), QStringLiteral("最大化"));
    QCOMPARE(maximizeButton->toolTip(), QStringLiteral("最大化"));
    QCOMPARE(minimizeButton->accessibleName(), QStringLiteral("最小化"));
    QCOMPARE(minimizeButton->toolTip(), QStringLiteral("最小化"));
    const QImage maximizeIcon = maximizeButton->icon().pixmap(24, 24).toImage();
    QVERIFY(!maximizeIcon.isNull());

    QTest::mouseClick(maximizeButton, Qt::LeftButton);
    QVERIFY(QTest::qWaitFor([&]() { return window.isMaximized(); }, 1000));
    QVERIFY(QTest::qWaitFor([&]() {
        return maximizeButton->accessibleName() == QStringLiteral("还原");
    }, 1000));
    QCOMPARE(maximizeButton->accessibleName(), QStringLiteral("还原"));
    QVERIFY(QTest::qWaitFor([&]() {
        return maximizeButton->toolTip() == QStringLiteral("还原");
    }, 1000));
    QCOMPARE(maximizeButton->toolTip(), QStringLiteral("还原"));
    const QImage restoreIcon = maximizeButton->icon().pixmap(24, 24).toImage();
    QVERIFY(!restoreIcon.isNull());
    QVERIFY(restoreIcon != maximizeIcon);
    for (QWidget* handle : resizeHandles) {
        QVERIFY(handle->isHidden());
    }

    QTest::mouseClick(maximizeButton, Qt::LeftButton);
    QVERIFY(QTest::qWaitFor([&]() { return !window.isMaximized(); }, 1000));
    QVERIFY(QTest::qWaitFor([&]() {
        return maximizeButton->accessibleName() == QStringLiteral("最大化");
    }, 1000));
    QCOMPARE(maximizeButton->accessibleName(), QStringLiteral("最大化"));
    QVERIFY(QTest::qWaitFor([&]() {
        return maximizeButton->toolTip() == QStringLiteral("最大化");
    }, 1000));
    QCOMPARE(maximizeButton->toolTip(), QStringLiteral("最大化"));
    QCOMPARE(maximizeButton->icon().pixmap(24, 24).toImage(), maximizeIcon);
    for (QWidget* handle : resizeHandles) {
        QVERIFY(handle->isVisible());
    }

    QPoint headerPoint(-1, -1);
    for (int horizontal = 1; horizontal < header->width(); ++horizontal) {
        const QPoint candidate(horizontal, header->height() / 2);
        if (header->childAt(candidate) == nullptr
            && window.childAt(header->mapTo(&window, candidate)) == header) {
            headerPoint = candidate;
            break;
        }
    }
    QVERIFY(header->rect().contains(headerPoint));
    QCOMPARE(window.childAt(header->mapTo(&window, headerPoint)), header);
    for (QWidget* target : {header, static_cast<QWidget*>(title)}) {
        const QPoint point = target == header ? headerPoint : title->rect().center();
        QTest::mouseDClick(target, Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseRelease(target, Qt::LeftButton, Qt::NoModifier, point);
        QVERIFY(QTest::qWaitFor([&]() { return window.isMaximized(); }, 1000));
        QVERIFY(QTest::qWaitFor([&]() {
            return maximizeButton->accessibleName() == QStringLiteral("还原");
        }, 1000));
        QCOMPARE(maximizeButton->accessibleName(), QStringLiteral("还原"));
        QVERIFY(QTest::qWaitFor([&]() {
            return maximizeButton->toolTip() == QStringLiteral("还原");
        }, 1000));
        QCOMPARE(maximizeButton->toolTip(), QStringLiteral("还原"));
        QCOMPARE(maximizeButton->icon().pixmap(24, 24).toImage(), restoreIcon);
        for (QWidget* handle : resizeHandles) {
            QVERIFY(handle->isHidden());
        }

        QTest::mouseDClick(target, Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseRelease(target, Qt::LeftButton, Qt::NoModifier, point);
        QVERIFY(QTest::qWaitFor([&]() { return !window.isMaximized(); }, 1000));
        QVERIFY(QTest::qWaitFor([&]() {
            return maximizeButton->accessibleName() == QStringLiteral("最大化");
        }, 1000));
        QCOMPARE(maximizeButton->accessibleName(), QStringLiteral("最大化"));
        QVERIFY(QTest::qWaitFor([&]() {
            return maximizeButton->toolTip() == QStringLiteral("最大化");
        }, 1000));
        QCOMPARE(maximizeButton->toolTip(), QStringLiteral("最大化"));
        QCOMPARE(maximizeButton->icon().pixmap(24, 24).toImage(), maximizeIcon);
        for (QWidget* handle : resizeHandles) {
            QVERIFY(handle->isVisible());
        }
    }

    QTest::mouseClick(minimizeButton, Qt::LeftButton);
    QVERIFY(QTest::qWaitFor([&]() { return window.isMinimized(); }, 1000));
    for (QWidget* handle : resizeHandles) {
        QVERIFY(handle->isHidden());
    }
    window.showNormal();
    QVERIFY(QTest::qWaitFor([&]() {
        return window.isVisible() && !window.isMinimized() && !window.isMaximized();
    }, 1000));
    QCOMPARE(maximizeButton->accessibleName(), QStringLiteral("最大化"));
    QCOMPARE(maximizeButton->toolTip(), QStringLiteral("最大化"));
    QCOMPARE(maximizeButton->icon().pixmap(24, 24).toImage(), maximizeIcon);
    for (QWidget* handle : resizeHandles) {
        QVERIFY(handle->isVisible());
    }
}

void GuiSmokeTest::windowCloseButtonHidesToTray()
{
    const bool quitOnLastWindowClosed = qApp->quitOnLastWindowClosed();
    const auto restoreQuitPolicy = qScopeGuard([quitOnLastWindowClosed]() {
        qApp->setQuitOnLastWindowClosed(quitOnLastWindowClosed);
    });
    qApp->setQuitOnLastWindowClosed(false);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.closeToTray_ = true;
    if (window.trayIcon_ == nullptr) {
        window.setupTrayIcon();
    }
    auto* samplingAction = window.trayIcon_->contextMenu()->findChild<QAction*>(QStringLiteral("toggleSamplingTrayAction"));
    QVERIFY(samplingAction != nullptr);
    QCOMPARE(samplingAction->text(), QStringLiteral("暂停采样"));
    const auto saveTrayMenuScreenshot = [&window](const QString& state) {
        const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
        if (screenshotRoot.isEmpty()) {
            return true;
        }
        if (!QDir().mkpath(screenshotRoot)) {
            return false;
        }
        auto* menu = window.trayIcon_->contextMenu();
        menu->ensurePolished();
        menu->adjustSize();
        return menu->grab().save(QDir(screenshotRoot).filePath(QStringLiteral("tray-menu-%1.png").arg(state)));
    };
    QVERIFY(saveTrayMenuScreenshot(QStringLiteral("running")));
    auto* closeButton = window.findChild<QAbstractButton*>(QStringLiteral("closeWindowButton"));
    QVERIFY(closeButton != nullptr);
    QCOMPARE(closeButton->accessibleName(), QStringLiteral("关闭"));
    QCOMPARE(closeButton->toolTip(), QStringLiteral("关闭"));
    window.show();
    QCoreApplication::processEvents();
    QVERIFY(window.isVisible());
    QSignalSpy lastWindowClosedSpy(qApp, &QGuiApplication::lastWindowClosed);
    QVERIFY(lastWindowClosedSpy.isValid());
    QTest::mouseClick(closeButton, Qt::LeftButton);
    QVERIFY(QTest::qWaitFor([&]() { return !window.isVisible(); }, 1000));
    QCOMPARE(lastWindowClosedSpy.count(), 0);
    for (const auto reason : {QSystemTrayIcon::Context, QSystemTrayIcon::MiddleClick, QSystemTrayIcon::Unknown}) {
        window.trayIcon_->activated(reason);
        QCoreApplication::processEvents();
        QVERIFY(!window.isVisible());
    }
    samplingAction->trigger();
    QVERIFY(window.samplingPaused_);
    QVERIFY(window.pauseButton_->isChecked());
    QVERIFY(!window.refreshTimer_->isActive());
    QVERIFY(!window.isVisible());
    QCOMPARE(samplingAction->text(), QStringLiteral("继续采样"));
    QVERIFY(samplingAction->toolTip().contains(QStringLiteral("重新建立增长基线")));
    QVERIFY(saveTrayMenuScreenshot(QStringLiteral("paused")));
    window.trayIcon_->activated(QSystemTrayIcon::Trigger);
    QVERIFY(QTest::qWaitFor([&]() { return window.isVisible(); }, 1000));
    QVERIFY(!window.isMaximized());
    QVERIFY(!window.isMinimized());
    QVERIFY(window.samplingPaused_);
    QVERIFY(!window.refreshTimer_->isActive());
    window.trayIcon_->activated(QSystemTrayIcon::DoubleClick);
    QCoreApplication::processEvents();
    QVERIFY(window.isVisible());

    window.showMaximized();
    QVERIFY(QTest::qWaitFor([&]() { return window.isMaximized(); }, 1000));
    QTest::mouseClick(closeButton, Qt::LeftButton);
    QVERIFY(QTest::qWaitFor([&]() { return !window.isVisible(); }, 1000));
    window.trayIcon_->activated(QSystemTrayIcon::DoubleClick);
    QVERIFY(QTest::qWaitFor([&]() { return window.isVisible() && window.isMaximized(); }, 1000));
    QVERIFY(!window.isMinimized());

    window.showMinimized();
    QVERIFY(QTest::qWaitFor([&]() { return window.isMinimized(); }, 1000));
    window.trayIcon_->activated(QSystemTrayIcon::Trigger);
    QVERIFY(QTest::qWaitFor([&]() {
        return window.isVisible() && window.isMaximized() && !window.isMinimized();
    }, 1000));
    QTest::mouseClick(closeButton, Qt::LeftButton);
    QVERIFY(QTest::qWaitFor([&]() { return !window.isVisible(); }, 1000));
    const auto trayActions = window.trayIcon_->contextMenu()->actions();
    const auto showAction = std::find_if(trayActions.cbegin(), trayActions.cend(), [](QAction* action) {
        return action->text() == QStringLiteral("显示窗口");
    });
    QVERIFY(showAction != trayActions.cend());
    (*showAction)->trigger();
    QVERIFY(QTest::qWaitFor([&]() { return window.isVisible() && window.isMaximized(); }, 1000));
    QVERIFY(!window.isMinimized());
    QVERIFY(window.samplingPaused_);
    QCOMPARE(lastWindowClosedSpy.count(), 0);

    QTest::mouseClick(closeButton, Qt::LeftButton);
    QVERIFY(QTest::qWaitFor([&]() { return !window.isVisible(); }, 1000));
    samplingAction->trigger();
    QVERIFY(!window.samplingPaused_);
    QVERIFY(!window.pauseButton_->isChecked());
    QVERIFY(window.refreshTimer_->isActive());
    QVERIFY(window.refreshInFlight_);
    QVERIFY(!window.isVisible());
    QCOMPARE(samplingAction->text(), QStringLiteral("暂停采样"));
    QVERIFY(samplingAction->toolTip().contains(QStringLiteral("自动保护")));
    stopAutomaticRefresh(window);
    window.pauseButton_->click();
    QVERIFY(window.samplingPaused_);
    QCOMPARE(samplingAction->text(), QStringLiteral("继续采样"));
    window.pauseButton_->click();
    QVERIFY(!window.samplingPaused_);
    QCOMPARE(samplingAction->text(), QStringLiteral("暂停采样"));
    stopAutomaticRefresh(window);
    QCOMPARE(lastWindowClosedSpy.count(), 0);
}

void GuiSmokeTest::memoryRingsKeepPhysicalAndZramScalesSeparate()
{
    memonitor::MemoryPieChart chart;
    chart.resize(320, 300);
    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
    QCOMPARE(chart.availableBytes_, 2 * kGiB);
    QCOMPARE(chart.usedBytes_, 6 * kGiB);
    QCOMPARE(chart.regularBytes_, 5 * kGiB);
    QCOMPARE(chart.availableBytes_ + chart.regularBytes_ + chart.zramRamBytes_, 8 * kGiB);
    QCOMPARE(chart.captionText(), QStringLiteral("外圈 RAM · 内圈 zram 逻辑使用率"));
    const QString physicalTooltip = chart.tooltipFor(memonitor::MemoryPieChart::Segment::None);
    QVERIFY(physicalTooltip.contains(QStringLiteral("75.0%")));
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("75.0%")));
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("6.00 GiB")));
    QVERIFY(!physicalTooltip.contains(QStringLiteral("组合已用")));
    const QString zramTooltip = chart.tooltipFor(memonitor::MemoryPieChart::Segment::ZramLogical);
    QVERIFY(zramTooltip.contains(QStringLiteral("6.00 GiB / 8.00 GiB")));
    QVERIFY(zramTooltip.contains(QStringLiteral("75.0%")));
    const QPointF logicalHoverPoint = chart.chartRect().center()
        + QPointF(0.63 * chart.chartRect().width() / 2.0, 0.0);
    QMouseEvent logicalHover(QEvent::MouseMove, logicalHoverPoint,
                             chart.mapToGlobal(logicalHoverPoint.toPoint()), Qt::NoButton,
                             Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &logicalHover);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::ZramLogical);
    QCOMPARE(chart.accessibleDescription(), zramTooltip);

    const QPointF emptyGapPoint = chart.chartRect().center() + QPointF(0.73 * chart.chartRect().width() / 2.0,
                                                                       0.73 * chart.chartRect().height() / 2.0);
    QMouseEvent emptyGapHover(QEvent::MouseMove, emptyGapPoint,
                              chart.mapToGlobal(emptyGapPoint.toPoint()), Qt::NoButton,
                              Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &emptyGapHover);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
    QCOMPARE(chart.accessibleDescription(), physicalTooltip);

    const QPointF physicalHoverPoint = chart.chartRect().center()
        + QPointF(0.9 * chart.chartRect().width() / 2.0, 0.0);
    QMouseEvent physicalHover(QEvent::MouseMove, physicalHoverPoint,
                              chart.mapToGlobal(physicalHoverPoint.toPoint()), Qt::NoButton,
                              Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &physicalHover);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("估算可用内存")));

    QEvent chartLeave(QEvent::Leave);
    QApplication::sendEvent(&chart, &chartLeave);
    QCOMPARE(chart.accessibleDescription(), physicalTooltip);

    QMouseEvent hiddenChartHover(QEvent::MouseMove, physicalHoverPoint,
                                 chart.mapToGlobal(physicalHoverPoint.toPoint()), Qt::NoButton,
                                 Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &hiddenChartHover);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);
    QHideEvent hideEvent;
    chart.hideEvent(&hideEvent);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
    QVERIFY(!chart.pointerInside_);
    QCOMPARE(chart.accessibleDescription(), physicalTooltip);

    const QRectF bounds = chart.chartRect();
    QVERIFY(bounds.width() <= 210.0);
    QVERIFY(QRectF(chart.rect()).contains(bounds));
    const QPointF center = bounds.center();
    const qreal radius = bounds.width() / 2.0;
    const auto pointAt = [center, radius](double degrees, double fraction) {
        const double angle = degrees * 3.14159265358979323846 / 180.0;
        return center + QPointF(std::cos(angle) * radius * fraction,
                                std::sin(angle) * radius * fraction);
    };
    QCOMPARE(chart.segmentAt(pointAt(45.0, 0.9)), memonitor::MemoryPieChart::Segment::Available);
    QCOMPARE(chart.segmentAt(pointAt(180.0, 0.9)), memonitor::MemoryPieChart::Segment::Regular);
    QCOMPARE(chart.segmentAt(pointAt(340.0, 0.9)), memonitor::MemoryPieChart::Segment::Zram);
    QCOMPARE(chart.segmentAt(pointAt(45.0, 0.63)), memonitor::MemoryPieChart::Segment::ZramLogical);
    QCOMPARE(chart.segmentAt(pointAt(200.0, 0.63)), memonitor::MemoryPieChart::Segment::None);
    QCOMPARE(chart.segmentAt(pointAt(45.0, 0.73)), memonitor::MemoryPieChart::Segment::None);
    QCOMPARE(chart.segmentAt(center), memonitor::MemoryPieChart::Segment::None);
    QVERIFY(!chart.grab().isNull());

    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
    QApplication::sendEvent(&chart, &logicalHover);
    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 4 * kGiB, 8 * kGiB);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::ZramLogical);
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("50.0%")));
    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 4 * kGiB, 0);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
    QVERIFY(!chart.accessibleDescription().contains(QStringLiteral("zram 逻辑数据（内圈）")));

    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 0, 8 * kGiB);
    QCOMPARE(chart.segmentAt(pointAt(45.0, 0.63)), memonitor::MemoryPieChart::Segment::None);
    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 8 * kGiB, 8 * kGiB);
    QCOMPARE(chart.segmentAt(pointAt(200.0, 0.63)), memonitor::MemoryPieChart::Segment::ZramLogical);

    // Changing compressed data must not change the physical percentage.
    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 7 * kGiB, 8 * kGiB);
    QCOMPARE(chart.usedBytes_, 6 * kGiB);
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("87.5%")));
    QVERIFY(chart.tooltipFor(memonitor::MemoryPieChart::Segment::ZramLogical)
                .contains(QStringLiteral("87.5%")));
    QVERIFY(chart.tooltipFor(memonitor::MemoryPieChart::Segment::None)
                .contains(QStringLiteral("物理已用 6.00 GiB / 8.00 GiB（75.0%）")));

    chart.setMemory(8 * kGiB, 7 * kGiB, 2 * kGiB, 3 * kGiB, 8 * kGiB);
    QVERIFY(chart.zramValueClamped_);
    QCOMPARE(chart.zramRamBytes_, kGiB);
    QCOMPARE(chart.zramReportedBytes_, 2 * kGiB);
    QVERIFY(chart.tooltipFor(memonitor::MemoryPieChart::Segment::ZramLogical)
                .contains(QStringLiteral("实际 RAM 为 2.00 GiB")));
    QVERIFY(chart.tooltipFor(memonitor::MemoryPieChart::Segment::Zram)
                .contains(QStringLiteral("设备采样实际值 2.00 GiB")));
    QCOMPARE(chart.regularBytes_, std::uint64_t(0));
    QCOMPARE(chart.availableBytes_ + chart.regularBytes_ + chart.zramRamBytes_, 8 * kGiB);

    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 9 * kGiB, 8 * kGiB);
    QCOMPARE(chart.legendAmountText(3), QStringLiteral("9.00 GiB · 112.5% · 图形封顶"));
    QVERIFY(chart.tooltipFor(memonitor::MemoryPieChart::Segment::ZramLogical)
                .contains(QStringLiteral("112.5% · 图形封顶")));
    QVERIFY(chart.tooltipFor(memonitor::MemoryPieChart::Segment::None)
                .contains(QStringLiteral("112.5% · 图形封顶")));

    chart.setMemory(8 * kGiB, 8 * kGiB, 0, 0, 0);
    QCOMPARE(chart.captionText(), QStringLiteral("外圈 RAM · zram 容量未启用或不可读"));
    QCOMPARE(chart.legendAmountText(3), QStringLiteral("0 B · 容量不可用"));
    QCOMPARE(chart.segmentAt(pointAt(45.0, 0.63)), memonitor::MemoryPieChart::Segment::None);
    chart.setMemory(0, 0, 0, 0, 0);
    QVERIFY(!chart.hasSnapshot_);
    QCOMPARE(chart.captionText(), QStringLiteral("物理内存统计不可读"));
    QVERIFY(!chart.grab().isNull());

    memonitor::MemoryPieChart enlargedChart;
    QFont enlargedFont = enlargedChart.font();
    enlargedFont.setPointSize(24);
    enlargedChart.setFont(enlargedFont);
    QVERIFY(enlargedChart.hasHeightForWidth());
    enlargedChart.setMemory(16 * kGiB, 0, 0, 0, 0);
    enlargedChart.resize(enlargedChart.minimumSizeHint());
    const QRectF enlargedCaption(0.0, enlargedChart.legendRect().bottom() + enlargedChart.kCaptionSpacing,
                                 enlargedChart.width(), enlargedChart.captionHeight() - enlargedChart.kCaptionSpacing);
    const QRect wrappedCaption = QFontMetrics(enlargedChart.legendFont()).boundingRect(
        QRect(0, 0, enlargedChart.width(), 10000), Qt::TextWordWrap,
        enlargedChart.captionDisplayText(enlargedChart.width()));
    QVERIFY(wrappedCaption.height() <= enlargedCaption.height());
    QVERIFY(enlargedChart.chartRect().top() >= 0.0);
    QVERIFY(enlargedChart.legendRect().bottom() < enlargedCaption.top());
    QVERIFY(enlargedCaption.bottom() <= enlargedChart.height());
    const auto centerText = enlargedChart.centerTextLayout();
    const QRectF centerTextBounds = enlargedChart.centerRect().adjusted(2.0, 2.0, -2.0, -2.0);
    QCOMPARE(centerText.value, QStringLiteral("100.0%"));
    QVERIFY(centerTextBounds.contains(centerText.valueRect));
    QVERIFY(centerTextBounds.contains(centerText.labelRect));
    QVERIFY(QFontMetrics(centerText.valueFont).horizontalAdvance(centerText.value) <= centerTextBounds.width());
    QVERIFY(QFontMetrics(centerText.labelFont).horizontalAdvance(QStringLiteral("物理已用"))
            <= centerTextBounds.width());
}

void GuiSmokeTest::memoryPieHoverTracksPointerAfterLayoutChange()
{
    memonitor::MemoryPieChart chart;
    chart.resize(320, 300);
    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
    chart.show();
    QCoreApplication::processEvents();
    chart.clearFocus();
    QVERIFY(!chart.hasFocus());
    const QPoint originalPosition = chart.pos();
    const QPoint offset(qRound(chart.chartRect().width() * 0.40),
                        qRound(chart.chartRect().height() * 0.12));
    const QPointF hoverPoint = chart.chartRect().center() + offset;
    QMouseEvent hoverEvent(QEvent::MouseMove, hoverPoint,
                           chart.mapToGlobal(hoverPoint.toPoint()), Qt::NoButton,
                           Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &hoverEvent);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);

    const auto resizeChart = [&chart](int width) {
        const QSize previousSize = chart.size();
        chart.resize(width, chart.height());
        QResizeEvent resizeEvent(chart.size(), previousSize);
        QApplication::sendEvent(&chart, &resizeEvent);
    };
    resizeChart(960);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
    QCOMPARE(chart.accessibleDescription(), chart.tooltipFor(memonitor::MemoryPieChart::Segment::None));
    resizeChart(320);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);

    chart.move(originalPosition + offset);
    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
    QCOMPARE(chart.accessibleDescription(), chart.tooltipFor(memonitor::MemoryPieChart::Segment::None));

    chart.move(originalPosition);
    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);
    QKeyEvent keyboardEvent(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier);
    chart.keyPressEvent(&keyboardEvent);
    QVERIFY(chart.keyboardSelection_);
    resizeChart(960);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);
    QVERIFY(chart.keyboardSelection_);
    resizeChart(320);
    chart.move(originalPosition + offset);
    QFocusEvent focusOutEvent(QEvent::FocusOut);
    chart.focusOutEvent(&focusOutEvent);
    QVERIFY(!chart.keyboardSelection_);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);

    QScrollArea scroll;
    scroll.resize(360, 420);
    auto* content = new QWidget;
    content->setFixedSize(320, 800);
    auto* scrollingChart = new memonitor::MemoryPieChart(content);
    scrollingChart->resize(320, 360);
    scrollingChart->setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
    scroll.setWidget(content);
    scroll.show();
    QCoreApplication::processEvents();
    scrollingChart->clearFocus();
    const QPointF scrollingPointer = scrollingChart->chartRect().center()
        + QPointF(scrollingChart->chartRect().width() * 0.49, 0.0);
    const QPoint globalPointer = scrollingChart->mapToGlobal(scrollingPointer.toPoint());
    QMouseEvent scrollingHoverEvent(QEvent::MouseMove, scrollingPointer, globalPointer,
                                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(scrollingChart, &scrollingHoverEvent);
    QCOMPARE(scrollingChart->hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);

    scroll.verticalScrollBar()->setValue(40);
    QCoreApplication::processEvents();
    QCOMPARE(scrollingChart->hoveredSegmentAt(scrollingChart->mapFromGlobal(globalPointer)),
             memonitor::MemoryPieChart::Segment::None);
    QCOMPARE(scrollingChart->hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
}

void GuiSmokeTest::memoryPieHoverTracksPointerAfterFontChange()
{
    memonitor::MemoryPieChart chart;
    QFont originalFont = chart.font();
    originalFont.setPointSize(10);
    chart.setFont(originalFont);
    const QSize chartSize(640, 760);
    chart.resize(chartSize);
    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
    const QPointF hoverPoint = chart.chartRect().center()
        + QPointF(chart.chartRect().width() * 0.49, 0.0);
    QMouseEvent hoverEvent(QEvent::MouseMove, hoverPoint,
                           chart.mapToGlobal(hoverPoint.toPoint()), Qt::NoButton,
                           Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &hoverEvent);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);

    QFont enlargedFont = originalFont;
    enlargedFont.setPointSize(26);
    chart.setFont(enlargedFont);
    QCOMPARE(chart.size(), chartSize);
    const auto resizedSegment = chart.hoveredSegmentAt(chart.mapFromGlobal(chart.pointerGlobalPosition_));
    QVERIFY(resizedSegment != memonitor::MemoryPieChart::Segment::Available);
    QCOMPARE(chart.hoveredSegment_, resizedSegment);
    QCOMPARE(chart.accessibleDescription(), chart.tooltipFor(resizedSegment));

    chart.setFont(originalFont);
    QCOMPARE(chart.size(), chartSize);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);
    QKeyEvent homeEvent(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier);
    chart.keyPressEvent(&homeEvent);
    chart.setFont(enlargedFont);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);
    QVERIFY(chart.keyboardSelection_);
}

void GuiSmokeTest::memoryPieChartSupportsKeyboardNavigation()
{
    memonitor::MemoryPieChart chart;
    chart.resize(320, 300);
    QCOMPARE(chart.focusPolicy(), Qt::StrongFocus);
    chart.show();
    chart.setFocus();
    QCoreApplication::processEvents();
    QVERIFY(!chart.accessibleDescription().contains(QStringLiteral("方向键浏览分区")));
    QTest::keyClick(&chart, Qt::Key_Right);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);

    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("方向键浏览分区")));

    QTest::keyClick(&chart, Qt::Key_Right);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);
    QVERIFY(chart.keyboardSelection_);
    QTest::keyClick(&chart, Qt::Key_Right);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Regular);
    QTest::keyClick(&chart, Qt::Key_End);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::ZramLogical);
    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 4 * kGiB, 0);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::ZramLogical);
    QVERIFY(chart.keyboardSelection_);
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("未启用或容量不可读")));
    QTest::keyClick(&chart, Qt::Key_Left);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Zram);
    QTest::keyClick(&chart, Qt::Key_Home);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);
    QTest::keyClick(&chart, Qt::Key_Up);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);
    QVERIFY(chart.accessibleDescription().contains(QStringLiteral("使用方向键浏览分区")));
    for (const auto key : {Qt::Key_Home, Qt::Key_Up, Qt::Key_End, Qt::Key_Down}) {
        QTest::keyClick(&chart, key);
        const auto selectedSegment = chart.hoveredSegment_;
        const QString description = chart.tooltipFor(selectedSegment);
        QTest::keyClick(&chart, key);
        QVERIFY(QToolTip::isVisible());
        QTest::qWait(500);
        QVERIFY2(QToolTip::isVisible(), "Repeating a navigation key must keep the tooltip visible.");
        QCOMPARE(QToolTip::text(), description);
        QCOMPARE(chart.hoveredSegment_, selectedSegment);
        QVERIFY(chart.keyboardSelection_);
        QVERIFY(chart.hasFocus());
    }
    const QImage focused = chart.grab().toImage();
    QVERIFY(!focused.isNull());

    chart.clearFocus();
    QCoreApplication::processEvents();
    QVERIFY(!chart.keyboardSelection_);
    QVERIFY(!chart.accessibleDescription().contains(QStringLiteral("方向键浏览分区")));

    chart.hide();
    QCoreApplication::processEvents();
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
    QVERIFY(!chart.keyboardSelection_);
    chart.show();
    chart.setFocus();
    QCoreApplication::processEvents();
    QTest::keyClick(&chart, Qt::Key_Right);
    QVERIFY(chart.keyboardSelection_);
    chart.setMemory(0, 0, 0, 0, 0);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
    QVERIFY(!chart.keyboardSelection_);
    QTest::keyClick(&chart, Qt::Key_Right);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
    QVERIFY(!chart.keyboardSelection_);

    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
    QTest::keyClick(&chart, Qt::Key_Left);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);

    const auto tooltipGeometry = []() {
        for (const QWidget* widget : QApplication::topLevelWidgets()) {
            if (widget->objectName() == QStringLiteral("qtooltip_label") && widget->isVisible()) {
                return widget->geometry();
            }
        }
        return QRect();
    };
    QVERIFY(!tooltipGeometry().isEmpty());
    const QPoint keyboardTooltipPosition = tooltipGeometry().topLeft();
    const QPointF pointerPosition = chart.legendItemRect(0).center();
    QMouseEvent hoverEvent(QEvent::MouseMove, pointerPosition,
                           chart.mapToGlobal(pointerPosition.toPoint()), Qt::NoButton,
                           Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&chart, &hoverEvent);
    QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::Available);
    QVERIFY(!chart.keyboardSelection_);
    QVERIFY(!tooltipGeometry().isEmpty());
    QVERIFY2(tooltipGeometry().topLeft() != keyboardTooltipPosition,
             "Switching to the same legend item must move the keyboard tooltip to the pointer.");
    const QPoint mouseTooltipPosition = tooltipGeometry().topLeft();
    QTest::keyClick(&chart, Qt::Key_Home);
    QVERIFY(chart.keyboardSelection_);
    QVERIFY(!tooltipGeometry().isEmpty());
    QVERIFY2(tooltipGeometry().topLeft() != mouseTooltipPosition,
             "Keyboard browsing must restore its anchor even when the description is unchanged.");
    chart.setMemory(8 * kGiB, 3 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
    QCOMPARE(QToolTip::text(), chart.tooltipFor(memonitor::MemoryPieChart::Segment::Available));
    const QPoint refreshedKeyboardPosition = tooltipGeometry().topLeft();
    QApplication::sendEvent(&chart, &hoverEvent);
    QVERIFY(!chart.keyboardSelection_);
    QVERIFY(!tooltipGeometry().isEmpty());
    QVERIFY(tooltipGeometry().topLeft() != refreshedKeyboardPosition);
    const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
    if (!screenshotRoot.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshotRoot));
        QVERIFY(chart.grab().save(QDir(screenshotRoot).filePath(QStringLiteral("pie-after-keyboard-hover.png"))));
    }
    QTest::keyClick(&chart, Qt::Key_Home);
    chart.hide();
    QVERIFY(QTest::qWaitFor([]() { return !QToolTip::isVisible(); }, 1000));
}

void GuiSmokeTest::chartKeyboardTooltipsRespectGeometry_data()
{
    QTest::addColumn<bool>("history");
    QTest::newRow("pie") << false;
    QTest::newRow("history") << true;
}

void GuiSmokeTest::chartKeyboardTooltipsRespectGeometry()
{
    QFETCH(bool, history);
    QScrollArea scroll;
    scroll.resize(720, 500);
    auto* content = new QWidget;
    content->setFixedSize(660, 1100);
    auto* pie = history ? nullptr : new memonitor::MemoryPieChart(content);
    auto* trend = history ? new memonitor::MemoryHistoryChart(content) : nullptr;
    QWidget* chart = history ? static_cast<QWidget*>(trend) : static_cast<QWidget*>(pie);
    chart->setGeometry(10, 10, 640, 420);
    auto snapshot = syntheticSnapshot(0);
    const auto sample = [&]() {
        snapshot.memoryUsedBytes += kMiB;
        if (trend != nullptr) {
            trend->appendSnapshot(snapshot, 1500);
        } else {
            pie->setMemory(snapshot.memoryTotalBytes, snapshot.memoryTotalBytes - snapshot.memoryUsedBytes,
                           kGiB, 6 * kGiB, 8 * kGiB);
        }
    };
    sample();
    const auto anchor = [&]() {
        return trend != nullptr ? QPoint(chart->width() / 2, static_cast<int>(trend->plotRect().center().y()))
                                : pie->chartRect().center().toPoint();
    };
    const auto selected = [&]() {
        return trend != nullptr ? trend->keyboardSelection_ : pie->keyboardSelection_;
    };
    const auto selection = [&]() {
        return trend != nullptr ? trend->hoveredSample_ : static_cast<qsizetype>(pie->hoveredSegment_);
    };
    scroll.setWidget(content);
    scroll.show();
    scroll.activateWindow();
    const QPoint originalCursor = QCursor::pos();
    const auto restoreCursor = qScopeGuard([originalCursor]() { QCursor::setPos(originalCursor); });
    QCursor::setPos(scroll.mapToGlobal(QPoint(scroll.width() + 40, scroll.height() + 40)));
    chart->setFocus();
    QVERIFY(QTest::qWaitFor([chart]() { return chart->hasFocus(); }, 1000));
    QEvent leaveEvent(QEvent::Leave);
    QApplication::sendEvent(chart, &leaveEvent);
    const Qt::Key navigationKey = history ? Qt::Key_End : Qt::Key_Home;
    QTest::keyClick(chart, navigationKey);
    QVERIFY(QToolTip::isVisible());
    QVERIFY(selected());
    const qsizetype originalSelection = selection();
    const auto tooltipGeometry = []() {
        for (const QWidget* widget : QApplication::topLevelWidgets()) {
            if (widget->objectName() == QStringLiteral("qtooltip_label") && widget->isVisible()) {
                return widget->geometry();
            }
        }
        return QRect();
    };
    const QPoint originalTooltipPosition = tooltipGeometry().topLeft();
    scroll.verticalScrollBar()->setValue(20);
    QCoreApplication::processEvents();
    QTest::keyClick(chart, navigationKey);
    QVERIFY(QToolTip::isVisible());
    QVERIFY2(tooltipGeometry().topLeft() != originalTooltipPosition,
             "Immediate keyboard navigation after scrolling must use the chart's new tooltip anchor.");
    QTest::qWait(500);
    QVERIFY2(QToolTip::isVisible(), "A pending geometry dismissal must not close a new keyboard request.");
    QVERIFY(chart->hasFocus());
    QCOMPARE(selection(), originalSelection);
    const QPoint originalAnchor = chart->mapToGlobal(anchor());

    scroll.verticalScrollBar()->setValue(40);
    QCoreApplication::processEvents();
    QVERIFY(chart->mapToGlobal(anchor()) != originalAnchor);
    QVERIFY(chart->visibleRegion().contains(anchor()));
    QVERIFY(chart->hasFocus());
    QVERIFY(selected());
    QCOMPARE(selection(), originalSelection);
    QVERIFY2(QTest::qWaitFor([]() { return !QToolTip::isVisible(); }, 1000),
             "Moving the chart through its scroll ancestor must dismiss its old keyboard tooltip.");
    sample();
    QTest::qWait(350);
    QVERIFY2(!QToolTip::isVisible(), "Sampling must not restore a keyboard tooltip dismissed by scrolling.");
    QTest::keyClick(chart, navigationKey);
    QVERIFY(QToolTip::isVisible());

    scroll.verticalScrollBar()->setValue(scroll.verticalScrollBar()->maximum());
    QCoreApplication::processEvents();
    QVERIFY(!chart->visibleRegion().contains(anchor()));
    QVERIFY(chart->hasFocus());
    QVERIFY(selected());
    QCOMPARE(selection(), originalSelection);
    QVERIFY(QTest::qWaitFor([]() { return !QToolTip::isVisible(); }, 1000));
    sample();
    QTest::qWait(350);
    QVERIFY(!QToolTip::isVisible());
    QTest::keyClick(chart, navigationKey);
    QTest::qWait(350);
    QVERIFY2(!QToolTip::isVisible(), "A clipped chart must not place a keyboard tooltip outside its viewport.");
    QVERIFY(selected());
    QCOMPARE(selection(), originalSelection);

    scroll.verticalScrollBar()->setValue(0);
    QCoreApplication::processEvents();
    sample();
    QTest::qWait(350);
    QVERIFY(!QToolTip::isVisible());
    QTest::keyClick(chart, navigationKey);
    QVERIFY(QToolTip::isVisible());
    scroll.move(scroll.pos() + QPoint(20, 20));
    QCoreApplication::processEvents();
    QVERIFY(chart->hasFocus());
    QVERIFY(selected());
    QVERIFY(QTest::qWaitFor([]() { return !QToolTip::isVisible(); }, 1000));
    sample();
    QTest::qWait(350);
    QVERIFY(!QToolTip::isVisible());
    QTest::keyClick(chart, navigationKey);
    QVERIFY(QToolTip::isVisible());
    scroll.resize(720, 100);
    QCoreApplication::processEvents();
    QVERIFY(!chart->visibleRegion().contains(anchor()));
    QVERIFY(chart->hasFocus());
    QVERIFY(selected());
    QCOMPARE(selection(), originalSelection);
    QVERIFY(QTest::qWaitFor([]() { return !QToolTip::isVisible(); }, 1000));
    sample();
    QTest::qWait(350);
    QVERIFY(!QToolTip::isVisible());
}

void GuiSmokeTest::memoryPieLegendIgnoresMissingSamples()
{
    memonitor::MemoryPieChart chart;
    chart.resize(320, 400);
    QCOMPARE(chart.captionText(), QStringLiteral("等待有效的物理内存采样"));
    QCOMPARE(chart.toolTip(), chart.captionText());
    QCOMPARE(chart.accessibleDescription(), chart.captionText());
    const std::array segments{
        memonitor::MemoryPieChart::Segment::Available,
        memonitor::MemoryPieChart::Segment::Regular,
        memonitor::MemoryPieChart::Segment::Zram,
        memonitor::MemoryPieChart::Segment::ZramLogical,
    };
    for (int row = 0; row < static_cast<int>(segments.size()); ++row) {
        chart.setMemory(0, 0, 0, 0, 0);
        const QPointF hoverPoint = chart.legendItemRect(row).center();
        QMouseEvent hoverEvent(QEvent::MouseMove, hoverPoint,
                               chart.mapToGlobal(hoverPoint.toPoint()), Qt::NoButton,
                               Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&chart, &hoverEvent);
        QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
        QVERIFY(chart.pointerInside_);
        QCOMPARE(chart.captionText(), QStringLiteral("物理内存统计不可读"));
        QCOMPARE(chart.toolTip(), chart.captionText());
        QCOMPARE(chart.accessibleDescription(), chart.captionText());

        chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
        QCOMPARE(chart.hoveredSegment_, segments.at(static_cast<std::size_t>(row)));
        QKeyEvent homeEvent(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier);
        chart.keyPressEvent(&homeEvent);
        QVERIFY(chart.keyboardSelection_);

        chart.setMemory(0, 0, 0, 0, 0);
        QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
        QVERIFY(!chart.keyboardSelection_);
        QCOMPARE(chart.captionText(), QStringLiteral("物理内存统计不可读"));
        QCOMPARE(chart.accessibleDescription(), chart.captionText());
        QApplication::sendEvent(&chart, &hoverEvent);
        QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
        chart.keyPressEvent(&homeEvent);
        QCOMPARE(chart.hoveredSegment_, memonitor::MemoryPieChart::Segment::None);
        QVERIFY(!chart.keyboardSelection_);

        chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
        QCOMPARE(chart.hoveredSegment_, segments.at(static_cast<std::size_t>(row)));
        QVERIFY(!chart.keyboardSelection_);
    }
}

void GuiSmokeTest::memoryPieLegendAdaptsToLargeFonts_data()
{
    QTest::addColumn<bool>("applicationFont");
    QTest::newRow("chart-font") << false;
    QTest::newRow("application-font") << true;
}

void GuiSmokeTest::memoryPieOverviewModeKeepsDetailsAccessible()
{
    memonitor::MemoryPieChart chart;
    chart.setMemory(16 * kGiB, 12 * kGiB, kGiB, 8 * kGiB, 32 * kGiB);
    chart.setOverviewMode(true);
    chart.resize(312, chart.heightForWidth(312));
    chart.show();
    QCoreApplication::processEvents();
    QSignalSpy detailsRequested(&chart, &memonitor::MemoryPieChart::detailsRequested);
    for (const int budget : {196, 226, 196}) {
        const int previousBudget = chart.availableHeight_;
        const int measuredHeight = chart.heightForWidth(312, budget);
        QCOMPARE(chart.availableHeight_, previousBudget);
        chart.setAvailableHeight(budget);
        QCOMPARE(chart.heightForWidth(312), measuredHeight);
        chart.resize(312, chart.heightForWidth(312));
        QCoreApplication::processEvents();
        QVERIFY(chart.chartRect().width() >= 180.0);
        QVERIFY(chart.chartRect().width() <= 210.0);
        QCOMPARE(chart.chartRect().center().x(), chart.width() / 2.0);
        QVERIFY(chart.legendRect().isEmpty());
        QVERIFY(chart.chartRect().top() >= 8.0);
        QVERIFY(chart.height() - chart.chartRect().bottom() >= 8.0);
        for (int item = 0; item < 4; ++item) {
            QVERIFY(chart.legendItemRect(item).isEmpty());
        }
        QCOMPARE(chart.hoveredSegmentAt(QPointF(4, chart.height() / 2.0)),
                 memonitor::MemoryPieChart::Segment::None);
    }
    const QString details = chart.detailsText();
    for (const QString& reading : {QStringLiteral("估算可用内存\n12.0 GiB"),
                                  QStringLiteral("其他已用内存\n3.00 GiB"),
                                  QStringLiteral("zram 实际 RAM\n1.00 GiB"),
                                  QStringLiteral("8.00 GiB / 32.0 GiB")}) {
        QVERIFY2(details.contains(reading), qPrintable(reading));
    }
    chart.setFocus();
    for (int item = 0; item < 4; ++item) {
        QTest::keyClick(&chart, Qt::Key_Right);
        QCOMPARE(static_cast<int>(chart.hoveredSegment_), item + 1);
    }
    QTest::mouseClick(&chart, Qt::LeftButton, Qt::NoModifier, chart.chartRect().center().toPoint());
    QTest::keyClick(&chart, Qt::Key_Return);
    QTest::keyClick(&chart, Qt::Key_Space);
    QCOMPARE(detailsRequested.count(), 3);

    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    snapshot.memoryFreeBytes = kGiB;
    snapshot.memoryFreeReadable = true;
    snapshot.memoryPressureReadable = true;
    snapshot.memoryPressureFullAvg10 = 3.5;
    snapshot.tmpPathUsage.filesystemMountPoint = QStringLiteral("/tmp");
    snapshot.tmpPathUsage.totalBytes = 100 * kMiB;
    snapshot.tmpPathUsage.usedBytes = 25 * kMiB;
    snapshot.tmpPathUsage.availableBytes = 75 * kMiB;
    snapshot.tmpPathUsage.tmpfs = true;
    snapshot.tmpPathUsage.readable = true;
    window.applySnapshot(snapshot);
    window.show();
    QCoreApplication::processEvents();
    bool detailsOpened = false;
    QString dialogText;
    QTimer::singleShot(0, &window, [&]() {
        if (auto* dialog = window.findChild<QDialog*>(QStringLiteral("overviewDetailsDialog")); dialog != nullptr) {
            detailsOpened = true;
            if (const auto* text = dialog->findChild<QPlainTextEdit*>(QStringLiteral("overviewDetailsText")); text != nullptr) {
                dialogText = text->toPlainText();
            }
            dialog->reject();
        }
    });
    QTest::keyClick(window.memoryChart_, Qt::Key_Return);
    QVERIFY(detailsOpened);
    for (const QString& reading : {QStringLiteral("空闲 1.00 GiB"), QStringLiteral("剩余 75.0 MiB"),
                                  QStringLiteral("交换已用 8.00 GiB / 32.0 GiB"), QStringLiteral("交换区剩余 24.0 GiB"),
                                  QStringLiteral("完全阻塞 3.5%")}) {
        QVERIFY2(dialogText.contains(reading), qPrintable(reading));
    }
    QVERIFY(!dialogText.contains(QStringLiteral("<qt>")));
}

void GuiSmokeTest::overviewDetailsKeepLongReadingsReadable()
{
    const QString savedClipboard = QApplication::clipboard()->text();
    const auto restoreClipboard = qScopeGuard([&savedClipboard]() {
        QApplication::clipboard()->setText(savedClipboard);
    });
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    memonitor::MemoryDiskUsage disk;
    disk.mountPoint = QStringLiteral("/run/") + QString(200, QLatin1Char('x')) + QStringLiteral("/<literal>&");
    disk.tmpfs = true;
    disk.readable = true;
    disk.totalBytes = 100 * kMiB;
    disk.usedBytes = 25 * kMiB;
    disk.availableBytes = 75 * kMiB;
    snapshot.memoryDisks = {disk};
    window.applySnapshot(snapshot);
    const QString originalDetails = window.overviewDetails_;
    window.show();
    bool inspected = false;
    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    QTimer::singleShot(0, &window, [&]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog != nullptr);
        const auto closeDialog = qScopeGuard([dialog]() { dialog->reject(); });
        auto* text = dialog->findChild<QPlainTextEdit*>(QStringLiteral("overviewDetailsText"));
        auto* copy = dialog->findChild<QPushButton*>(QStringLiteral("copyOverviewDetailsButton"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(text != nullptr && copy != nullptr && buttons != nullptr);
        auto* close = buttons->button(QDialogButtonBox::Close);
        QVERIFY(close != nullptr);
        QCOMPARE(text->toPlainText(), originalDetails);
        QVERIFY(text->toPlainText().contains(disk.mountPoint));
        QVERIFY(text->isReadOnly());
        QCOMPARE(text->accessibleName(), dialog->windowTitle());
        const bool detailReceivedInitialFocus = QTest::qWaitFor([text]() { return text->hasFocus(); }, 1000);
        QVERIFY(detailReceivedInitialFocus);
        for (const int pointSize : {10, 18, 26, 10}) {
            dialog->resize(420, 300);
            QFont font = text->font();
            font.setPointSize(pointSize);
            text->setFont(font);
            QCoreApplication::processEvents();
            QCOMPARE(dialog->size(), QSize(420, 300));
            QCOMPARE(text->horizontalScrollBar()->maximum(), 0);
            QVERIFY(text->verticalScrollBar()->maximum() > 0);
            for (QTextBlock block = text->document()->begin(); block.isValid(); block = block.next()) {
                const QTextLayout* blockLayout = block.layout();
                QVERIFY(blockLayout != nullptr);
                for (int lineIndex = 0; lineIndex < blockLayout->lineCount(); ++lineIndex) {
                    const QTextLine line = blockLayout->lineAt(lineIndex);
                    QVERIFY2(line.naturalTextWidth() <= line.width() + 1,
                             "Every visual line, including unbroken paths, must fit the detail viewport.");
                }
            }
            for (const auto* button : {copy, close}) {
                QVERIFY(button->isVisible());
                QVERIFY(dialog->rect().contains(QRect(button->mapTo(dialog, QPoint()), button->size())));
            }
            text->setFocus();
            const bool detailRetainedFocus = QTest::qWaitFor([text]() { return text->hasFocus(); }, 1000);
            QVERIFY(detailRetainedFocus);
            text->verticalScrollBar()->setValue(text->verticalScrollBar()->maximum());
            QCOMPARE(text->verticalScrollBar()->value(), text->verticalScrollBar()->maximum());
            text->verticalScrollBar()->setValue(text->verticalScrollBar()->minimum());
            const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
            if (!screenshotRoot.isEmpty()) {
                QVERIFY(QDir().mkpath(screenshotRoot));
                QVERIFY(dialog->grab().save(QDir(screenshotRoot).filePath(
                    QStringLiteral("overview-long-details-%1pt.png").arg(pointSize))));
            }
        }
        QTest::keyClick(text, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(text, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QApplication::clipboard()->text(), originalDetails);
        QTest::keyClicks(text, QStringLiteral("cannot edit"));
        QCOMPARE(text->toPlainText(), originalDetails);
        snapshot.memoryDisks.clear();
        snapshot.memoryAvailableBytes = 8 * kGiB;
        snapshot.memoryUsedBytes = 8 * kGiB;
        window.applySnapshot(snapshot);
        QVERIFY(window.overviewDetails_ != originalDetails);
        QApplication::clipboard()->setText(QStringLiteral("before copy"));
        copy->click();
        QCOMPARE(QApplication::clipboard()->text(), originalDetails);
        QVERIFY(dialog->isVisible());
        QTest::keyClick(text, Qt::Key_Escape);
        QVERIFY(!dialog->isVisible());
        inspected = true;
    });
    modalTimeout.start(3000);
    QTest::keyClick(window.memoryChart_, Qt::Key_Return);
    modalTimeout.stop();
    QVERIFY(inspected);
}

void GuiSmokeTest::memoryPieCompactLayoutKeepsFullReadings()
{
    memonitor::MemoryPieChart chart;
    chart.show();
    for (const int pointSize : {10, 11, 12, 18, 26, 10}) {
        QFont font = chart.font();
        font.setPointSize(pointSize);
        chart.setFont(font);
        for (const int chartWidth : {298, 312}) {
            for (const int state : {0, 1, 2, 3, 4, 5}) {
                if (state == 1) {
                    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB, false);
                } else if (state == 2) {
                    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 0);
                } else if (state == 3) {
                    chart.setMemory(8 * kGiB, 7 * kGiB, 2 * kGiB, 9 * kGiB, 8 * kGiB);
                } else if (state == 4) {
                    chart.setMemory(0, 0, 0, 0, 0);
                } else if (state == 5) {
                    chart.setMemory(16 * kGiB, 12 * kGiB, 0, 0, 0);
                } else {
                    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
                }
                for (const int heightBudget : {200, 1200, 200}) {
                    chart.setAvailableHeight(heightBudget);
                    chart.resize(chartWidth, chart.heightForWidth(chartWidth));
                    QCoreApplication::processEvents();
                    const auto layout = chart.chartLayout(chart.width(), chart.height());
                    const QString context = QStringLiteral("%1pt, %2px, budget %3px, state %4")
                                                .arg(pointSize).arg(chartWidth).arg(heightBudget).arg(state);
                    QVERIFY2(QRectF(chart.rect()).contains(layout.ring), qPrintable(context));
                    QVERIFY2(layout.ring.width() >= 144.0 && layout.ring.width() <= 210.0, qPrintable(context));
                    QVERIFY2(!layout.ring.intersects(layout.legend.bounds), qPrintable(context));
                    QVERIFY2(QRectF(chart.rect()).contains(layout.legend.caption), qPrintable(context));
                    QVERIFY2(layout.legend.caption.top() >= std::max(layout.ring.bottom(), layout.legend.bounds.bottom()),
                             qPrintable(context));
                    QFont nameFont = chart.legendFont();
                    nameFont.setWeight(QFont::DemiBold);
                    const QFontMetrics nameMetrics(nameFont);
                    const QFontMetrics amountMetrics(chart.legendFont());
                    for (int row = 0; row < 4; ++row) {
                        const auto itemIndex = static_cast<std::size_t>(row);
                        const QRectF item = chart.legendItemRect(row);
                        QVERIFY2(QRectF(chart.rect()).contains(item), qPrintable(context));
                        QVERIFY2(item.contains(layout.legend.names[itemIndex]), qPrintable(context));
                        QVERIFY2(item.contains(layout.legend.amounts[itemIndex]), qPrintable(context));
                        const QRect textBounds(0, 0, static_cast<int>(item.width() - 13.0), 10000);
                        const QRect nameBounds = nameMetrics.boundingRect(textBounds, Qt::TextWordWrap,
                                                                          chart.legendNameText(row));
                        const QRect amountBounds = amountMetrics.boundingRect(textBounds, Qt::TextWordWrap,
                                                                              chart.legendAmountText(row));
                        QVERIFY2(nameBounds.width() <= textBounds.width(), qPrintable(context));
                        QVERIFY2(amountBounds.width() <= textBounds.width(), qPrintable(context));
                        QVERIFY2(nameBounds.height() <= layout.legend.names[itemIndex].height(), qPrintable(context));
                        QVERIFY2(amountBounds.height() <= layout.legend.amounts[itemIndex].height(), qPrintable(context));
                        QCOMPARE(chart.hoveredSegmentAt(item.center()), state == 4
                            ? memonitor::MemoryPieChart::Segment::None
                            : static_cast<memonitor::MemoryPieChart::Segment>(row + 1));
                        for (int previous = 0; previous < row; ++previous) {
                            QVERIFY2(!item.intersects(chart.legendItemRect(previous)), qPrintable(context));
                        }
                    }
                    if (heightBudget == 1200) {
                        QCOMPARE(layout.ring.width(), 210.0);
                        QVERIFY2(layout.legend.bounds.top() > layout.ring.bottom(), qPrintable(context));
                    } else if (pointSize <= 12 && state == 5) {
                        QVERIFY2(layout.legend.bounds.left() > layout.ring.right(), qPrintable(context));
                        QVERIFY2(chart.height() <= heightBudget,
                                 qPrintable(QStringLiteral("%1: actual %2x%3, needed %4, minimum %5, ring %6, legend %7, caption %8")
                                                .arg(context).arg(chart.width()).arg(chart.height())
                                                .arg(chart.heightForWidth(chartWidth)).arg(chart.minimumHeight())
                                                .arg(layout.ring.width()).arg(layout.legend.bounds.height())
                                                .arg(layout.legend.caption.height())));
                    }
                }
            }
        }
    }
}

void GuiSmokeTest::memoryPieLegendAdaptsToLargeFonts()
{
    QFETCH(bool, applicationFont);
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    memonitor::MemoryPieChart chart;
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.resize(800, 600);
    window.show();
    chart.show();
    for (const int fontSize : {10, 26, 10}) {
        QFont currentFont = savedFont;
        currentFont.setPointSize(fontSize);
        if (applicationFont) {
            qApp->setFont(currentFont);
        } else {
            chart.setFont(currentFont);
        }
        for (const int chartWidth : {280, 320, 640}) {
            for (const int state : {0, 1, 2, 3, 4}) {
                if (state == 1) {
                    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB, false);
                } else if (state == 2) {
                    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 0);
                } else if (state == 3) {
                    chart.setMemory(8 * kGiB, 7 * kGiB, 2 * kGiB, 9 * kGiB, 8 * kGiB);
                } else if (state == 4) {
                    chart.setMemory(0, 0, 0, 0, 0);
                } else {
                    chart.setMemory(8 * kGiB, 2 * kGiB, kGiB, 6 * kGiB, 8 * kGiB);
                }
                chart.resize(chartWidth, chart.heightForWidth(chartWidth));
                QCoreApplication::processEvents();
                const QString context = QStringLiteral("%1pt, %2px, state %3")
                                            .arg(fontSize).arg(chartWidth).arg(state);
                QFont nameFont = chart.legendFont();
                nameFont.setWeight(QFont::DemiBold);
                const QFontMetrics nameMetrics(nameFont);
                const QFontMetrics amountMetrics(chart.legendFont());
                const QStringList names{
                    QStringLiteral("估算可用"), state == 1 ? QStringLiteral("物理已用") : QStringLiteral("其他已用"),
                    QStringLiteral("zram 实际"), QStringLiteral("zram 逻辑")};
                for (int row = 0; row < 4; ++row) {
                    const QRectF item = chart.legendItemRect(row);
                    const auto expectedSegment = state == 4 ? memonitor::MemoryPieChart::Segment::None
                        : static_cast<memonitor::MemoryPieChart::Segment>(row + 1);
                    QCOMPARE(chart.hoveredSegmentAt(item.center()), expectedSegment);
                    const QRect textBounds(0, 0, static_cast<int>(item.width() - 13.0), 10000);
                    const QRect nameBounds = nameMetrics.boundingRect(textBounds, Qt::TextWordWrap, names.at(row));
                    const QRect amountBounds = amountMetrics.boundingRect(textBounds, Qt::TextWordWrap,
                                                                         chart.legendAmountText(row));
                    QVERIFY2(nameBounds.width() <= textBounds.width(), qPrintable(context));
                    QVERIFY2(amountBounds.width() <= textBounds.width(), qPrintable(context));
                    QVERIFY2(nameBounds.height() + 2 + amountBounds.height() <= item.height(), qPrintable(context));
                    QVERIFY2(QRectF(chart.rect()).contains(item), qPrintable(context));
                    for (int previous = 0; previous < row; ++previous) {
                        QVERIFY2(!item.intersects(chart.legendItemRect(previous)), qPrintable(context));
                    }
                }
                const QString displayedCaption = chart.captionDisplayText(chartWidth);
                const QString caption = chart.captionText();
                if (caption.contains(QStringLiteral(" · "))
                    && amountMetrics.horizontalAdvance(caption) > chartWidth) {
                    QString expectedCaption = caption;
                    expectedCaption.replace(QStringLiteral(" · "), QStringLiteral("\n"));
                    QCOMPARE(displayedCaption, expectedCaption);
                } else {
                    QCOMPARE(displayedCaption, caption);
                }
                QString originalCaption = displayedCaption;
                originalCaption.replace(QLatin1Char('\n'), QStringLiteral(" · "));
                QCOMPARE(originalCaption, caption);
                const QRect captionBounds = amountMetrics.boundingRect(QRect(0, 0, chartWidth, 10000),
                                                                         Qt::TextWordWrap, displayedCaption);
                QVERIFY2(captionBounds.height() <= chart.captionHeight() - chart.kCaptionSpacing, qPrintable(context));
                QVERIFY2(chart.legendRect().bottom() + chart.captionHeight() <= chart.height(), qPrintable(context));
                if (state == 0) {
                    const bool twoColumns = chart.legendItemRect(0).top() == chart.legendItemRect(1).top();
                    QCOMPARE(twoColumns, fontSize == 10 || chartWidth == 640);
                }
                const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
                if (applicationFont && chartWidth == 320 && state <= 1 && !screenshotRoot.isEmpty()) {
                    QVERIFY(QDir().mkpath(screenshotRoot));
                    QVERIFY(chart.grab().save(QDir(screenshotRoot).filePath(
                        QStringLiteral("memory-legend-%1pt-state%2.png").arg(fontSize).arg(state))));
                }
            }
        }
        if (!applicationFont) {
            window.memoryChart_->setFont(currentFont);
        }
        auto snapshot = syntheticSnapshot(0);
        snapshot.tmpPathUsage.mountPoint = QStringLiteral("/tmp");
        snapshot.tmpPathUsage.filesystemMountPoint = QStringLiteral("/tmp");
        snapshot.tmpPathUsage.totalBytes = 100 * kMiB;
        snapshot.tmpPathUsage.usedBytes = 25 * kMiB;
        snapshot.tmpPathUsage.availableBytes = 75 * kMiB;
        snapshot.tmpPathUsage.tmpfs = true;
        snapshot.tmpPathUsage.readable = true;
        window.applySnapshot(snapshot);
        QCoreApplication::processEvents();
        auto* scroll = window.findChild<QScrollArea*>(QStringLiteral("overviewScroll"));
        QVERIFY(scroll != nullptr);
        QVERIFY(waitForStableOverview(scroll, [scroll]() {
            return scroll->widget()->width() <= scroll->viewport()->width();
        }));
        const auto* embeddedChart = window.memoryChart_;
        QVERIFY2(embeddedChart->height() >= embeddedChart->heightForWidth(embeddedChart->width()),
                 qPrintable(QStringLiteral("%1pt chart: %2px tall, %3px needed")
                                .arg(fontSize).arg(embeddedChart->height())
                                .arg(embeddedChart->heightForWidth(embeddedChart->width()))));
        QVERIFY2(scroll->widget()->width() <= scroll->viewport()->width(),
                 "The overview should fit the sidebar at large fonts.");
        QCOMPARE(embeddedChart->minimumHeight(), embeddedChart->heightForWidth(embeddedChart->width()));
        for (const QLabel* label : scroll->widget()->findChildren<QLabel*>()) {
            if (!label->isVisible() || label->text().isEmpty()) {
                continue;
            }
            if (label->wordWrap()) {
                QVERIFY2(label->height() >= label->heightForWidth(label->width()), qPrintable(label->text()));
            } else {
                QVERIFY2(label->contentsRect().width() >= label->fontMetrics().horizontalAdvance(label->text()),
                         qPrintable(label->text()));
                QVERIFY2(label->height() >= label->sizeHint().height(), qPrintable(label->text()));
            }
        }
        scroll->ensureWidgetVisible(window.memoryDiskValue_);
        QCoreApplication::processEvents();
        const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
        if (applicationFont && !screenshotRoot.isEmpty()) {
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("overview-legend-%1pt.png").arg(fontSize))));
        }
    }
}

void GuiSmokeTest::memoryDiagnosticsDistinguishEstimateSwapAndPressure()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    snapshot.memoryFreeBytes = 512 * 1024 * kKiB;
    snapshot.memoryFreeReadable = true;
    snapshot.swapUsedBytes = snapshot.swapTotalBytes - 128 * 1024 * kKiB;
    snapshot.swapFreeBytes = 128 * 1024 * kKiB;
    snapshot.memoryPressureReadable = true;
    snapshot.memoryPressureSomeAvg10 = 21.5;
    snapshot.memoryPressureFullAvg10 = 8.0;
    snapshot.oomKillCountReadable = true;
    snapshot.oomKillCount = 3;
    memonitor::ZramDevice device;
    device.name = QStringLiteral("zram0");
    device.diskSizeBytes = 32 * kGiB;
    device.diskSizeReadable = true;
    device.originalDataBytes = 31 * kGiB;
    device.memoryUsedBytes = kGiB;
    device.compressedDataBytes = 900 * 1024 * kKiB;
    device.statisticsReadable = true;
    device.ioStatisticsReadable = true;
    device.failedWrites = 4;
    snapshot.zramDevices = {device};
    window.applySnapshot(snapshot);
    QCOMPARE(window.physicalDetail_->text(), QStringLiteral("可用 12.0 GiB"));
    QVERIFY(window.physicalDetail_->toolTip().contains(QStringLiteral("空闲 512 MiB")));
    QCOMPARE(window.swapValue_->text(), QStringLiteral("剩余 128 MiB"));
    QVERIFY(window.swapDetail_->toolTip().contains(QStringLiteral("99.6%")));
    QCOMPARE(window.pressureValue_->text(), QStringLiteral("阻塞 21.5%"));
    QCOMPARE(window.pressureDetail_->text(), QStringLiteral("OOM 3"));
    QVERIFY(window.pressureDetail_->toolTip().contains(QStringLiteral("完全阻塞 8.0%")));
    QVERIFY(window.swapDetail_->toolTip().contains(QStringLiteral("写失败 4 次")));
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("zram RAM 1.00 GiB"));
    QVERIFY(window.swapDetail_->toolTip().startsWith(QStringLiteral("zram RAM 1.00 GiB · 逻辑 31.0 GiB / 32.0 GiB\n")));
    QCOMPARE(window.memoryChart_->zramCapacityBytes_, 32 * kGiB);
    QCOMPARE(window.memoryChart_->usedBytes_, 4 * kGiB);

    window.resize(800, 600);
    window.show();
    QCoreApplication::processEvents();
    QVERIFY(window.memoryChart_->chartRect().width() >= 180.0);
    QVERIFY(window.memoryChart_->chartRect().width() <= 210.0);
    QScrollArea* overviewScroll = window.findChild<QScrollArea*>(QStringLiteral("overviewScroll"));
    QVERIFY(overviewScroll != nullptr);
    overviewScroll->ensureWidgetVisible(window.pressureDetail_);
    QCoreApplication::processEvents();
    const QPoint pressureBottom = window.pressureDetail_->mapTo(overviewScroll->viewport(),
                                                               QPoint(0, window.pressureDetail_->height()));
    QVERIFY(pressureBottom.y() <= overviewScroll->viewport()->height());

    snapshot.memoryFreeReadable = false;
    snapshot.swapInfoComplete = false;
    snapshot.memoryPressureReadable = false;
    snapshot.oomKillCountReadable = false;
    snapshot.zramDevices[0].diskSizeBytes = 0;
    snapshot.zramDevices[0].diskSizeReadable = false;
    snapshot.zramDevices[0].ioStatisticsReadable = false;
    window.applySnapshot(snapshot);
    QVERIFY(window.physicalDetail_->toolTip().contains(QStringLiteral("空闲 不可读")));
    QCOMPARE(window.swapValue_->text(), QStringLiteral("--"));
    QCOMPARE(window.pressureValue_->text(), QStringLiteral("不可读"));
    QCOMPARE(window.pressureDetail_->text(), QStringLiteral("OOM 计数不可读"));
    QCOMPARE(window.memoryChart_->zramCapacityBytes_, std::uint64_t(0));
    QVERIFY(window.swapDetail_->toolTip().contains(QStringLiteral("写失败不可读")));
    QVERIFY(!window.swapDetail_->toolTip().contains(QStringLiteral("写失败 4 次")));

    memonitor::ZramDevice unreadableDevice;
    unreadableDevice.name = QStringLiteral("zram1");
    snapshot.zramDevices.push_back(unreadableDevice);
    window.applySnapshot(snapshot);
    QVERIFY(window.swapDetail_->text().startsWith(QStringLiteral("zram RAM 部分")));
    QVERIFY(!window.memoryChart_->zramStatisticsComplete_);
    QCOMPARE(window.memoryChart_->captionText(), QStringLiteral("zram 统计不完整 · 无法单独分摊"));
    QCOMPARE(window.memoryChart_->zramRamBytes_, std::uint64_t(0));
    QCOMPARE(window.memoryChart_->regularBytes_, snapshot.memoryUsedBytes);
    QVERIFY(window.memoryChart_->accessibleDescription().contains(QStringLiteral("zram 统计不完整")));
    QVERIFY(window.memoryChart_->tooltipFor(memonitor::MemoryPieChart::Segment::Regular)
                .contains(QStringLiteral("包含 zram")));
    QVERIFY(window.memoryChart_->tooltipFor(memonitor::MemoryPieChart::Segment::Zram)
                .contains(QStringLiteral("统计不完整")));

    snapshot.memoryInfoComplete = false;
    snapshot.memoryFreeReadable = true;
    window.applySnapshot(snapshot);
    QVERIFY(window.physicalDetail_->toolTip().contains(QStringLiteral("空闲 512 MiB")));
    QVERIFY(window.physicalDetail_->text().contains(QStringLiteral("估算可用不可读")));
    auto* progressAccessible = QAccessible::queryAccessibleInterface(window.physicalProgress_);
    QVERIFY(progressAccessible != nullptr);
    auto* progressValue = progressAccessible->valueInterface();
    QVERIFY(progressValue != nullptr);
    QVERIFY2(progressValue->currentValue().toInt() < progressValue->minimumValue().toInt(),
             qPrintable(QStringLiteral("Unreadable memory must not expose %1 as a valid usage value")
                            .arg(progressValue->currentValue().toString())));
    QVERIFY(progressAccessible->text(QAccessible::Name).contains(QStringLiteral("不可读")));
    QVERIFY(progressAccessible->text(QAccessible::Description).contains(QStringLiteral("/proc/meminfo")));

    snapshot.memoryInfoComplete = true;
    window.applySnapshot(snapshot);
    QCOMPARE(progressValue->currentValue().toInt(), 250);
    QCOMPARE(progressAccessible->text(QAccessible::Name), QStringLiteral("物理内存使用率"));
    QVERIFY(!progressAccessible->text(QAccessible::Description).contains(QStringLiteral("不可读")));

    snapshot.memoryUsedBytes = 0;
    snapshot.memoryAvailableBytes = snapshot.memoryTotalBytes;
    window.applySnapshot(snapshot);
    QCOMPARE(progressValue->currentValue().toInt(), 0);
    QCOMPARE(progressAccessible->text(QAccessible::Name), QStringLiteral("物理内存使用率"));
}

void GuiSmokeTest::memoryNoticeUsesIndependentMetricsAndClearsUnreadableData()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.show();
    auto snapshot = syntheticSnapshot(0);
    snapshot.memoryTotalBytes = 100 * kMiB;
    snapshot.memoryAvailableBytes = 10 * kMiB;
    snapshot.memoryUsedBytes = snapshot.memoryTotalBytes - snapshot.memoryAvailableBytes;
    snapshot.swapTotalBytes = 100 * kMiB;
    snapshot.swapFreeBytes = 10 * kMiB;
    snapshot.swapUsedBytes = snapshot.swapTotalBytes - snapshot.swapFreeBytes;
    snapshot.memoryPressureReadable = true;
    window.applySnapshot(snapshot);
    QVERIFY(!window.memoryNotice_->isVisible());

    snapshot.memoryAvailableBytes = 9 * kMiB;
    snapshot.memoryUsedBytes = snapshot.memoryTotalBytes - snapshot.memoryAvailableBytes;
    window.applySnapshot(snapshot);
    QVERIFY(window.memoryNotice_->isVisible());
    QVERIFY(window.memoryNoticeDetails_.contains(QStringLiteral("估算可用偏低：9.00 MiB（9.00%）")));
    QVERIFY(!window.memoryNoticeDetails_.contains(QStringLiteral("交换区")));
    QVERIFY(!window.memoryNoticeDetails_.contains(QStringLiteral("阻塞")));
    QCOMPARE(window.memoryNotice_->text(), QStringLiteral("告警 · 1"));
    const QColor warningColor = window.memoryNotice_->palette().color(QPalette::Window);
    snapshot.memoryAvailableBytes = 5 * kMiB;
    window.applySnapshot(snapshot);
    QCOMPARE(window.memoryNotice_->palette().color(QPalette::Window), warningColor);
    snapshot.memoryAvailableBytes -= 1;
    window.applySnapshot(snapshot);
    QVERIFY(window.memoryNotice_->palette().color(QPalette::Window) != warningColor);

    snapshot.memoryAvailableBytes = 40 * kMiB;
    snapshot.memoryUsedBytes = snapshot.memoryTotalBytes - snapshot.memoryAvailableBytes;
    snapshot.swapFreeBytes = 4 * kMiB;
    snapshot.swapUsedBytes = snapshot.swapTotalBytes - snapshot.swapFreeBytes;
    snapshot.oomKillCountReadable = true;
    snapshot.oomKillCount = 8;
    window.applySnapshot(snapshot);
    QVERIFY(window.memoryNoticeDetails_.startsWith(QStringLiteral("交换区余量偏低：4.00 MiB（4.00%）")));
    QVERIFY(!window.memoryNoticeDetails_.contains(QStringLiteral("估算可用")));
    QVERIFY(!window.memoryNoticeDetails_.contains(QStringLiteral("OOM")));

    snapshot.swapFreeBytes = snapshot.swapTotalBytes;
    snapshot.swapUsedBytes = 0;
    snapshot.memoryPressureSomeAvg10 = 9.99;
    window.applySnapshot(snapshot);
    QVERIFY(!window.memoryNotice_->isVisible());
    snapshot.memoryPressureSomeAvg10 = 10.0;
    snapshot.memoryPressureFullAvg10 = 0.5;
    window.applySnapshot(snapshot);
    QCOMPARE(window.memoryNoticeDetails_, QStringLiteral("内存阻塞：部分 10.0%，完全 0.5%"));
    QCOMPARE(window.memoryNotice_->palette().color(QPalette::Window), warningColor);
    snapshot.memoryPressureFullAvg10 = 10.0;
    window.applySnapshot(snapshot);
    QVERIFY(window.memoryNotice_->palette().color(QPalette::Window) != warningColor);

    snapshot.memoryAvailableBytes = kMiB;
    snapshot.swapFreeBytes = 2 * kMiB;
    window.applySnapshot(snapshot);
    const QString sampledNotice = window.memoryNoticeDetails_;
    QVERIFY(sampledNotice.contains(QStringLiteral("估算可用偏低")));
    QVERIFY(sampledNotice.contains(QStringLiteral("交换区余量偏低")));
    QVERIFY(sampledNotice.contains(QStringLiteral("内存阻塞")));
    QCOMPARE(window.memoryNotice_->text(), QStringLiteral("告警 · 3"));
    QCOMPARE(window.memoryNotice_->accessibleDescription(), sampledNotice);
    window.setSamplingPaused(true);
    QCOMPARE(window.memoryNoticeDetails_, sampledNotice);
    bool inspectedNotice = false;
    QTimer modalTimeout;
    modalTimeout.setSingleShot(true);
    connect(&modalTimeout, &QTimer::timeout, &window, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    QTimer::singleShot(0, &window, [&inspectedNotice, &sampledNotice]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog != nullptr);
        const auto closeDialog = qScopeGuard([dialog]() { dialog->reject(); });
        QCOMPARE(dialog->objectName(), QStringLiteral("overviewDetailsDialog"));
        const auto* details = dialog->findChild<QPlainTextEdit*>(QStringLiteral("overviewDetailsText"));
        QVERIFY(details != nullptr);
        QCOMPARE(details->toPlainText(), sampledNotice);
        QVERIFY(details->isReadOnly());
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(buttons != nullptr && buttons->button(QDialogButtonBox::Close) != nullptr);
        QVERIFY(buttons->button(QDialogButtonBox::Close)->isVisible());
        inspectedNotice = true;
    });
    modalTimeout.start(2000);
    window.memoryNotice_->click();
    modalTimeout.stop();
    QVERIFY(inspectedNotice);
    QVERIFY(window.samplingPaused_);
    QVERIFY(!window.abnormalProcessTerminationEnabled_);
    QVERIFY(window.recentProtectionAttempts_.isEmpty());

    snapshot.memoryInfoComplete = false;
    snapshot.swapInfoComplete = false;
    snapshot.memoryPressureReadable = false;
    window.applySnapshot(snapshot);
    QVERIFY(!window.memoryNotice_->isVisible());
    QVERIFY(window.memoryNotice_->text().isEmpty());
    QVERIFY(window.memoryNoticeDetails_.isEmpty());
    QVERIFY(window.memoryNotice_->accessibleDescription().isEmpty());
    snapshot.memoryInfoComplete = true;
    snapshot.memoryTotalBytes = 0;
    snapshot.swapInfoComplete = true;
    snapshot.swapTotalBytes = 0;
    window.applySnapshot(snapshot);
    QVERIFY(!window.memoryNotice_->isVisible());

    auto& disk = snapshot.tmpPathUsage;
    disk.mountPoint = QStringLiteral("/tmp");
    disk.filesystemMountPoint = QStringLiteral("/tmp");
    disk.tmpfs = true;
    disk.readable = true;
    disk.totalBytes = 100 * kMiB;
    disk.usedBytes = 90 * kMiB;
    disk.availableBytes = 10 * kMiB;
    window.applySnapshot(snapshot);
    QVERIFY(!window.memoryNotice_->isVisible());

    disk.usedBytes = 91 * kMiB;
    disk.availableBytes = 9 * kMiB;
    window.applySnapshot(snapshot);
    QVERIFY(window.memoryNotice_->isVisible());
    QCOMPARE(window.memoryNoticeDetails_, QStringLiteral("/tmp 余量偏低：9.00 MiB（9.00%）"));
    QCOMPARE(window.memoryNotice_->accessibleDescription(), window.memoryNoticeDetails_);
    QCOMPARE(window.memoryNotice_->palette().color(QPalette::Window), warningColor);
    QVERIFY(window.memoryNotice_->toolTip().contains(QStringLiteral("/tmp 所在 tmpfs")));

    disk.availableBytes = 5 * kMiB;
    disk.usedBytes = disk.totalBytes - disk.availableBytes;
    window.applySnapshot(snapshot);
    QCOMPARE(window.memoryNotice_->palette().color(QPalette::Window), warningColor);
    --disk.availableBytes;
    ++disk.usedBytes;
    window.applySnapshot(snapshot);
    QVERIFY(window.memoryNotice_->palette().color(QPalette::Window) != warningColor);
    disk.availableBytes = 0;
    disk.usedBytes = disk.totalBytes;
    disk.filesystemMountPoint = QStringLiteral("/");
    window.applySnapshot(snapshot);
    QCOMPARE(window.memoryNoticeDetails_, QStringLiteral("/tmp 余量偏低：0 B（0.00%）"));

    const QString diskNotice = window.memoryNoticeDetails_;
    for (int unreadableState = 0; unreadableState < 6; ++unreadableState) {
        auto unreadable = snapshot;
        if (unreadableState == 0) {
            unreadable.memoryDisksReadable = false;
        } else if (unreadableState == 1) {
            unreadable.memoryDiskTmpPathReadable = false;
        } else if (unreadableState == 2) {
            unreadable.tmpPathUsage.tmpfs = false;
        } else if (unreadableState == 3) {
            unreadable.tmpPathUsage.readable = false;
        } else if (unreadableState == 4) {
            unreadable.tmpPathUsage.totalBytes = 0;
        } else {
            unreadable.tmpPathUsage.availableBytes = disk.totalBytes + 1;
            unreadable.tmpPathUsage.usedBytes = 0;
        }
        window.applySnapshot(unreadable);
        QVERIFY(!window.memoryNotice_->isVisible());
        QVERIFY(window.memoryNotice_->text().isEmpty());
        window.applySnapshot(snapshot);
        QCOMPARE(window.memoryNoticeDetails_, diskNotice);
    }
    disk.availableBytes = disk.totalBytes;
    disk.usedBytes = 0;
    window.applySnapshot(snapshot);
    QVERIFY(!window.memoryNotice_->isVisible());
}

void GuiSmokeTest::memoryDiskUsageShowsReadableStates()
{
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);

    snapshot.memoryDisksReadable = false;
    window.applySnapshot(snapshot);
    QCOMPARE(window.memoryDiskValue_->text(), QStringLiteral("不可读"));
    QCOMPARE(window.memoryDiskDetail_->text(), QStringLiteral("无法读取挂载信息"));
    QCOMPARE(window.memoryDiskValue_->accessibleName(), QStringLiteral("内存盘用量 · /tmp：不可读"));
    QCOMPARE(window.memoryDiskDetail_->accessibleName(), QStringLiteral("内存盘用量 · /tmp 详情：无法读取挂载信息"));
    QVERIFY(window.memoryDiskValue_->toolTip().contains(QStringLiteral("无法读取 /proc/self/mountinfo")));

    snapshot.memoryDisksReadable = true;
    snapshot.memoryDisks.clear();
    window.applySnapshot(snapshot);
    QCOMPARE(window.memoryDiskValue_->text(), QStringLiteral("--"));
    QCOMPARE(window.memoryDiskDetail_->text(), QStringLiteral("/tmp 不是 tmpfs 内存盘"));
    QVERIFY(!window.memoryDiskValue_->toolTip().contains(QStringLiteral("无法读取 /proc/self/mountinfo")));

    snapshot.memoryDiskTmpPathReadable = false;
    window.applySnapshot(snapshot);
    QCOMPARE(window.memoryDiskValue_->text(), QStringLiteral("--"));
    QCOMPARE(window.memoryDiskDetail_->text(), QStringLiteral("无法确认 /tmp 所在挂载"));
    snapshot.memoryDiskTmpPathReadable = true;

    memonitor::MemoryDiskUsage sharedMemoryWithoutTmp;
    sharedMemoryWithoutTmp.mountPoint = QStringLiteral("/dev/shm");
    sharedMemoryWithoutTmp.tmpfs = true;
    sharedMemoryWithoutTmp.totalBytes = 64 * kMiB;
    sharedMemoryWithoutTmp.usedBytes = 8 * kMiB;
    sharedMemoryWithoutTmp.availableBytes = 56 * kMiB;
    sharedMemoryWithoutTmp.readable = true;
    snapshot.memoryDisks = {sharedMemoryWithoutTmp};
    window.applySnapshot(snapshot);
    QVERIFY(window.memoryDiskValue_->toolTip().contains(QStringLiteral("/dev/shm：12.5%")));

    memonitor::MemoryDiskUsage unreadable;
    unreadable.mountPoint = QStringLiteral("/tmp");
    unreadable.tmpfs = true;
    snapshot.tmpPathUsage = unreadable;
    window.applySnapshot(snapshot);
    QCOMPARE(window.memoryDiskValue_->text(), QStringLiteral("不可读"));
    QCOMPARE(window.memoryDiskDetail_->text(), QStringLiteral("无法读取文件系统容量"));
    QVERIFY(window.memoryDiskValue_->toolTip().contains(QStringLiteral("当前无法读取文件系统容量")));

    memonitor::MemoryDiskUsage readable;
    readable.mountPoint = QStringLiteral("/tmp");
    readable.tmpfs = true;
    readable.totalBytes = 100 * kMiB;
    readable.usedBytes = 25 * kMiB;
    readable.availableBytes = 75 * kMiB;
    readable.readable = true;
    readable.filesystemMountPoint = QStringLiteral("/tmp");
    snapshot.tmpPathUsage = readable;
    window.applySnapshot(snapshot);
    QCOMPARE(window.memoryDiskValue_->text(), QStringLiteral("25.0%"));
    QVERIFY(window.memoryDiskDetail_->text().contains(QStringLiteral("已用 25.0 MiB / 100 MiB")));
    QCOMPARE(window.memoryDiskValue_->accessibleName(), QStringLiteral("内存盘用量 · /tmp：25.0%"));
    QCOMPARE(window.memoryDiskDetail_->accessibleName(),
             QStringLiteral("内存盘用量 · /tmp 详情：已用 25.0 MiB / 100 MiB"));
    QVERIFY(window.memoryDiskDetail_->toolTip().contains(QStringLiteral("剩余 75.0 MiB")));
    QVERIFY(window.memoryDiskValue_->toolTip().contains(QStringLiteral("/tmp 挂载于 tmpfs")));

    readable.filesystemMountPoint = QStringLiteral("/");
    snapshot.tmpPathUsage = readable;
    window.applySnapshot(snapshot);
    QVERIFY(window.memoryDiskValue_->toolTip().contains(QStringLiteral("/tmp 位于 / 的 tmpfs 文件系统中")));
    QVERIFY(window.memoryDiskValue_->toolTip().contains(QStringLiteral("不是 /tmp 目录独占用量")));

    memonitor::MemoryDiskUsage sharedMemory;
    sharedMemory.mountPoint = QStringLiteral("/dev/shm");
    sharedMemory.tmpfs = true;
    sharedMemory.totalBytes = 64 * kMiB;
    sharedMemory.usedBytes = 8 * kMiB;
    sharedMemory.availableBytes = 56 * kMiB;
    sharedMemory.readable = true;
    memonitor::MemoryDiskUsage rootTmpfs = readable;
    rootTmpfs.mountPoint = QStringLiteral("/");
    rootTmpfs.filesystemMountPoint = QStringLiteral("/");
    snapshot.memoryDisks = {rootTmpfs, sharedMemory};
    window.applySnapshot(snapshot);
    QVERIFY(window.memoryDiskValue_->toolTip().contains(QStringLiteral("/dev/shm：12.5%")));

    memonitor::MemoryDiskUsage coveredTmp;
    coveredTmp.mountPoint = QStringLiteral("/tmp");
    coveredTmp.filesystemMountPoint = QStringLiteral("/tmp");
    coveredTmp.readable = true;
    snapshot.tmpPathUsage = coveredTmp;
    snapshot.memoryDisks = {coveredTmp, sharedMemory};
    window.applySnapshot(snapshot);
    QCOMPARE(window.memoryDiskDetail_->text(), QStringLiteral("/tmp 不是 tmpfs 内存盘"));
    QVERIFY(window.memoryDiskValue_->toolTip().contains(QStringLiteral("当前可见挂载类型不是 tmpfs")));
    QVERIFY(window.memoryDiskValue_->toolTip().contains(QStringLiteral("/dev/shm：12.5%")));

    sharedMemory.mountPoint = QStringLiteral("/run/<b>cache</b>& data");
    snapshot.memoryDisks = {sharedMemory};
    const auto renderedTooltip = [](const QLabel* label) {
        QTextDocument document;
        document.setHtml(label->toolTip());
        return document.toPlainText();
    };
    const auto verifyMountPath = [&]() {
        const QString text = renderedTooltip(window.memoryDiskValue_);
        return text.contains(QStringLiteral("\n其他 tmpfs 挂载：\n/run/<b>cache</b>& data：12.5%"))
            && window.memoryDiskValue_->toolTip() == window.memoryDiskDetail_->toolTip();
    };
    for (int state = 0; state < 4; ++state) {
        snapshot.memoryDiskTmpPathReadable = state != 0;
        snapshot.tmpPathUsage = state < 2 ? coveredTmp : state == 2 ? unreadable : readable;
        window.applySnapshot(snapshot);
        QVERIFY2(verifyMountPath(), qPrintable(window.memoryDiskValue_->toolTip()));
    }
    readable.filesystemMountPoint = QStringLiteral("/memory/<i>parent</i>& data");
    snapshot.tmpPathUsage = readable;
    window.applySnapshot(snapshot);
    QVERIFY(renderedTooltip(window.memoryDiskValue_).contains(
        QStringLiteral("/tmp 位于 /memory/<i>parent</i>& data 的 tmpfs 文件系统中")));
    QVERIFY(verifyMountPath());
}

void GuiSmokeTest::memoryNoticeTracksPaletteWhilePaused_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("critical");
    QTest::addColumn<bool>("memoryDisk");
    QTest::newRow("light-warning") << false << false << false;
    QTest::newRow("dark-warning") << true << false << false;
    QTest::newRow("light-critical") << false << true << false;
    QTest::newRow("dark-critical") << true << true << false;
    QTest::newRow("light-tmp-warning") << false << false << true;
    QTest::newRow("dark-tmp-warning") << true << false << true;
    QTest::newRow("light-tmp-critical") << false << true << true;
    QTest::newRow("dark-tmp-critical") << true << true << true;
}

void GuiSmokeTest::memoryNoticeTracksPaletteWhilePaused()
{
    QFETCH(bool, dark);
    QFETCH(bool, critical);
    QFETCH(bool, memoryDisk);
    const QPalette savedPalette = qApp->palette();
    const auto restorePalette = qScopeGuard([savedPalette]() { qApp->setPalette(savedPalette); });
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(0);
    if (memoryDisk) {
        snapshot.tmpPathUsage.tmpfs = true;
        snapshot.tmpPathUsage.readable = true;
        snapshot.tmpPathUsage.totalBytes = 100 * kMiB;
        snapshot.tmpPathUsage.availableBytes = (critical ? 4 : 9) * kMiB;
        snapshot.tmpPathUsage.usedBytes = snapshot.tmpPathUsage.totalBytes - snapshot.tmpPathUsage.availableBytes;
    } else {
        snapshot.memoryTotalBytes = 100 * kMiB;
        snapshot.memoryAvailableBytes = (critical ? 4 : 9) * kMiB;
        snapshot.memoryUsedBytes = snapshot.memoryTotalBytes - snapshot.memoryAvailableBytes;
    }
    window.applySnapshot(snapshot);
    window.setSamplingPaused(true);
    const QString notice = window.memoryNoticeDetails_;
    const QString status = window.statusLabel_->text();
    const qsizetype historySize = window.historyChart_->samples_.size();
    QVERIFY(!notice.isEmpty());
    QVERIFY(notice.startsWith(memoryDisk ? QStringLiteral("/tmp 余量偏低")
                                       : QStringLiteral("估算可用偏低")));
    for (const bool currentDark : {dark, !dark, dark}) {
        QPalette theme = savedPalette;
        theme.setColor(QPalette::Window, currentDark ? QColor(35, 38, 41) : QColor(239, 240, 241));
        theme.setColor(QPalette::WindowText, currentDark ? QColor(239, 240, 241) : QColor(35, 38, 41));
        qApp->setPalette(theme);
        QCoreApplication::processEvents();
        QCOMPARE(window.memoryNoticeDetails_, notice);
        QCOMPARE(window.memoryNotice_->accessibleDescription(), notice);
        QVERIFY(!window.memoryNotice_->isHidden());
        const QPalette noticePalette = window.memoryNotice_->palette();
        QCOMPARE(noticePalette.color(QPalette::Window), critical
                     ? currentDark ? QColor(78, 37, 41) : QColor(255, 231, 231)
                     : currentDark ? QColor(72, 55, 30) : QColor(255, 242, 215));
        QCOMPARE(noticePalette.color(QPalette::WindowText), critical
                     ? currentDark ? QColor(255, 190, 190) : QColor(145, 30, 35)
                     : currentDark ? QColor(255, 218, 149) : QColor(112, 70, 0));
        QCOMPARE(window.statusLabel_->text(), status);
        QCOMPARE(window.historyChart_->samples_.size(), historySize);
        QVERIFY(window.samplingPaused_);
        QVERIFY(!window.refreshTimer_->isActive());
    }
}

void GuiSmokeTest::secondaryTextTracksPalette_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("paused");
    QTest::newRow("light-running") << false << false;
    QTest::newRow("dark-running") << true << false;
    QTest::newRow("light-paused") << false << true;
    QTest::newRow("dark-paused") << true << true;
}

void GuiSmokeTest::secondaryTextTracksPalette()
{
    QFETCH(bool, dark);
    QFETCH(bool, paused);
    const QPalette savedPalette = qApp->palette();
    const auto restorePalette = qScopeGuard([savedPalette]() { qApp->setPalette(savedPalette); });
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    window.applySnapshot(syntheticSnapshot(1));
    window.setSamplingPaused(paused);
    auto* zramNote = window.findChild<QLabel*>(QStringLiteral("zramNote"));
    auto* historyNote = window.findChild<QLabel*>(QStringLiteral("historyNote"));
    QVERIFY(zramNote != nullptr && historyNote != nullptr);
    const QList<QLabel*> secondaryLabels{
        window.swapDetail_, window.pressureDetail_, window.memoryDiskDetail_, window.statusLabel_,
        window.tableSummaryLabel_, window.processAccountingLabel_, window.processEmptyLabel_, zramNote, historyNote,
    };
    const QString status = window.statusLabel_->text();
    const QString samplingState = window.samplingStateLabel_->text();
    const qsizetype historySize = window.historyChart_->samples_.size();
    for (const bool currentDark : {dark, !dark, dark}) {
        QPalette theme = savedPalette;
        const QColor muted = currentDark ? QColor(161, 169, 177) : QColor(98, 104, 110);
        const QColor text = currentDark ? QColor(239, 240, 241) : QColor(35, 38, 41);
        theme.setColor(QPalette::Window, currentDark ? QColor(35, 38, 41) : QColor(239, 240, 241));
        theme.setColor(QPalette::WindowText, text);
        theme.setColor(QPalette::PlaceholderText, muted);
        qApp->setPalette(theme);
        QCoreApplication::processEvents();
        for (const QLabel* label : secondaryLabels) {
            QCOMPARE(label->foregroundRole(), QPalette::PlaceholderText);
            QCOMPARE(label->palette().color(label->foregroundRole()), muted);
        }
        const QPalette::ColorRole samplingRole = paused ? QPalette::WindowText : QPalette::PlaceholderText;
        QCOMPARE(window.samplingStateLabel_->foregroundRole(), samplingRole);
        QCOMPARE(window.samplingStateLabel_->palette().color(samplingRole), paused ? text : muted);
        QCOMPARE(window.statusLabel_->text(), status);
        QCOMPARE(window.samplingStateLabel_->text(), samplingState);
        QCOMPARE(window.historyChart_->samples_.size(), historySize);
        QCOMPARE(window.samplingPaused_, paused);
        QVERIFY(!window.refreshTimer_->isActive());
    }
}

void GuiSmokeTest::overviewTextTracksFontChanges_data()
{
    QTest::addColumn<bool>("applicationFont");
    QTest::newRow("window-font") << false;
    QTest::newRow("application-font") << true;
}

void GuiSmokeTest::overviewTextTracksFontChanges()
{
    QFETCH(bool, applicationFont);
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    QFont testFont = savedFont;
    testFont.setPointSize(10);
    qApp->setFont(testFont);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(3);
    snapshot.tmpPathUsage.mountPoint = QStringLiteral("/tmp");
    snapshot.tmpPathUsage.filesystemMountPoint = QStringLiteral("/tmp");
    snapshot.tmpPathUsage.totalBytes = 100 * kMiB;
    snapshot.tmpPathUsage.usedBytes = 25 * kMiB;
    snapshot.tmpPathUsage.availableBytes = 75 * kMiB;
    snapshot.tmpPathUsage.tmpfs = true;
    snapshot.tmpPathUsage.readable = true;
    window.applySnapshot(snapshot);
    window.abnormalProcessTerminationEnabled_ = true;
    window.setSamplingPaused(true);
    auto* scroll = window.findChild<QScrollArea*>(QStringLiteral("overviewScroll"));
    auto* tabs = window.findChild<QTabWidget*>();
    auto* zramNote = window.findChild<QLabel*>(QStringLiteral("zramNote"));
    auto* historyNote = window.findChild<QLabel*>(QStringLiteral("historyNote"));
    QVERIFY(scroll != nullptr && tabs != nullptr && zramNote != nullptr && historyNote != nullptr);
    QLabel* overviewTitle = window.physicalDetail_;
    auto* protectionEntry = window.findChild<QToolButton*>(QStringLiteral("protectionSettingsButton"));
    QVERIFY(overviewTitle != nullptr && protectionEntry != nullptr);
    const std::array<QLabel*, 9> smallLabels{{
        window.samplingStateLabel_, window.physicalDetail_, window.memoryDiskDetail_,
        window.swapDetail_, window.pressureDetail_, window.statusLabel_, window.processAccountingLabel_,
        zramNote, historyNote,
    }};
    std::array<QString, 9> originalTexts;
    std::array<QString, 9> originalToolTips;
    std::array<QString, 9> originalNames;
    std::array<QPalette::ColorRole, 9> originalRoles;
    for (std::size_t index = 0; index < smallLabels.size(); ++index) {
        originalTexts[index] = smallLabels[index]->text();
        originalToolTips[index] = smallLabels[index]->toolTip();
        originalNames[index] = smallLabels[index]->accessibleName();
        originalRoles[index] = smallLabels[index]->foregroundRole();
    }
    const auto historySize = window.historyChart_->samples_.size();
    window.resize(800, 600);
    window.show();
    int initialContentHeight = 0;
    const std::array<std::pair<int, QSize>, 5> changes{{
        {10, QSize(800, 600)},
        {18, QSize(800, 600)},
        {26, QSize(800, 600)},
        {26, QSize(1120, 760)},
        {10, QSize(800, 600)},
    }};
    for (const auto& [pointSize, windowSize] : changes) {
        testFont.setPointSize(pointSize);
        if (applicationFont) {
            qApp->setFont(testFont);
        } else {
            window.setFont(testFont);
        }
        window.resize(windowSize);
        QCoreApplication::processEvents();
        QEvent repeatedFontChange(QEvent::FontChange);
        QCoreApplication::sendEvent(&window, &repeatedFontChange);
        QCoreApplication::processEvents();
        QCOMPARE(window.size(), windowSize);
        for (std::size_t index = 0; index < smallLabels.size(); ++index) {
            QCOMPARE(smallLabels[index]->font().pointSizeF(), std::max(8.0, pointSize - 1.0));
            QCOMPARE(smallLabels[index]->text(), originalTexts[index]);
            QCOMPARE(smallLabels[index]->toolTip(), originalToolTips[index]);
            QCOMPARE(smallLabels[index]->accessibleName(), originalNames[index]);
            QCOMPARE(smallLabels[index]->foregroundRole(), originalRoles[index]);
        }
        QCOMPARE(window.physicalValue_->font().pointSizeF(), pointSize + 7.0);
        QCOMPARE(window.physicalValue_->font().weight(), QFont::DemiBold);
        for (const QLabel* label : window.memoryDiskValue_->parentWidget()->findChildren<QLabel*>()) {
            if (label != window.memoryDiskDetail_) {
                QCOMPARE(label->font().pointSize(), pointSize);
                QCOMPARE(label->font().weight(), QFont::DemiBold);
            }
        }
        const bool overviewReady = waitForStableOverview(scroll, [scroll]() {
            return scroll->widget()->width() <= scroll->viewport()->width();
        });
        if (!overviewReady) {
            for (const QLabel* label : scroll->widget()->findChildren<QLabel*>()) {
                if (!label->isVisible() || label->text().isEmpty()) {
                    continue;
                }
                const int requiredHeight = label->wordWrap()
                    ? label->heightForWidth(label->width()) : label->sizeHint().height();
                const int requiredWidth = label->wordWrap() ? 0
                    : label->fontMetrics().horizontalAdvance(label->text());
                if (label->height() < requiredHeight || label->width() < requiredWidth) {
                    qWarning() << pointSize << label->text() << label->size()
                               << "required" << requiredWidth << requiredHeight;
                }
            }
        }
        QVERIFY2(overviewReady, qPrintable(QStringLiteral("The %1pt overview must remain readable: viewport %2x%3, content %4x%5")
                       .arg(pointSize).arg(scroll->viewport()->width()).arg(scroll->viewport()->height())
                       .arg(scroll->widget()->width()).arg(scroll->widget()->height())));
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
        if (!screenshotRoot.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshotRoot));
            scroll->verticalScrollBar()->setValue(0);
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("overview-heading-%1-%2pt.png")
                    .arg(applicationFont ? QStringLiteral("application") : QStringLiteral("window"))
                    .arg(pointSize))));
        }
        QVERIFY2(overviewTitle->contentsRect().width() >= overviewTitle->fontMetrics().horizontalAdvance(
                     overviewTitle->text()),
                 "The overview title should use a full row before breaking into short fragments.");
        const QRect protectionBounds(protectionEntry->mapTo(overviewTitle->parentWidget(), QPoint()),
                                     protectionEntry->size());
        if (pointSize == 26) {
            QVERIFY(overviewTitle->geometry().bottom() < protectionBounds.top());
        } else if (pointSize == 10) {
            QCOMPARE(overviewTitle->geometry().center().y(), protectionBounds.center().y());
        }
        for (const QLabel* label : scroll->widget()->findChildren<QLabel*>()) {
            if (!label->isVisible() || label->text().isEmpty()) {
                continue;
            }
            if (label->wordWrap()) {
                QVERIFY2(QTest::qWaitFor([label]() {
                    return label->height() >= label->heightForWidth(label->width());
                }, 1000), qPrintable(label->text()));
            } else {
                QVERIFY2(label->contentsRect().width() >= label->fontMetrics().horizontalAdvance(label->text()),
                         qPrintable(label->text()));
            }
        }
        for (QLabel* label : {window.memoryDiskValue_, window.memoryDiskDetail_, window.pressureDetail_}) {
            QVERIFY2(QTest::qWaitFor([scroll, label]() {
                scroll->ensureWidgetVisible(label, 0, 0);
                const QRect bounds(label->mapTo(scroll->viewport(), QPoint()), label->size());
                return scroll->viewport()->rect().contains(bounds);
            }, 1000), qPrintable(label->text()));
        }
        QVERIFY2(window.statusLabel_->height() >= window.statusLabel_->heightForWidth(window.statusLabel_->width()),
                 "The status text must remain fully readable after changing font size.");
        if (!window.statusLabel_->wordWrap()) {
            QVERIFY(window.statusLabel_->width() >= window.statusLabel_->fontMetrics().horizontalAdvance(
                window.statusLabel_->text()));
        }
        tabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QVERIFY(QTest::qWaitFor([zramNote]() {
            return zramNote->height() >= zramNote->heightForWidth(zramNote->width());
        }, 1000));
        tabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
        QVERIFY(window.samplingPaused_);
        QVERIFY(window.historyChart_->paused_);
        QCOMPARE(window.historyChart_->samples_.size(), historySize);
        if (pointSize == 18 && !screenshotRoot.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshotRoot));
            scroll->ensureWidgetVisible(window.memoryDiskValue_->parentWidget(), 0, 0);
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("overview-dynamic-font-%1.png")
                    .arg(applicationFont ? QStringLiteral("application") : QStringLiteral("window")))));
        }
        if (initialContentHeight == 0) {
            initialContentHeight = scroll->widget()->height();
        } else if (pointSize == 10) {
            QCOMPARE(scroll->widget()->height(), initialContentHeight);
        }
    }
}

void GuiSmokeTest::overviewAdaptsToSamplingAndProtectionHistory_data()
{
    QTest::addColumn<QSize>("windowSize");
    QTest::addColumn<int>("pointSize");
    QTest::newRow("minimum") << QSize(800, 600) << 10;
    QTest::newRow("default") << QSize(1120, 760) << 10;
    QTest::newRow("minimum-11pt") << QSize(800, 600) << 11;
    QTest::newRow("default-11pt") << QSize(1120, 760) << 11;
    QTest::newRow("minimum-12pt") << QSize(800, 600) << 12;
    QTest::newRow("default-12pt") << QSize(1120, 760) << 12;
    QTest::newRow("tall") << QSize(1120, 1000) << 10;
    QTest::newRow("tall-odd-11pt") << QSize(1120, 1001) << 11;
    QTest::newRow("tall-12pt") << QSize(1120, 1000) << 12;
}

void GuiSmokeTest::overviewAdaptsToSamplingAndProtectionHistory()
{
    QFETCH(QSize, windowSize);
    QFETCH(int, pointSize);
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    QFont font = savedFont;
    font.setPointSize(pointSize);
    qApp->setFont(font);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(1);
    snapshot.tmpPathUsage.mountPoint = QStringLiteral("/tmp");
    snapshot.tmpPathUsage.filesystemMountPoint = QStringLiteral("/tmp");
    snapshot.tmpPathUsage.totalBytes = 100 * kMiB;
    snapshot.tmpPathUsage.usedBytes = 25 * kMiB;
    snapshot.tmpPathUsage.availableBytes = 75 * kMiB;
    snapshot.tmpPathUsage.tmpfs = true;
    snapshot.tmpPathUsage.readable = true;
    window.applySnapshot(snapshot);
    window.resize(windowSize);
    window.show();
    auto* scroll = window.findChild<QScrollArea*>(QStringLiteral("overviewScroll"));
    QVERIFY(scroll != nullptr);
    const auto saveScreenshot = [&window, windowSize](const QString& state) {
        const QString root = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
        return root.isEmpty() || (QDir().mkpath(root) && window.grab().save(QDir(root).filePath(
            QStringLiteral("overview-state-%1-%2x%3-%4pt.png")
                .arg(state).arg(windowSize.width()).arg(windowSize.height()).arg(window.font().pointSize()))));
    };
    const auto overviewFitsViewport = [&window, scroll]() {
        if (scroll->verticalScrollBar()->maximum() != 0) {
            return false;
        }
        for (const QWidget* item : std::array<const QWidget*, 6>{window.memoryChart_, window.physicalDetail_,
                                   window.memoryDiskDetail_, window.swapValue_, window.swapDetail_,
                                   window.pressureDetail_}) {
            const QRect bounds(item->mapTo(scroll->viewport(), QPoint()), item->size());
            if (!scroll->viewport()->rect().contains(bounds)) {
                return false;
            }
        }
        if (window.height() >= 1000) {
            const QWidget* first = window.physicalValue_->parentWidget();
            const QWidget* last = window.pressureValue_->parentWidget();
            while (last->parentWidget() != scroll->widget()) {
                last = last->parentWidget();
            }
            const int topSpace = first->mapTo(scroll->viewport(), QPoint()).y();
            const int bottomSpace = scroll->viewport()->height()
                - last->mapTo(scroll->viewport(), QPoint(0, last->height())).y();
            const auto* diskMetric = window.memoryDiskValue_->parentWidget();
            const auto* swapMetric = window.swapValue_->parentWidget();
            if (topSpace > 24 || bottomSpace < topSpace
                || scroll->widget()->layout()->spacing() > 24
                || swapMetric->geometry().top() - diskMetric->geometry().bottom() - 1 > 22
                || window.memoryChart_->chartRect().width() != 210.0) {
                return false;
            }
        }
        return true;
    };
    const bool initialFits = waitForStableOverview(scroll, overviewFitsViewport);
    QVERIFY(saveScreenshot(QStringLiteral("running")));
    QVERIFY2(initialFits, qPrintable(QStringLiteral("Initial overview: %1px overflow, viewport %2x%3, chart %4px, budget %5px, diameter %6px, legend %7px, caption %8")
        .arg(scroll->verticalScrollBar()->maximum()).arg(scroll->viewport()->width()).arg(scroll->viewport()->height())
        .arg(window.memoryChart_->height()).arg(window.memoryChart_->availableHeight_)
        .arg(window.memoryChart_->chartRect().width()).arg(window.memoryChart_->legendLayout(window.memoryChart_->width()).caption.bottom())
        .arg(window.memoryChart_->captionText())));
    const int originalChartHeight = window.memoryChart_->height();
    const qreal originalDiameter = window.memoryChart_->chartRect().width();
    const auto metricGap = [&window]() {
        const auto* diskMetric = window.memoryDiskValue_->parentWidget();
        const auto* swapMetric = window.swapValue_->parentWidget();
        return swapMetric->geometry().top() - diskMetric->geometry().bottom() - 1;
    };
    const auto spaciousOverview = [&window, scroll, &metricGap]() {
        const QMargins margins = scroll->widget()->layout()->contentsMargins();
        const auto* memoryText = window.physicalValue_->parentWidget();
        const auto* diskMetric = window.memoryDiskValue_->parentWidget();
        const bool balancedEdges = std::abs(margins.top() - margins.bottom()) <= 1;
        const int headingGap = window.memoryChart_->geometry().top() - memoryText->geometry().bottom() - 1;
        const int chartGap = diskMetric->geometry().top() - window.memoryChart_->geometry().bottom() - 1;
        return metricGap() >= 10 && metricGap() <= 22
            && margins.top() >= 4 && margins.top() <= 12 && balancedEdges
            && headingGap >= 8 && headingGap <= 24
            && chartGap >= 8 && chartGap <= 24
            && window.memoryChart_->chartRect().width() == 210.0;
    };
    if (windowSize.height() >= 760) {
        QVERIFY2(spaciousOverview(), "Overview gaps must stay bounded as the window grows.");
        QCOMPARE(originalDiameter, 210.0);
    }
    window.setSamplingPaused(true);
    QVERIFY2(waitForStableOverview(scroll, overviewFitsViewport),
             qPrintable(QStringLiteral("Pausing should not make the normal overview scroll: %1px overflow")
                            .arg(scroll->verticalScrollBar()->maximum())));
    QVERIFY(window.samplingStateLabel_->isVisible());
    QVERIFY(!window.refreshTimer_->isActive());
    QVERIFY(saveScreenshot(QStringLiteral("paused")));

    QPromise<memonitor::MemorySnapshot> pending;
    pending.start();
    const auto finishPending = qScopeGuard([&pending]() { pending.finish(); });
    window.refreshInFlight_ = true;
    window.refreshWatcher_->setFuture(pending.future());
    window.setSamplingPaused(false);
    window.refreshTimer_->stop();
    QVERIFY(window.samplingStateLabel_->isHidden());
    QVERIFY(waitForStableOverview(scroll, [&window, originalChartHeight, originalDiameter, &overviewFitsViewport]() {
        return overviewFitsViewport() && window.memoryChart_->height() == originalChartHeight
            && window.memoryChart_->chartRect().width() == originalDiameter;
    }));
    window.abnormalProcessTerminationEnabled_ = true;
    window.updateSamplingControls();
    QVERIFY(window.samplingStateLabel_->text().contains(QStringLiteral("自动保护待采样")));
    QVERIFY(waitForStableOverview(scroll, overviewFitsViewport));
    window.lastProcessGrowthStartedAt_ = std::chrono::steady_clock::now();
    window.updateSamplingControls();
    QVERIFY(window.samplingStateLabel_->text().contains(QStringLiteral("自动保护开启")));
    QVERIFY(waitForStableOverview(scroll, overviewFitsViewport));
    window.setSamplingPaused(true);
    QVERIFY(window.samplingStateLabel_->text().contains(QStringLiteral("自动保护已暂停")));
    QVERIFY(waitForStableOverview(scroll, overviewFitsViewport));
    const int pausedChartHeight = window.memoryChart_->height();
    const qreal pausedDiameter = window.memoryChart_->chartRect().width();
    auto process = snapshot.processes.constFirst();
    for (int attempt = 0; attempt < 5; ++attempt) {
        process.pid = 2000 + attempt;
        window.recordAbnormalProtectionAttempt(process, kGiB, attempt == 0, attempt != 1,
                                               QStringLiteral("process identity changed"));
        std::array<int, 5> previousGeometry{};
        int stableChecks = 0;
        QVERIFY(waitForStableOverview(scroll, [&window, scroll, &overviewFitsViewport, &previousGeometry, &stableChecks]() {
            const auto* history = window.protectionHistoryButton_;
            const int requiredHeight = history->sizeHint().height();
            const QRect bounds(history->mapTo(scroll->widget(), QPoint()), history->size());
            const std::array<int, 5> geometry{window.memoryChart_->height(), window.memoryChart_->availableHeight_,
                scroll->verticalScrollBar()->maximum(), history->width(), history->height()};
            stableChecks = geometry == previousGeometry ? stableChecks + 1 : 0;
            previousGeometry = geometry;
            return stableChecks >= 2 && overviewFitsViewport() && history->isVisible() && history->height() >= requiredHeight
                && scroll->widget()->rect().contains(bounds)
                && window.memoryChart_->height() >= window.memoryChart_->heightForWidth(window.memoryChart_->width());
        }));
        QVERIFY(QTest::qWaitFor([&window, scroll]() {
            scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
            const int historyBottom = window.protectionHistoryButton_->mapTo(scroll->viewport(),
                QPoint(0, window.protectionHistoryButton_->height())).y();
            return historyBottom <= scroll->viewport()->height() && historyBottom > 0;
        }, 1000));
        QVERIFY(window.memoryChart_->chartRect().width() >= 180.0);
        if (windowSize.height() >= 760) {
            QVERIFY2(spaciousOverview(), "Pausing and recording protection attempts must keep bounded gaps.");
        }
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        const int settledHeight = window.memoryChart_->height();
        const int settledRange = scroll->verticalScrollBar()->maximum();
        for (int pass = 0; pass < 3; ++pass) {
            QCoreApplication::processEvents();
            QCOMPARE(window.memoryChart_->height(), settledHeight);
            QCOMPARE(scroll->verticalScrollBar()->maximum(), settledRange);
        }
        QVERIFY(saveScreenshot(QStringLiteral("history-%1").arg(attempt + 1)));
    }
    window.protectionHistoryButton_->hide();
    QVERIFY(waitForStableOverview(scroll, [&window, pausedChartHeight, pausedDiameter, &overviewFitsViewport]() {
        return overviewFitsViewport() && window.memoryChart_->height() == pausedChartHeight
            && window.memoryChart_->chartRect().width() == pausedDiameter;
    }));
    QFont largerFont = font;
    largerFont.setPointSize(18);
    qApp->setFont(largerFont);
    window.resize(800, 600);
    QVERIFY(QTest::qWaitFor([&window, scroll]() {
        return scroll->verticalScrollBar()->maximum() > 0
            && window.memoryChart_->height() >= window.memoryChart_->heightForWidth(window.memoryChart_->width());
    }, 1000));
    qApp->setFont(font);
    window.resize(windowSize);
    QVERIFY2(waitForStableOverview(scroll, [&window, pausedChartHeight, pausedDiameter, &overviewFitsViewport]() {
        return overviewFitsViewport() && window.memoryChart_->height() == pausedChartHeight
            && window.memoryChart_->chartRect().width() == pausedDiameter;
    }), "Restoring the common font size must clear temporary overview scrolling.");
    for (const QSize size : {QSize(1120, 760), QSize(1120, 1000), QSize(800, 600),
                            QSize(1120, 1001), windowSize}) {
        window.resize(size);
        QVERIFY2(waitForStableOverview(scroll, overviewFitsViewport),
                 qPrintable(QStringLiteral("The common-font overview must fit after resizing in both directions: target %1x%2, overflow %3, viewport %4x%5, content %6x%7, chart %8x%9, ring %10, budget %11, metric gap %12")
                                .arg(size.width()).arg(size.height())
                                .arg(scroll->verticalScrollBar()->maximum())
                                .arg(scroll->viewport()->width()).arg(scroll->viewport()->height())
                                .arg(scroll->widget()->width()).arg(scroll->widget()->height())
                                .arg(window.memoryChart_->width()).arg(window.memoryChart_->height())
                                .arg(window.memoryChart_->chartRect().width())
                                .arg(window.memoryChart_->availableHeight_).arg(metricGap())));
        if (size.height() >= 760) {
            QVERIFY2(spaciousOverview(), "Restoring a tall window must not spread the overview across its full height.");
        } else {
            QVERIFY2(metricGap() < 32, "A short window must reclaim spare spacing before adding scrolling.");
        }
    }
}

void GuiSmokeTest::processHeaderAdaptsToLargeFonts_data()
{
    QTest::addColumn<bool>("applicationFont");
    QTest::newRow("tree-font") << false;
    QTest::newRow("application-font") << true;
}

void GuiSmokeTest::processHeaderAdaptsToLargeFonts()
{
    QFETCH(bool, applicationFont);
    const QFont savedFont = qApp->font();
    const auto restoreFont = qScopeGuard([savedFont]() { qApp->setFont(savedFont); });
    QFont testFont = savedFont;
    testFont.setPointSize(10);
    qApp->setFont(testFont);
    memonitor::MainWindow window(nullptr, false);
    stopAutomaticRefresh(window);
    auto snapshot = syntheticSnapshot(3);
    window.windows_ = {syntheticWindow(snapshot.processes.constFirst().pid)};
    window.applySnapshot(snapshot);
    window.resize(800, 600);
    window.show();
    QCOMPARE(window.processFilter_->placeholderText(), QStringLiteral("搜索名称、PID 或路径"));
    QVERIFY(window.processFilter_->accessibleDescription().contains(QStringLiteral("UID")));
    QVERIFY(window.processFilter_->accessibleDescription().contains(QStringLiteral("窗口标题")));

    const auto changeFont = [&](int fontSize) {
        testFont.setPointSize(fontSize);
        if (applicationFont) {
            qApp->setFont(testFont);
        } else {
            window.processTree_->setFont(testFont);
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QCoreApplication::processEvents();
    };
    const auto checkHeader = [&window]() {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QCoreApplication::processEvents();
        QVERIFY2(QTest::qWaitFor([&window]() {
            return window.processScopeLabel_->contentsRect().width()
                >= window.processScopeLabel_->fontMetrics().horizontalAdvance(window.processScopeLabel_->text());
        }, 1000),
            qPrintable(QStringLiteral("Scope %1: %2px available, %3px required")
                           .arg(window.processScopeLabel_->text())
                           .arg(window.processScopeLabel_->contentsRect().width())
                           .arg(window.processScopeLabel_->fontMetrics().horizontalAdvance(window.processScopeLabel_->text()))));
        const QList<QWidget*> controls{
            window.processScopeLabel_, window.tableSummaryLabel_, window.processFilter_};
        auto* page = window.processTree_->parentWidget();
        auto* scroll = window.findChild<QScrollArea*>(QStringLiteral("processScroll"));
        QVERIFY(scroll != nullptr);
        QCOMPARE(scroll->widget(), page);
        QVERIFY(page->width() <= scroll->viewport()->width());
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        const auto* header = window.processScopeLabel_->parentWidget()->parentWidget();
        const QRect headerBounds(header->mapTo(page, QPoint()), header->size());
        const QRect accountingBounds(window.processAccountingLabel_->mapTo(page, QPoint()),
                                     window.processAccountingLabel_->size());
        QVERIFY2(headerBounds.top() >= 12, "The page heading needs space below the tabs.");
        QVERIFY2(accountingBounds.top() - headerBounds.bottom() - 1 >= 10,
                 "The heading and accounting summary need a distinct gap.");
        QVERIFY2(window.processTree_->geometry().top() - accountingBounds.bottom() - 1 >= 10,
                 "The accounting summary must not crowd the process table.");
        QList<QRect> bounds;
        for (const QWidget* control : controls) {
            const QRect controlBounds(control->mapTo(page, QPoint()), control->size());
            QVERIFY2(page->rect().contains(controlBounds),
                qPrintable(QStringLiteral("%1: control (%2,%3 %4x%5), page %6x%7")
                               .arg(control->objectName()).arg(controlBounds.x()).arg(controlBounds.y())
                               .arg(controlBounds.width()).arg(controlBounds.height())
                               .arg(page->width()).arg(page->height())));
            for (const QRect& previous : std::as_const(bounds)) {
                QVERIFY2(!previous.intersects(controlBounds), qPrintable(control->objectName()));
            }
            bounds.push_back(controlBounds);
        }
        for (const QLabel* label : {window.processScopeLabel_, window.tableSummaryLabel_}) {
            if (label->wordWrap()) {
                QVERIFY2(QTest::qWaitFor([label]() {
                    return label->height() >= label->heightForWidth(label->width());
                }, 1000),
                    qPrintable(QStringLiteral("%1: %2x%3 available, %4px height required at %5pt; heading %6x%7, header %8x%9, accounting %10x%11 needs %12, tree %13, status %14")
                                   .arg(label->text()).arg(label->width()).arg(label->height())
                                   .arg(label->heightForWidth(label->width())).arg(label->font().pointSizeF())
                                   .arg(label->parentWidget()->width()).arg(label->parentWidget()->height())
                                   .arg(label->parentWidget()->parentWidget()->width())
                                   .arg(label->parentWidget()->parentWidget()->height())
                                   .arg(window.processAccountingLabel_->width()).arg(window.processAccountingLabel_->height())
                                   .arg(window.processAccountingLabel_->heightForWidth(window.processAccountingLabel_->width()))
                                   .arg(window.processTree_->height()).arg(window.statusLabel_->height())));
            } else {
                QVERIFY2(label->contentsRect().width() >= label->fontMetrics().horizontalAdvance(label->text()),
                         qPrintable(label->text()));
            }
        }
        QVERIFY(window.processFilter_->width() >= window.processFilter_->minimumWidth());
        const int summaryWidth = window.tableSummaryLabel_->fontMetrics().horizontalAdvance(
            window.tableSummaryLabel_->text());
        if (summaryWidth <= page->contentsRect().width()) {
            QVERIFY2(window.tableSummaryLabel_->contentsRect().width() >= summaryWidth,
                qPrintable(QStringLiteral("%1: %2px available, %3px required for a single line within %4px page")
                               .arg(window.tableSummaryLabel_->text())
                               .arg(window.tableSummaryLabel_->contentsRect().width())
                               .arg(summaryWidth).arg(page->contentsRect().width())));
        }
        QVERIFY(window.processTree_->height() >= 120);
        QVERIFY(QTest::qWaitFor([scroll, &window]() {
            scroll->ensureWidgetVisible(window.processTree_, 0, 0);
            const QRect bounds(window.processTree_->mapTo(scroll->viewport(), QPoint()), window.processTree_->size());
            return scroll->viewport()->rect().contains(bounds);
        }, 1000));
        QVERIFY(QTest::qWaitFor([scroll, &window]() {
            scroll->ensureWidgetVisible(window.processFilter_);
            const QRect bounds(window.processFilter_->mapTo(scroll->viewport(), QPoint()), window.processFilter_->size());
            return scroll->viewport()->rect().contains(bounds);
        }, 1000));
        for (int column = 1; column < window.processTree_->columnCount(); ++column) {
            if (window.processTree_->isColumnHidden(column)) {
                continue;
            }
            const QString sample = column == 1 ? QStringLiteral("99 个进程")
                : column == 5 ? QStringLiteral("用户名") : QStringLiteral("999.9 MiB");
            const int requiredWidth = std::max(window.processTree_->fontMetrics().horizontalAdvance(sample) + 16,
                window.processTree_->header()->sectionSizeHint(column));
            QVERIFY2(window.processTree_->columnWidth(column) >= requiredWidth,
                qPrintable(QStringLiteral("Column %1: %2px available, %3px required at %4pt")
                               .arg(column).arg(window.processTree_->columnWidth(column))
                               .arg(requiredWidth).arg(window.processTree_->font().pointSizeF())));
        }
        QVERIFY(window.processTree_->header()->height()
            >= window.processTree_->header()->fontMetrics().height());
    };
    QList<int> originalWidths;
    int largeMemoryWidth = 0;
    for (const int fontSize : {10, 18, 26, 10}) {
        changeFont(fontSize);
        for (const int scope : {0, 2}) {
            window.defaultProcessScope_ = scope;
            window.applyProcessFilter();
            window.processFilter_->clear();
            checkHeader();
            QVERIFY(!QTest::currentTestFailed());
            if (fontSize == 26) {
                largeMemoryWidth = window.processTree_->columnWidth(2);
            }
            QTest::keyClick(&window, Qt::Key_F, Qt::ControlModifier);
            QCOMPARE(QApplication::focusWidget(), window.processFilter_);
            window.processFilter_->setText(QStringLiteral("no-match-layout-fixture"));
            checkHeader();
            QVERIFY(!QTest::currentTestFailed());
            const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
            if (!screenshotRoot.isEmpty()) {
                QVERIFY(QDir().mkpath(screenshotRoot));
                QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                    QStringLiteral("process-header-%1-%2pt-scope-%3.png")
                        .arg(applicationFont ? QStringLiteral("application") : QStringLiteral("tree"))
                        .arg(fontSize).arg(scope))));
            }
            QTest::keyClick(window.processFilter_, Qt::Key_Escape);
            QVERIFY(window.processFilter_->text().isEmpty());
            checkHeader();
            QVERIFY(!QTest::currentTestFailed());
        }
        window.defaultProcessScope_ = 1;
        window.applyProcessFilter();
        window.resize(1120, 600);
        checkHeader();
        QVERIFY(!QTest::currentTestFailed());
        const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
        if (!screenshotRoot.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshotRoot));
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("process-columns-%1-%2pt.png")
                    .arg(applicationFont ? QStringLiteral("application") : QStringLiteral("tree"))
                    .arg(fontSize))));
        }
        if (fontSize == 10) {
            QList<int> widths;
            for (int column = 1; column < window.processTree_->columnCount(); ++column) {
                QVERIFY(!window.processTree_->isColumnHidden(column));
                widths.push_back(window.processTree_->columnWidth(column));
            }
            if (originalWidths.isEmpty()) {
                originalWidths = widths;
            } else {
                QCOMPARE(widths, originalWidths);
            }
        }
        if (fontSize == 10) {
            const int headingCenter = window.processScopeLabel_->mapTo(&window,
                window.processScopeLabel_->rect().center()).y();
            const int searchCenter = window.processFilter_->mapTo(&window,
                window.processFilter_->rect().center()).y();
            QVERIFY(std::abs(headingCenter - searchCenter) <= 2);
            const int searchRight = window.processFilter_->mapTo(window.processTree_->parentWidget(),
                window.processFilter_->rect().topRight()).x();
            QVERIFY(std::abs(searchRight - window.processTree_->parentWidget()->rect().right()) <= 2);
        }
        window.resize(800, 600);
    }
    window.resize(1120, 600);
    QCoreApplication::processEvents();
    const int manualMemoryWidth = largeMemoryWidth;
    const int manualUserWidth = originalWidths.at(4) + 61;
    const int manualNameWidth = window.processTree_->columnWidth(0) + 80;
    window.processTree_->setColumnWidth(0, manualNameWidth);
    window.processTree_->setColumnWidth(2, manualMemoryWidth);
    window.processTree_->setColumnWidth(5, manualUserWidth);
    QCOMPARE(window.processTree_->columnWidth(0), manualNameWidth);
    window.applySnapshot(snapshot);
    QCOMPARE(window.processTree_->columnWidth(0), manualNameWidth);
    QCOMPARE(window.processTree_->columnWidth(2), manualMemoryWidth);
    QCOMPARE(window.processTree_->columnWidth(5), manualUserWidth);
    window.resize(800, 600);
    QCoreApplication::processEvents();
    QCOMPARE(window.processTree_->columnWidth(0), manualNameWidth);
    QVERIFY(window.processTree_->isColumnHidden(5));
    for (const int fontSize : {26, 10}) {
        changeFont(fontSize);
        window.applySnapshot(snapshot);
        QCOMPARE(window.processTree_->columnWidth(0), manualNameWidth);
        QCOMPARE(window.processTree_->columnWidth(2), manualMemoryWidth);
        window.resize(1120, 600);
        QCoreApplication::processEvents();
        QCOMPARE(window.processTree_->columnWidth(0), manualNameWidth);
        QVERIFY(!window.processTree_->isColumnHidden(5));
        QCOMPARE(window.processTree_->columnWidth(5), manualUserWidth);
        if (fontSize == 10) {
            for (const int column : {1, 3, 4}) {
                QCOMPARE(window.processTree_->columnWidth(column), originalWidths.at(column - 1));
            }
        }
        window.resize(800, 600);
        QCoreApplication::processEvents();
        QCOMPARE(window.processTree_->columnWidth(0), manualNameWidth);
    }
    window.processTree_->setColumnWidth(0, window.processTree_->header()->minimumSectionSize());
    const int narrowNameWidth = window.processTree_->columnWidth(0);
    for (const int windowWidth : {1120, 800, 1120}) {
        window.resize(windowWidth, 600);
        QCoreApplication::processEvents();
        QCOMPARE(window.processTree_->columnWidth(0), narrowNameWidth);
    }
}

void GuiSmokeTest::overviewFitsDarkAndLightPalettes_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<QSize>("windowSize");
    QTest::addColumn<int>("pointSize");
    QTest::newRow("dark-default") << true << QSize(1120, 760) << 10;
    QTest::newRow("light-default") << false << QSize(1120, 760) << 10;
    QTest::newRow("dark-minimum") << true << QSize(800, 600) << 10;
    QTest::newRow("light-minimum") << false << QSize(800, 600) << 10;
    QTest::newRow("dark-minimum-11pt") << true << QSize(800, 600) << 11;
    QTest::newRow("light-minimum-11pt") << false << QSize(800, 600) << 11;
    QTest::newRow("dark-minimum-12pt") << true << QSize(800, 600) << 12;
    QTest::newRow("light-minimum-12pt") << false << QSize(800, 600) << 12;
    QTest::newRow("dark-minimum-large-font") << true << QSize(800, 600) << 18;
    QTest::newRow("light-minimum-large-font") << false << QSize(800, 600) << 18;
    QTest::newRow("dark-tall") << true << QSize(1120, 1000) << 10;
    QTest::newRow("light-tall") << false << QSize(1120, 1000) << 10;
}

void GuiSmokeTest::overviewFitsDarkAndLightPalettes()
{
    QFETCH(bool, dark);
    QFETCH(QSize, windowSize);
    QFETCH(int, pointSize);
    const bool largeFont = pointSize > 12;
    const QString screenshotSuffix = largeFont ? QStringLiteral("-large-font")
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
    const QColor text = dark ? QColor(239, 240, 241) : QColor(35, 38, 41);
    const QColor background = dark ? QColor(35, 38, 41) : QColor(239, 240, 241);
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
    snapshot.memoryFreeReadable = true;
    snapshot.memoryFreeBytes = kGiB;
    snapshot.memoryPressureReadable = true;
    snapshot.memoryPressureSomeAvg10 = 2.5;
    snapshot.memoryPressureFullAvg10 = 0.1;
    snapshot.oomKillCountReadable = true;
    snapshot.tmpPathUsage.mountPoint = QStringLiteral("/tmp");
    snapshot.tmpPathUsage.filesystemMountPoint = QStringLiteral("/tmp");
    snapshot.tmpPathUsage.totalBytes = 100 * kMiB;
    snapshot.tmpPathUsage.usedBytes = 25 * kMiB;
    snapshot.tmpPathUsage.availableBytes = 75 * kMiB;
    snapshot.tmpPathUsage.tmpfs = true;
    snapshot.tmpPathUsage.readable = true;
    memonitor::ZramDevice zram;
    zram.name = QStringLiteral("zram0");
    zram.compressionAlgorithm = QStringLiteral("zstd");
    zram.diskSizeBytes = 32 * kGiB;
    zram.diskSizeReadable = true;
    zram.originalDataBytes = 8 * kGiB;
    zram.compressedDataBytes = 900 * 1024 * kKiB;
    zram.memoryUsedBytes = kGiB;
    zram.statisticsReadable = true;
    snapshot.zramDevices = {zram};
    window.windows_ = {syntheticWindow(snapshot.processes.constFirst().pid)};
    window.applySnapshot(snapshot);
    window.resize(windowSize);
    window.show();
    QCoreApplication::processEvents();
    const QString screenshotRoot = qEnvironmentVariable("MEMONITOR_TEST_SCREENSHOTS");
    const int summaryWidth = window.tableSummaryLabel_->fontMetrics().horizontalAdvance(
        window.tableSummaryLabel_->text());
    if (summaryWidth <= window.processTree_->parentWidget()->contentsRect().width()) {
        QVERIFY(QTest::qWaitFor([&window, summaryWidth]() {
            return window.tableSummaryLabel_->contentsRect().width() >= summaryWidth;
        }, 1000));
    }
    for (const QLabel* label : {window.processScopeLabel_, window.tableSummaryLabel_}) {
        if (label->wordWrap()) {
            QVERIFY2(QTest::qWaitFor([label]() {
                return label->height() >= label->heightForWidth(label->width());
            }, 1000), qPrintable(QStringLiteral("%1: %2x%3 available, %4px height required")
                                     .arg(label->text()).arg(label->width()).arg(label->height())
                                     .arg(label->heightForWidth(label->width()))));
        } else {
            QVERIFY2(label->contentsRect().width() >= label->fontMetrics().horizontalAdvance(label->text()),
                     qPrintable(label->text()));
            QVERIFY2(label->height() >= label->sizeHint().height(), qPrintable(label->text()));
        }
    }
    const auto* chart = window.memoryChart_;
    auto* metricWidget = window.memoryDiskValue_->parentWidget();
    QVERIFY(metricWidget != nullptr);
    const auto overviewLayoutReady = [chart, metricWidget]() {
        return QRectF(chart->rect()).contains(chart->chartRect())
            && metricWidget->geometry().top() - chart->geometry().bottom() >= 8;
    };
    auto* scroll = window.findChild<QScrollArea*>(QStringLiteral("overviewScroll"));
    QVERIFY(scroll != nullptr);
    auto* processScroll = window.findChild<QScrollArea*>(QStringLiteral("processScroll"));
    QVERIFY(processScroll != nullptr);
    if (!largeFont) {
        QVERIFY2(QTest::qWaitFor([processScroll]() {
            return processScroll->verticalScrollBar()->maximum() == 0;
        }, 1000), "Common font sizes must retain a usable process page without outer scrolling.");
    }
    QVERIFY2(waitForStableOverview(scroll, overviewLayoutReady),
             "The centered ring and the /tmp metric must have room between them.");
    if (!largeFont) {
        const auto* overviewLayout = qobject_cast<const QVBoxLayout*>(scroll->widget()->layout());
        QVERIFY(overviewLayout != nullptr);
        QVERIFY2(overviewLayout->spacing() >= 8 && overviewLayout->spacing() <= 24,
                 qPrintable(QStringLiteral("The overview should keep bounded gaps between its main sections: %1px")
                                .arg(overviewLayout->spacing())));
        const auto* metricsLayout = overviewLayout->itemAt(2)->layout();
        QVERIFY(metricsLayout != nullptr);
        QVERIFY2(metricsLayout->spacing() >= 10 && metricsLayout->spacing() <= 22,
                 qPrintable(QStringLiteral("The sidebar metrics should have bounded gaps between rows: %1px")
                                .arg(metricsLayout->spacing())));
    }
    const auto* physicalCaption = window.findChild<QLabel*>(QStringLiteral("physicalMemoryCaption"));
    QVERIFY(physicalCaption == nullptr);
    QVERIFY(window.physicalProgress_->isHidden());
    if (largeFont && !screenshotRoot.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshotRoot));
        QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
            QStringLiteral("overview-%1-large-font.png").arg(dark ? QStringLiteral("dark") : QStringLiteral("light")))));
    }
    QCOMPARE(chart->palette().color(QPalette::Window), background);
    QVERIFY(chart->chartRect().width() >= 180.0);
    QVERIFY(chart->chartRect().width() <= 210.0);
    QVERIFY(QRectF(chart->rect()).contains(chart->chartRect()));
    auto* zramSwapMetric = window.findChild<QWidget*>(QStringLiteral("zramSwapMetric"));
    QVERIFY(zramSwapMetric != nullptr);
    QCOMPARE(window.swapValue_->parentWidget(), zramSwapMetric);
    QCOMPARE(window.swapDetail_->parentWidget(), zramSwapMetric);
    QCOMPARE(window.swapValue_->text(), QStringLiteral("剩余 24.0 GiB"));
    QCOMPARE(window.swapDetail_->text(), QStringLiteral("zram RAM 1.00 GiB"));
    QVERIFY(window.swapDetail_->toolTip().contains(QStringLiteral("交换已用 8.00 GiB / 32.0 GiB · 25.0%")));
    QCOMPARE(window.swapValue_->accessibleName(), QStringLiteral("zram / 交换区：剩余 24.0 GiB"));
    QVERIFY(chart->overviewMode_);
    QVERIFY(chart->legendRect().isEmpty());
    QCOMPARE(chart->chartRect().center().x(), chart->width() / 2.0);
    auto* splitter = window.findChild<QSplitter*>(QStringLiteral("mainSplitter"));
    QVERIFY(splitter != nullptr);
    QVERIFY(splitter->sizes().constFirst() <= 340);
    if (windowSize.width() <= 800) {
        QVERIFY(window.processTree_->isColumnHidden(4));
        QVERIFY(window.processTree_->isColumnHidden(5));
        if (!largeFont) {
            QCOMPARE(window.processTree_->horizontalScrollBar()->maximum(), 0);
        }
        QVERIFY(window.tableSummaryLabel_->toolTip().contains(QStringLiteral("行顺序仍依据该列")));
        window.resize(1120, windowSize.height());
        QCoreApplication::processEvents();
        QVERIFY(!window.processTree_->isColumnHidden(4));
        QVERIFY(window.processTree_->isColumnHidden(5));
        QVERIFY(window.tableSummaryLabel_->toolTip().contains(QStringLiteral("点击表头可更改排序")));
        window.resize(windowSize);
        QCoreApplication::processEvents();
        QVERIFY(window.processTree_->isColumnHidden(4));
        QVERIFY(window.processTree_->isColumnHidden(5));
        QVERIFY(window.tableSummaryLabel_->toolTip().contains(QStringLiteral("行顺序仍依据该列")));
    }
    const auto overviewFitsViewport = [&window, scroll, chart]() {
        if (scroll->verticalScrollBar()->maximum() != 0) {
            return false;
        }
        if (chart->height() < chart->heightForWidth(chart->width())) {
            return false;
        }
        for (const QWidget* item : std::array<const QWidget*, 8>{chart, window.physicalDetail_,
                                   window.memoryDiskValue_, window.memoryDiskDetail_, window.swapValue_,
                                   window.swapDetail_, window.pressureValue_, window.pressureDetail_}) {
            const QRect bounds(item->mapTo(scroll->viewport(), QPoint()), item->size());
            if (!scroll->viewport()->rect().contains(bounds)) {
                return false;
            }
            const auto* label = qobject_cast<const QLabel*>(item);
            if (label != nullptr && label->wordWrap() && label->height() < label->heightForWidth(label->width())) {
                return false;
            }
        }
        return true;
    };
    if (!largeFont) {
        QVERIFY2(waitForStableOverview(scroll, overviewFitsViewport),
                 qPrintable(QStringLiteral("The complete normal-font overview must fit without scrolling: %1px overflow, chart %2px, budget %3px, viewport %4x%5, content %6x%7")
                                .arg(scroll->verticalScrollBar()->maximum()).arg(chart->chartRect().width())
                                .arg(chart->availableHeight_).arg(scroll->viewport()->width()).arg(scroll->viewport()->height())
                                .arg(scroll->widget()->width()).arg(scroll->widget()->height())));
        for (const QSize size : {QSize(1120, 760), QSize(800, 600), windowSize}) {
            window.resize(size);
            QVERIFY2(waitForStableOverview(scroll, overviewFitsViewport),
                     "The overview must adapt in both directions when the window is resized.");
            if (size.height() == 760) {
                QVERIFY2(QTest::qWaitFor([chart, &overviewFitsViewport]() {
                    return overviewFitsViewport() && chart->chartRect().width() == 210.0;
                }, 1000), qPrintable(QStringLiteral("The ring must expand again: diameter %1, height budget %2")
                                        .arg(chart->chartRect().width()).arg(chart->availableHeight_)));
            }
        }
        QFont largerFont = savedFont;
        largerFont.setPointSize(18);
        qApp->setFont(largerFont);
        QVERIFY(waitForStableOverview(scroll, [scroll, chart, windowSize]() {
            return (windowSize.height() > 600 || scroll->verticalScrollBar()->maximum() > 0)
                && chart->height() >= chart->heightForWidth(chart->width());
        }));
        qApp->setFont(font);
        const bool restoredOverviewFits = waitForStableOverview(scroll, [&overviewFitsViewport, chart, windowSize]() {
            return overviewFitsViewport()
                && (windowSize.height() < 760 || chart->chartRect().width() == 210.0);
        });
        if (!restoredOverviewFits && !screenshotRoot.isEmpty()) {
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("overview-font-restore-%1-%2pt.png")
                    .arg(dark ? QStringLiteral("dark") : QStringLiteral("light")).arg(pointSize))));
        }
        QVERIFY2(restoredOverviewFits,
                 qPrintable(QStringLiteral("Restored %1pt: overflow %2px, viewport %3x%4, content %5x%6, chart %7x%8, budget %9px, diameter %10px, full-width height %11px")
                                .arg(pointSize).arg(scroll->verticalScrollBar()->maximum())
                                .arg(scroll->viewport()->width()).arg(scroll->viewport()->height())
                                .arg(scroll->widget()->width()).arg(scroll->widget()->height())
                                .arg(chart->width()).arg(chart->height()).arg(chart->availableHeight_)
                                .arg(chart->chartRect().width()).arg(chart->heightForWidth(scroll->maximumViewportSize().width()))));
        const int settledChartHeight = chart->height();
        const qreal settledDiameter = chart->chartRect().width();
        for (int pass = 0; pass < 4; ++pass) {
            QCoreApplication::processEvents();
            QVERIFY(overviewFitsViewport());
            QCOMPARE(chart->height(), settledChartHeight);
            QCOMPARE(chart->chartRect().width(), settledDiameter);
        }
    }
    if (largeFont) {
        scroll->ensureWidgetVisible(window.memoryDiskDetail_);
        QCoreApplication::processEvents();
        if (!screenshotRoot.isEmpty()) {
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("overview-tmp-%1-large-font.png")
                    .arg(dark ? QStringLiteral("dark") : QStringLiteral("light")))));
        }
    }
    QVERIFY2(scroll->widget()->width() <= scroll->viewport()->width(),
             "The overview content must fit the sidebar without hidden horizontal overflow.");
    for (const QLabel* label : scroll->widget()->findChildren<QLabel*>()) {
        if (!label->isVisible() || label->text().isEmpty()) {
            continue;
        }
        if (label->wordWrap()) {
            QVERIFY2(QTest::qWaitFor([label]() {
                return label->height() >= label->heightForWidth(label->width());
            }, 1000), qPrintable(QStringLiteral("%1: %2x%3 available, %4px height required")
                                     .arg(label->text()).arg(label->width()).arg(label->height())
                                     .arg(label->heightForWidth(label->width()))));
        } else {
            QVERIFY2(label->contentsRect().width() >= label->fontMetrics().horizontalAdvance(label->text()),
                     qPrintable(QStringLiteral("%1: width %2, required %3, hint %4, minimum %5")
                                    .arg(label->text()).arg(label->contentsRect().width())
                                    .arg(label->fontMetrics().horizontalAdvance(label->text()))
                                    .arg(label->sizeHint().width()).arg(label->minimumSizeHint().width())));
        }
    }
    scroll->ensureWidgetVisible(window.pressureDetail_);
    QCoreApplication::processEvents();
    QVERIFY(window.pressureDetail_->mapTo(scroll->viewport(), QPoint(0, window.pressureDetail_->height())).y()
            <= scroll->viewport()->height());
    scroll->verticalScrollBar()->setValue(0);
    if (largeFont) {
        scroll->ensureWidgetVisible(window.memoryDiskValue_->parentWidget(), 0, 0);
    }
    QCoreApplication::processEvents();
    QVERIFY(waitForStableOverview(scroll, overviewLayoutReady));
    const QRect normalDiskValueBounds(window.memoryDiskValue_->mapTo(scroll->viewport(), QPoint()),
                                      window.memoryDiskValue_->size());
    const QRect normalDiskDetailBounds(window.memoryDiskDetail_->mapTo(scroll->viewport(), QPoint()),
                                       window.memoryDiskDetail_->size());
    QVERIFY2(scroll->viewport()->rect().contains(normalDiskValueBounds),
             "The /tmp usage percentage should remain visible in the overview at the minimum window size.");
    QVERIFY2(scroll->viewport()->rect().contains(normalDiskDetailBounds),
             "The /tmp usage details should remain visible in the overview at the minimum window size.");
    const QPixmap rendered = window.grab();
    QVERIFY(!rendered.isNull());
    if (!screenshotRoot.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshotRoot));
        const QString filename = QStringLiteral("overview-%1-%2x%3%4.png")
                                     .arg(dark ? QStringLiteral("dark") : QStringLiteral("light"))
                                     .arg(windowSize.width()).arg(windowSize.height())
                                     .arg(screenshotSuffix);
        QVERIFY(rendered.save(QDir(screenshotRoot).filePath(filename)));
    }

    for (QLabel* label : {window.swapValue_, window.swapDetail_}) {
        QVERIFY2(QTest::qWaitFor([scroll, label]() {
            scroll->ensureWidgetVisible(label, 0, 0);
            const QRect bounds(label->mapTo(scroll->viewport(), QPoint()), label->size());
            return scroll->viewport()->rect().contains(bounds)
                && (!label->wordWrap() || label->height() >= label->heightForWidth(label->width()));
        }, 1000), qPrintable(label->text()));
    }
    if (!screenshotRoot.isEmpty()) {
        const QString filename = QStringLiteral("overview-zram-swap-%1-%2x%3%4.png")
                                     .arg(dark ? QStringLiteral("dark") : QStringLiteral("light"))
                                     .arg(windowSize.width()).arg(windowSize.height())
                                     .arg(screenshotSuffix);
        QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(filename)));
    }
    scroll->verticalScrollBar()->setValue(0);

    const int normalChartHeight = chart->height();
    const int normalScrollRange = scroll->verticalScrollBar()->maximum();
    snapshot.memoryAvailableBytes = 256 * kMiB;
    snapshot.memoryUsedBytes = snapshot.memoryTotalBytes - snapshot.memoryAvailableBytes;
    snapshot.swapFreeBytes = 64 * kMiB;
    snapshot.swapUsedBytes = snapshot.swapTotalBytes - snapshot.swapFreeBytes;
    snapshot.memoryPressureSomeAvg10 = 28.0;
    snapshot.memoryPressureFullAvg10 = 12.0;
    const auto normalSnapshot = window.latestSnapshot_;
    window.applySnapshot(snapshot);
    QCoreApplication::processEvents();
    QVERIFY(window.memoryNotice_->isVisible());
    const bool warningReadable = waitForStableOverview(scroll, [&window, &overviewLayoutReady]() {
        return overviewLayoutReady() && window.memoryNotice_->isVisible()
            && window.memoryNotice_->height() >= window.memoryNotice_->sizeHint().height();
    });
    QStringList warningLayoutProblems;
    if (!warningReadable) {
        for (const auto* label : scroll->widget()->findChildren<QLabel*>()) {
            if (!label->isVisible() || label->text().isEmpty()) {
                continue;
            }
            const int requiredHeight = label->wordWrap()
                ? label->heightForWidth(label->width()) : label->sizeHint().height();
            if (label->height() < requiredHeight) {
                warningLayoutProblems.append(QStringLiteral("%1: height %2, required %3")
                                                 .arg(label->text()).arg(label->height()).arg(requiredHeight));
            }
            for (const QWidget* ancestor = label->parentWidget(); ancestor != nullptr;
                 ancestor = ancestor->parentWidget()) {
                const QRect bounds(label->mapTo(ancestor, QPoint()), label->size());
                if (!ancestor->rect().contains(bounds)) {
                    warningLayoutProblems.append(QStringLiteral("%1: bounds %2,%3 %4x%5 outside %6 %7x%8")
                                                     .arg(label->text()).arg(bounds.x()).arg(bounds.y())
                                                     .arg(bounds.width()).arg(bounds.height())
                                                     .arg(ancestor->objectName()).arg(ancestor->width())
                                                     .arg(ancestor->height()));
                }
                if (ancestor == scroll->widget()) {
                    break;
                }
            }
        }
        if (!screenshotRoot.isEmpty()) {
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(QStringLiteral("overview-warning-layout-failure.png"))));
        }
    }
    QVERIFY2(warningReadable, qPrintable(QStringLiteral("The warning must remain readable: height %1px, required %2px; %3")
                        .arg(window.memoryNotice_->height()).arg(window.memoryNotice_->sizeHint().height())
                        .arg(warningLayoutProblems.join(QStringLiteral("; ")))));
    if (!largeFont) {
        QVERIFY2(waitForStableOverview(scroll, overviewFitsViewport),
                 qPrintable(QStringLiteral("Warnings must not hide the sidebar metrics: overflow %1px, viewport %2x%3, chart %4px, budget %5px, notice %6px")
                                .arg(scroll->verticalScrollBar()->maximum())
                                .arg(scroll->viewport()->width()).arg(scroll->viewport()->height())
                                .arg(chart->height()).arg(chart->availableHeight_)
                                .arg(window.memoryNotice_->height())));
    }
    scroll->verticalScrollBar()->setValue(0);
    QCoreApplication::processEvents();
    const QRect noticeBounds(window.memoryNotice_->mapTo(&window, QPoint()), window.memoryNotice_->size());
    QVERIFY(window.rect().contains(noticeBounds));
    QVERIFY(window.memoryNotice_->height() >= window.memoryNotice_->sizeHint().height());
    auto* overviewScroll = window.findChild<QScrollArea*>(QStringLiteral("overviewScroll"));
    QVERIFY(overviewScroll != nullptr);
    QVERIFY(overviewScroll->widget() != nullptr);
    QVERIFY(overviewScroll->widget()->isAncestorOf(window.memoryNotice_));
    QVERIFY(splitter->widget(0)->isVisible());
    overviewScroll->verticalScrollBar()->setValue(0);
    overviewScroll->ensureWidgetVisible(window.memoryDiskValue_->parentWidget(), 0, 0);
    QCoreApplication::processEvents();
    const QRect diskValueBounds(window.memoryDiskValue_->mapTo(overviewScroll->viewport(), QPoint()),
                                window.memoryDiskValue_->size());
    QVERIFY2(overviewScroll->viewport()->rect().contains(diskValueBounds),
             qPrintable(QStringLiteral("The /tmp usage percentage should remain visible: scroll %1/%2, viewport %3x%4, bounds %5,%6 %7x%8, widget %9x%10, notice %11x%12, protection %13x%14, actions %15x%16")
                            .arg(overviewScroll->verticalScrollBar()->value())
                            .arg(overviewScroll->verticalScrollBar()->maximum())
                            .arg(overviewScroll->viewport()->width()).arg(overviewScroll->viewport()->height())
                            .arg(diskValueBounds.x()).arg(diskValueBounds.y())
                            .arg(diskValueBounds.width()).arg(diskValueBounds.height())
                            .arg(overviewScroll->widget()->width()).arg(overviewScroll->widget()->height())
                            .arg(window.memoryNotice_->width()).arg(window.memoryNotice_->height())
                            .arg(window.protectionSettingsButton_->width()).arg(window.protectionSettingsButton_->height())
                            .arg(window.protectionSettingsButton_->parentWidget()->width())
                            .arg(window.protectionSettingsButton_->parentWidget()->height())));
    if (!screenshotRoot.isEmpty()) {
        const QString filename = QStringLiteral("high-pressure-%1-%2x%3%4.png")
                                     .arg(dark ? QStringLiteral("dark") : QStringLiteral("light"))
                                     .arg(windowSize.width()).arg(windowSize.height())
                                     .arg(screenshotSuffix);
        QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(filename)));
    }
    const int processWidth = window.processTree_->width();
    QTest::keyClick(&window, Qt::Key_B, Qt::ControlModifier);
    QCoreApplication::processEvents();
    QVERIFY(window.memoryNotice_->isVisible());
    QVERIFY(splitter->widget(0)->isVisible());
    QVERIFY(window.processTree_->width() <= processWidth + 2);
    if (!screenshotRoot.isEmpty()) {
        const QString filename = QStringLiteral("high-pressure-wide-%1-%2x%3%4.png")
                                     .arg(dark ? QStringLiteral("dark") : QStringLiteral("light"))
                                     .arg(windowSize.width()).arg(windowSize.height())
                                     .arg(screenshotSuffix);
        QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(filename)));
    }

    snapshot.tmpPathUsage.availableBytes = 2 * kMiB;
    snapshot.tmpPathUsage.usedBytes = snapshot.tmpPathUsage.totalBytes - snapshot.tmpPathUsage.availableBytes;
    window.applySnapshot(snapshot);
    QCoreApplication::processEvents();
    QVERIFY(window.memoryNoticeDetails_.contains(QStringLiteral("/tmp 余量偏低")));
    QCOMPARE(window.memoryNotice_->text(), QStringLiteral("告警 · 4"));
    if (!largeFont) {
        QVERIFY2(waitForStableOverview(scroll, overviewFitsViewport),
                 "All four warnings must fit without scrolling away the core metrics.");
        auto process = snapshot.processes.constFirst();
        for (int attempt = 0; attempt < 5; ++attempt) {
            process.pid = 2000 + attempt;
            window.recordAbnormalProtectionAttempt(process, kGiB, attempt == 0, false,
                                                   QStringLiteral("synthetic identity mismatch"));
        }
        const bool warningsAndHistoryFit = waitForStableOverview(scroll, overviewFitsViewport);
        if (!warningsAndHistoryFit && !screenshotRoot.isEmpty()) {
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(
                QStringLiteral("overview-history-overflow-%1-%2pt.png")
                    .arg(dark ? QStringLiteral("dark") : QStringLiteral("light")).arg(pointSize))));
        }
        QVERIFY2(warningsAndHistoryFit,
                 qPrintable(QStringLiteral("Warnings and five protection records must not make the overview scroll: %1px overflow")
                                .arg(scroll->verticalScrollBar()->maximum())));
        QVERIFY(window.protectionHistoryButton_->isVisible());
        const QRect historyBounds(window.protectionHistoryButton_->mapTo(scroll->viewport(), QPoint()),
                                  window.protectionHistoryButton_->size());
        QVERIFY(scroll->viewport()->rect().contains(historyBounds));
    }
    QVERIFY2(waitForStableOverview(scroll, overviewLayoutReady),
             qPrintable(QStringLiteral("memory chart bottom %1 overlaps /tmp metric top %2")
                            .arg(chart->geometry().bottom()).arg(metricWidget->geometry().top())));
    for (QWidget* item : std::array<QWidget*, 3>{window.memoryNotice_, window.memoryDiskValue_, window.memoryDiskDetail_}) {
        QVERIFY2(QTest::qWaitFor([overviewScroll, metricWidget, item, &window]() {
            overviewScroll->ensureWidgetVisible(item == window.memoryNotice_ ? item : metricWidget, 0, 0);
            const QRect bounds(item->mapTo(overviewScroll->viewport(), QPoint()), item->size());
            const auto* label = qobject_cast<QLabel*>(item);
            return overviewScroll->viewport()->rect().contains(bounds)
                && (label == nullptr || !label->wordWrap() || label->height() >= label->heightForWidth(label->width()));
        }, 1000), qPrintable(item->accessibleName()));
        if (!largeFont) {
            QVERIFY(waitForStableOverview(scroll, overviewFitsViewport));
        }
        if (!screenshotRoot.isEmpty() && item != window.memoryDiskValue_) {
            const QString filename = QStringLiteral("tmp-pressure-%1-%2-%3x%4%5.png")
                                         .arg(item == window.memoryNotice_ ? QStringLiteral("notice")
                                                                          : QStringLiteral("usage"),
                                              dark ? QStringLiteral("dark") : QStringLiteral("light"))
                                         .arg(windowSize.width()).arg(windowSize.height())
                                         .arg(screenshotSuffix);
            QVERIFY(window.grab().save(QDir(screenshotRoot).filePath(filename)));
        }
    }
    window.protectionHistoryButton_->hide();
    window.applySnapshot(normalSnapshot);
    QVERIFY(window.memoryNotice_->isHidden());
    if (!largeFont) {
        QVERIFY2(waitForStableOverview(scroll, [&overviewFitsViewport, chart, windowSize]() {
            return overviewFitsViewport()
                && (windowSize.height() < 760 || chart->chartRect().width() == 210.0);
        }), "Clearing the warning must restore the complete overview and ring size.");
    }
    QVERIFY2(waitForStableOverview(scroll, [scroll, chart, normalChartHeight, normalScrollRange]() {
        return chart->height() == normalChartHeight
            && scroll->verticalScrollBar()->maximum() == normalScrollRange;
    }), "Clearing the warning must restore the original layout at large fonts too.");
    for (int sample = 0; sample < 3; ++sample) {
        window.applySnapshot(normalSnapshot);
        QCoreApplication::processEvents();
        QCOMPARE(chart->height(), normalChartHeight);
        QCOMPARE(scroll->verticalScrollBar()->maximum(), normalScrollRange);
    }
}
