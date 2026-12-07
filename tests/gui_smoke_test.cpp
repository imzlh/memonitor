#include "gui_smoke_test.h"

#include "main_window.h"

#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QTimer>
#include <QtTest/QTest>

void GuiSmokeTest::init()
{
    settingsDirectory_ = std::make_unique<QTemporaryDir>();
    QVERIFY(settingsDirectory_->isValid());
    originalSettingsFormat_ = QSettings::defaultFormat();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    const QString settingsRoot = QDir::cleanPath(settingsDirectory_->path()) + QDir::separator();
    for (const QSettings::Format format : {QSettings::NativeFormat, QSettings::IniFormat}) {
        QSettings::setPath(format, QSettings::UserScope, settingsDirectory_->path());
        QSettings::setPath(format, QSettings::SystemScope,
                           settingsDirectory_->filePath(QStringLiteral("system")));
        for (const QSettings::Scope scope : {QSettings::UserScope, QSettings::SystemScope}) {
            const QSettings scopedSettings(format, scope, QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
            QVERIFY2(QDir::cleanPath(scopedSettings.fileName()).startsWith(settingsRoot),
                     qPrintable(scopedSettings.fileName()));
        }
    }
    QSettings savedSettings(QStringLiteral("MemMonitor"), QStringLiteral("MemMonitor"));
    QCOMPARE(savedSettings.format(), QSettings::NativeFormat);
    QVERIFY2(QDir::cleanPath(savedSettings.fileName()).startsWith(settingsRoot),
             qPrintable(savedSettings.fileName()));
    savedSettings.clear();
    savedSettings.setValue(QStringLiteral("notificationsEnabled"), false);
    savedSettings.setValue(QStringLiteral("closeToTray"), false);
    savedSettings.sync();
    QCOMPARE(savedSettings.status(), QSettings::NoError);
}

void GuiSmokeTest::cleanup()
{
    QSettings::setDefaultFormat(originalSettingsFormat_);
    settingsDirectory_.reset();
}

void GuiSmokeTest::stopAutomaticRefresh(memonitor::MainWindow& window)
{
    window.refreshTimer_->stop();
    if (window.refreshWatcher_->isRunning()) {
        window.refreshWatcher_->waitForFinished();
    }
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    window.refreshTimer_->stop();
    window.processTreeIdleTimer_->stop();
    window.processTreeUpdatePending_ = false;
    window.notificationsEnabled_ = false;
    window.windows_.clear();
}

QTEST_MAIN(GuiSmokeTest)
