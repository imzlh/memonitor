#include <QObject>
#include <QString>
#include <QtGlobal>
#include <QVector>

#include <functional>

#include "window_tracker.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusVirtualObject>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>
#include <QtTest/QTest>

#include <memory>
#include <utility>

namespace {

struct WindowUpdateEndpoint {
    QString service;
    QString path;
    QString interface;
    QString method;
    QVariantList arguments;
};

struct ScriptRequest {
    int id = 0;
    QString name;
    QString filePath;
    QByteArray source;
    WindowUpdateEndpoint endpoint;
    WindowUpdateEndpoint heartbeatEndpoint;
    QDBusMessage loadMessage;
    QDBusMessage runMessage;
    bool loadReplied = false;
    bool runRequested = false;
    bool runReplied = false;
};

class FakeKWin final : public QDBusVirtualObject {
public:
    explicit FakeKWin(const QString& connectionName)
        : connectionName_(connectionName)
        , bus_(QDBusConnection::connectToBus(QDBusConnection::SessionBus, connectionName))
    {
    }

    ~FakeKWin() override
    {
        bus_.unregisterObject(QStringLiteral("/Scripting"), QDBusConnection::UnregisterTree);
        if (registered_) {
            bus_.unregisterService(QStringLiteral("org.kde.KWin"));
        }
        QDBusConnection::disconnectFromBus(connectionName_);
    }

    bool start()
    {
        if (!bus_.isConnected() || !bus_.registerService(QStringLiteral("org.kde.KWin"))) {
            return false;
        }
        registered_ = true;
        return bus_.registerVirtualObject(QStringLiteral("/Scripting"), this, QDBusConnection::SubPath);
    }

    QString introspect(const QString& path) const override
    {
        if (path == QStringLiteral("/Scripting")) {
            return QStringLiteral(
                "<node><interface name=\"org.kde.kwin.Scripting\">"
                "<method name=\"loadScript\"><arg type=\"s\" direction=\"in\"/>"
                "<arg type=\"s\" direction=\"in\"/><arg type=\"i\" direction=\"out\"/></method>"
                "<method name=\"unloadScript\"><arg type=\"s\" direction=\"in\"/>"
                "<arg type=\"b\" direction=\"out\"/></method></interface></node>");
        }
        return QStringLiteral("<node><interface name=\"org.kde.kwin.Script\">"
                              "<method name=\"run\"/></interface></node>");
    }

    bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override
    {
        if (message.path() == QStringLiteral("/Scripting")
            && message.interface() == QStringLiteral("org.kde.kwin.Scripting")) {
            if (message.member() == QStringLiteral("loadScript") && message.arguments().size() == 2) {
                ScriptRequest script;
                script.id = static_cast<int>(scripts.size()) + 1;
                script.filePath = message.arguments().at(0).toString();
                script.name = message.arguments().at(1).toString();
                script.loadMessage = message;
                QFile scriptFile(script.filePath);
                if (scriptFile.open(QIODevice::ReadOnly)) {
                    script.source = scriptFile.readAll();
                }
                if (!readEndpoint(QString::fromUtf8(script.source), QStringLiteral("update"), script.endpoint)
                    || !readEndpoint(QString::fromUtf8(script.source), QStringLiteral("heartbeat"), script.heartbeatEndpoint)) {
                    error = QStringLiteral("Could not extract the actual script callback endpoint");
                    connection.send(message.createErrorReply(QDBusError::InvalidArgs, error));
                    return true;
                }
                message.setDelayedReply(true);
                scripts.push_back(std::move(script));
                if (delayNextLoad) {
                    delayNextLoad = false;
                } else {
                    replyToLoad(scripts.size() - 1);
                }
                return true;
            }
            if (message.member() == QStringLiteral("unloadScript") && message.arguments().size() == 1) {
                unloadedNames.push_back(message.arguments().constFirst().toString());
                connection.send(message.createReply(QVariantList{QVariant(true)}));
                return true;
            }
        }
        if (message.interface() == QStringLiteral("org.kde.kwin.Script")
            && message.member() == QStringLiteral("run")) {
            for (qsizetype index = 0; index < scripts.size(); ++index) {
                ScriptRequest& script = scripts[index];
                if (message.path() != QStringLiteral("/Scripting/Script%1").arg(script.id)) {
                    continue;
                }
                message.setDelayedReply(true);
                script.runRequested = true;
                script.runMessage = message;
                if (delayNextRun) {
                    delayNextRun = false;
                } else {
                    replyToRun(index);
                }
                return true;
            }
        }
        return false;
    }

    void replyToLoad(qsizetype index)
    {
        ScriptRequest& script = scripts[index];
        if (!script.loadReplied) {
            script.loadReplied = true;
            bus_.send(script.loadMessage.createReply(QVariantList{QVariant(script.id)}));
        }
    }

    void replyToRun(qsizetype index)
    {
        ScriptRequest& script = scripts[index];
        if (script.runRequested && !script.runReplied) {
            script.runReplied = true;
            bus_.send(script.runMessage.createReply());
        }
    }

    QDBusPendingCall publish(qsizetype index, const QString& title)
    {
        QJsonObject window;
        window.insert(QStringLiteral("pid"), 12345);
        window.insert(QStringLiteral("title"), title);
        window.insert(QStringLiteral("appId"), QStringLiteral("window-tracker-fixture"));
        const QJsonArray windows{window};
        return publishJson(index, QString::fromUtf8(QJsonDocument(windows).toJson(QJsonDocument::Compact)));
    }

    QDBusPendingCall publishJson(qsizetype index, const QString& json)
    {
        const WindowUpdateEndpoint& endpoint = scripts.at(index).endpoint;
        QVariantList arguments = endpoint.arguments;
        arguments.push_back(json);
        QDBusMessage message = QDBusMessage::createMethodCall(endpoint.service, endpoint.path,
                                                             endpoint.interface, endpoint.method);
        message.setArguments(arguments);
        return bus_.asyncCall(message, 1000);
    }

    QDBusPendingCall heartbeat(qsizetype index)
    {
        const WindowUpdateEndpoint& endpoint = scripts.at(index).heartbeatEndpoint;
        QDBusMessage message = QDBusMessage::createMethodCall(endpoint.service, endpoint.path,
                                                             endpoint.interface, endpoint.method);
        message.setArguments(endpoint.arguments);
        return bus_.asyncCall(message, 1000);
    }

    QVector<ScriptRequest> scripts;
    QStringList unloadedNames;
    QString error;
    bool delayNextLoad = false;
    bool delayNextRun = false;

private:
    static bool readEndpoint(const QString& script, const QString& method, WindowUpdateEndpoint& endpoint)
    {
        const QRegularExpression callback(QStringLiteral(
            "callDBus\\s*\\(\\s*((?:\"(?:\\\\.|[^\"\\\\])*\"\\s*,\\s*){3}\"%1\")\\s*%2")
                .arg(QRegularExpression::escape(method), method == QStringLiteral("update")
                    ? QStringLiteral(",\\s*JSON\\.stringify\\(windows\\)") : QStringLiteral(",\\s*acknowledgeReply\\s*\\)")));
        const QRegularExpressionMatch match = callback.match(script);
        if (!match.hasMatch()) {
            return false;
        }
        const QString encodedArguments = match.captured(1).trimmed();
        const QJsonDocument decoded = QJsonDocument::fromJson(
            QByteArray("[") + encodedArguments.toUtf8() + QByteArray("]"));
        if (!decoded.isArray() || decoded.array().size() < 4) {
            return false;
        }
        const QJsonArray arguments = decoded.array();
        for (const QJsonValue& argument : arguments) {
            if (!argument.isString()) {
                return false;
            }
        }
        endpoint.service = arguments.at(0).toString();
        endpoint.path = arguments.at(1).toString();
        endpoint.interface = arguments.at(2).toString();
        endpoint.method = arguments.at(3).toString();
        for (qsizetype index = 4; index < arguments.size(); ++index) {
            endpoint.arguments.push_back(arguments.at(index).toString());
        }
        return !endpoint.service.isEmpty() && !endpoint.path.isEmpty()
            && !endpoint.interface.isEmpty() && !endpoint.method.isEmpty();
    }

    QString connectionName_;
    QDBusConnection bus_;
    bool registered_ = false;
};

} // namespace

class WindowTrackerTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        if (qEnvironmentVariable("MEMONITOR_TEST_WINDOW_TRACKER_BUS") != QStringLiteral("1")) {
            QSKIP("Run only under a private dbus-run-session with MEMONITOR_TEST_WINDOW_TRACKER_BUS=1");
        }
    }

    void init()
    {
        const QString connectionName = QStringLiteral("memonitor-fake-kwin-%1")
                                           .arg(QUuid::createUuid().toString(QUuid::Id128));
        kwin_ = std::make_unique<FakeKWin>(connectionName);
        QVERIFY2(kwin_->start(), "Could not register fake KWin on the private test bus");
    }

    void cleanup()
    {
        kwin_.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    void untitledWindowsRemainTracked_data()
    {
        QTest::addColumn<QString>("title");
        QTest::newRow("empty") << QStringLiteral("");
        QTest::newRow("whitespace") << QStringLiteral(" \t ");
    }

    void untitledWindowsRemainTracked()
    {
        QFETCH(QString, title);
        QVector<QVector<memonitor::WindowInfo>> updates;
        memonitor::WindowTracker tracker([&updates](QVector<memonitor::WindowInfo> windows) {
            updates.push_back(std::move(windows));
        });
        QVERIFY(QTest::qWaitFor([this]() { return kwin_->scripts.size() == 1; }, 1000));
        QVERIFY2(kwin_->error.isEmpty(), qPrintable(kwin_->error));
        QVERIFY(QTest::qWaitFor([&tracker]() { return tracker.scriptLoaded_; }, 1000));

        QDBusPendingCallWatcher update(kwin_->publish(0, title));
        QVERIFY(QTest::qWaitFor([&update]() { return update.isFinished(); }, 1000));
        QVERIFY(!update.isError());
        QCOMPARE(updates.size(), qsizetype(1));
        QCOMPARE(updates.constFirst().size(), qsizetype(1));
        QCOMPARE(updates.constFirst().constFirst().pid, qint64(12345));
        QVERIFY(updates.constFirst().constFirst().title.isEmpty());
        QCOMPARE(updates.constFirst().constFirst().appId, QStringLiteral("window-tracker-fixture"));
        QVERIFY(tracker.isAvailable());

        const QByteArray& script = kwin_->scripts.constFirst().source;
        QVERIFY(script.contains("!window || window.pid <= 0 || window.skipTaskbar)"));
        QVERIFY(script.contains("title: stringifyWindowValue(window.caption)"));
    }

    void heartbeatsKeepAcceptedWindowsWithoutDispatchingUpdates()
    {
        QVector<QVector<memonitor::WindowInfo>> updates;
        memonitor::WindowTracker tracker([&updates](QVector<memonitor::WindowInfo> windows) {
            updates.push_back(std::move(windows));
        });
        QVERIFY(QTest::qWaitFor([this]() { return kwin_->scripts.size() == 1; }, 1000));
        QVERIFY2(kwin_->error.isEmpty(), qPrintable(kwin_->error));
        QVERIFY(QTest::qWaitFor([&tracker]() { return tracker.scriptLoaded_; }, 1000));

        tracker.updateTimer_->start(2000);
        QDBusPendingCallWatcher initialHeartbeat(kwin_->heartbeat(0));
        QVERIFY(QTest::qWaitFor([&initialHeartbeat]() { return initialHeartbeat.isFinished(); }, 1000));
        QVERIFY(!initialHeartbeat.isError());
        QCOMPARE(tracker.updateTimer_->interval(), 2000);
        QVERIFY(!tracker.updateReceived_);
        QVERIFY(!tracker.isAvailable());
        QVERIFY(updates.isEmpty());

        QDBusPendingCallWatcher invalidUpdate(kwin_->publishJson(0, QStringLiteral("{")));
        QVERIFY(QTest::qWaitFor([&invalidUpdate]() { return invalidUpdate.isFinished(); }, 1000));
        QVERIFY(invalidUpdate.isError());
        QCOMPARE(tracker.updateTimer_->interval(), 2000);
        QVERIFY(!tracker.updateReceived_);
        QVERIFY(!tracker.isAvailable());
        QVERIFY(updates.isEmpty());

        QDBusPendingCallWatcher firstUpdate(kwin_->publish(0, QStringLiteral("first accepted window")));
        QVERIFY(QTest::qWaitFor([&firstUpdate]() { return firstUpdate.isFinished(); }, 1000));
        QVERIFY(!firstUpdate.isError());
        QCOMPARE(updates.size(), qsizetype(1));
        QVERIFY(tracker.isAvailable());
        for (int heartbeatIndex = 0; heartbeatIndex < 3; ++heartbeatIndex) {
            tracker.updateTimer_->start(500);
            QDBusPendingCallWatcher heartbeat(kwin_->heartbeat(0));
            QVERIFY(QTest::qWaitFor([&heartbeat]() { return heartbeat.isFinished(); }, 1000));
            QVERIFY(!heartbeat.isError());
            QVERIFY(tracker.updateTimer_->remainingTime() > 1000);
            QCOMPARE(updates.size(), qsizetype(1));
            QCOMPARE(updates.constFirst().constFirst().title, QStringLiteral("first accepted window"));
            QVERIFY(tracker.isAvailable());
        }

        QDBusPendingCallWatcher changedUpdate(kwin_->publish(0, QStringLiteral("changed window")));
        QVERIFY(QTest::qWaitFor([&changedUpdate]() { return changedUpdate.isFinished(); }, 1000));
        QVERIFY(!changedUpdate.isError());
        QCOMPARE(updates.size(), qsizetype(2));
        QCOMPARE(updates.constLast().constFirst().title, QStringLiteral("changed window"));

        tracker.updateTimer_->start(0);
        QVERIFY(QTest::qWaitFor([&tracker]() { return !tracker.loadRequested_; }, 1000));
        tracker.retryTimer_->stop();
        QVERIFY(!tracker.isAvailable());
        QCOMPARE(updates.size(), qsizetype(3));
        QVERIFY(updates.constLast().isEmpty());
    }

    void previousAttemptUpdatesCannotRestoreFailedTracking()
    {
        QVector<QVector<memonitor::WindowInfo>> updates;
        memonitor::WindowTracker tracker([&updates](QVector<memonitor::WindowInfo> windows) {
            updates.push_back(std::move(windows));
        });
        QVERIFY(QTest::qWaitFor([this]() { return kwin_->scripts.size() == 1; }, 1000));
        QVERIFY2(kwin_->error.isEmpty(), qPrintable(kwin_->error));
        QVERIFY(QTest::qWaitFor([&tracker]() { return tracker.scriptLoaded_; }, 1000));
        QDBusPendingCallWatcher firstUpdate(kwin_->publish(0, QStringLiteral("first attempt")));
        QVERIFY(QTest::qWaitFor([&firstUpdate]() { return firstUpdate.isFinished(); }, 1000));
        QVERIFY(!firstUpdate.isError());
        QCOMPARE(updates.size(), qsizetype(1));
        QVERIFY(tracker.isAvailable());

        tracker.failSetup(tracker.attempt_, QStringLiteral("fixture stopped receiving updates"));
        tracker.retryTimer_->stop();
        QCOMPARE(updates.size(), qsizetype(2));
        QVERIFY(updates.constLast().isEmpty());
        QVERIFY(!tracker.isAvailable());
        tracker.beginSetup();
        QVERIFY(QTest::qWaitFor([this]() { return kwin_->scripts.size() == 2; }, 1000));
        QVERIFY(QTest::qWaitFor([&tracker]() { return tracker.scriptLoaded_; }, 1000));
        QVERIFY(!tracker.isAvailable());

        QDBusPendingCallWatcher staleUpdate(kwin_->publish(0, QStringLiteral("stale first attempt")));
        QVERIFY(QTest::qWaitFor([&staleUpdate]() { return staleUpdate.isFinished(); }, 1000));
        QCOMPARE(updates.size(), qsizetype(2));
        QVERIFY(!tracker.updateReceived_);
        QVERIFY(!tracker.isAvailable());

        QDBusPendingCallWatcher staleHeartbeat(kwin_->heartbeat(0));
        QVERIFY(QTest::qWaitFor([&staleHeartbeat]() { return staleHeartbeat.isFinished(); }, 1000));
        QCOMPARE(updates.size(), qsizetype(2));
        QVERIFY(!tracker.updateReceived_);
        QVERIFY(!tracker.isAvailable());

        QDBusPendingCallWatcher currentUpdate(kwin_->publish(1, QStringLiteral("current second attempt")));
        QVERIFY(QTest::qWaitFor([&currentUpdate]() { return currentUpdate.isFinished(); }, 1000));
        QVERIFY(!currentUpdate.isError());
        QCOMPARE(updates.size(), qsizetype(3));
        QCOMPARE(updates.constLast().size(), qsizetype(1));
        QCOMPARE(updates.constLast().constFirst().title, QStringLiteral("current second attempt"));
        QVERIFY(tracker.isAvailable());
    }

    void invalidatedAttemptRejectsLateReplies_data()
    {
        QTest::addColumn<bool>("delayLoad");
        QTest::newRow("load-reply") << true;
        QTest::newRow("run-reply") << false;
    }

    void invalidatedAttemptRejectsLateReplies()
    {
        QFETCH(bool, delayLoad);
        kwin_->delayNextLoad = delayLoad;
        kwin_->delayNextRun = !delayLoad;
        QVector<QVector<memonitor::WindowInfo>> updates;
        memonitor::WindowTracker tracker([&updates](QVector<memonitor::WindowInfo> windows) {
            updates.push_back(std::move(windows));
        });
        QVERIFY(QTest::qWaitFor([this]() { return kwin_->scripts.size() == 1; }, 1000));
        if (!delayLoad) {
            QVERIFY(QTest::qWaitFor([this]() { return kwin_->scripts.constFirst().runRequested; }, 1000));
        }
        const QString name = kwin_->scripts.constFirst().name;
        tracker.failSetup(tracker.attempt_, QStringLiteral("fixture invalidated pending setup"));
        tracker.retryTimer_->stop();
        QCOMPARE(updates.size(), qsizetype(1));
        QVERIFY(updates.constFirst().isEmpty());
        if (delayLoad) {
            kwin_->replyToLoad(0);
        } else {
            kwin_->replyToRun(0);
        }
        QVERIFY(QTest::qWaitFor([this, &name]() { return kwin_->unloadedNames.count(name) >= 2; }, 1000));
        QVERIFY(!tracker.loadRequested_);
        QVERIFY(!tracker.scriptLoaded_);
        QVERIFY(!tracker.updateReceived_);
        QVERIFY(!tracker.updateTimer_->isActive());
        QVERIFY(!tracker.isAvailable());
        QCOMPARE(updates.size(), qsizetype(1));
        if (delayLoad) {
            QVERIFY(!kwin_->scripts.constFirst().runRequested);
        }
    }

    void destroyedTrackerDiscardsLateReplies_data()
    {
        QTest::addColumn<bool>("delayLoad");
        QTest::newRow("load-reply") << true;
        QTest::newRow("run-reply") << false;
    }

    void destroyedTrackerDiscardsLateReplies()
    {
        QFETCH(bool, delayLoad);
        kwin_->delayNextLoad = delayLoad;
        kwin_->delayNextRun = !delayLoad;
        int callbackCount = 0;
        auto tracker = std::make_unique<memonitor::WindowTracker>(
            [&callbackCount](QVector<memonitor::WindowInfo>) { ++callbackCount; });
        QVERIFY(QTest::qWaitFor([this]() { return kwin_->scripts.size() == 1; }, 1000));
        if (!delayLoad) {
            QVERIFY(QTest::qWaitFor([this]() { return kwin_->scripts.constFirst().runRequested; }, 1000));
        }
        const QString name = kwin_->scripts.constFirst().name;
        const QString filePath = kwin_->scripts.constFirst().filePath;
        QVERIFY(QFile::exists(filePath));
        tracker.reset();
        if (delayLoad) {
            kwin_->replyToLoad(0);
        } else {
            kwin_->replyToRun(0);
        }
        QVERIFY(QTest::qWaitFor([this, &name]() { return kwin_->unloadedNames.count(name) >= 2; }, 1000));
        QVERIFY(!QFile::exists(filePath));
        QCOMPARE(callbackCount, 0);
    }

private:
    std::unique_ptr<FakeKWin> kwin_;
};

QTEST_GUILESS_MAIN(WindowTrackerTest)

#include "window_tracker_test.moc"
