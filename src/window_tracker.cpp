#include "window_tracker.h"

#include "window_list_parser.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVirtualObject>
#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QPointer>
#include <QTemporaryFile>
#include <QTimer>
#include <QVariant>
#include <QUuid>

#include <utility>

namespace memonitor {
namespace {

constexpr auto kWindowInterface = "org.memonitor.WindowList";
constexpr auto kScriptingInterface = "org.kde.kwin.Scripting";
constexpr auto kScriptInterface = "org.kde.kwin.Script";
constexpr int kDbusTimeoutMs = 5000;
constexpr int kScriptRunTimeoutMs = 15000;
constexpr int kRetryDelayMs = 2000;
constexpr int kFirstUpdateTimeoutMs = 7000;

Q_LOGGING_CATEGORY(windowTrackerLog, "memonitor.windowtracker")

bool windowJsonTextWithinLimit(const QString& text)
{
    qsizetype utf8Bytes = 0;
    for (qsizetype index = 0; index < text.size(); ++index) {
        const QChar character = text.at(index);
        qsizetype characterBytes = 0;
        if (character.isHighSurrogate() && index + 1 < text.size() && text.at(index + 1).isLowSurrogate()) {
            characterBytes = 4;
            ++index;
        } else if (character.unicode() < 0x80) {
            characterBytes = 1;
        } else if (character.unicode() < 0x800) {
            characterBytes = 2;
        } else {
            characterBytes = 3;
        }
        if (utf8Bytes > kMaximumWindowListJsonBytes - characterBytes) {
            return false;
        }
        utf8Bytes += characterBytes;
    }
    return true;
}

QDBusPendingCallWatcher* sendCall(const QDBusConnection& bus,
                                  const QString& path,
                                  const QString& interface,
                                  const QString& method,
                                  const QVariantList& arguments,
                                  QObject* parent,
                                  int timeoutMs = kDbusTimeoutMs)
{
    QDBusMessage message = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.KWin"), path, interface, method);
    message.setArguments(arguments);
    return new QDBusPendingCallWatcher(bus.asyncCall(message, timeoutMs), parent);
}

QDBusPendingCallWatcher* sendUnload(const QDBusConnection& bus,
                                    const QString& scriptName,
                                    QObject* parent)
{
    QDBusMessage message = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.KWin"),
        QStringLiteral("/Scripting"),
        QString::fromLatin1(kScriptingInterface),
        QStringLiteral("unloadScript"));
    message.setArguments({scriptName});
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(message, kDbusTimeoutMs), parent);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, watcher, &QObject::deleteLater);
    return watcher;
}

class WindowListReceiver final : public QDBusVirtualObject {
public:
    WindowListReceiver(WindowTracker::UpdateHandler handler, std::function<void()> heartbeat, QObject* parent)
        : QDBusVirtualObject(parent)
        , handler_(std::move(handler))
        , heartbeat_(std::move(heartbeat))
    {
    }

    QString introspect(const QString&) const override
    {
        return QStringLiteral(
            "<node><interface name=\"org.memonitor.WindowList\">"
            "<method name=\"update\"><arg type=\"s\" direction=\"in\"/></method>"
            "<method name=\"heartbeat\"/>"
            "</interface></node>");
    }

    bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override
    {
        if (message.interface() != QString::fromLatin1(kWindowInterface)) {
            return false;
        }
        if (message.member() == QStringLiteral("heartbeat") && message.arguments().isEmpty()) {
            if (heartbeat_) {
                heartbeat_();
            }
            if (message.isReplyRequired()) {
                connection.send(message.createReply());
            }
            return true;
        }
        if (message.member() != QStringLiteral("update")
            || message.arguments().size() != 1
            || !message.arguments().constFirst().canConvert<QString>()) {
            return false;
        }

        const QString jsonText = message.arguments().constFirst().toString();
        if (!windowJsonTextWithinLimit(jsonText)) {
            connection.send(message.createErrorReply(QDBusError::LimitsExceeded,
                                                      QStringLiteral("Window list exceeds the JSON size limit")));
            return true;
        }

        const QByteArray json = jsonText.toUtf8();
        QVector<WindowInfo> windows;
        QString error;
        if (!parseWindowListJson(json, windows, error)) {
            connection.send(message.createErrorReply(QDBusError::InvalidArgs, error));
            return true;
        }

        if (handler_) {
            handler_(std::move(windows));
        }
        if (message.isReplyRequired()) {
            connection.send(message.createReply());
        }
        return true;
    }

private:
    WindowTracker::UpdateHandler handler_;
    std::function<void()> heartbeat_;
};

QString windowScript(const QString& serviceName, const QString& receiverPath, const QString& scriptName)
{
    return QStringLiteral(
        "var stringifyWindowValue = function(value) {\n"
        "    try {\n"
        "        return value === undefined || value === null ? \"\" : String(value);\n"
        "    } catch (error) {\n"
        "        return \"\";\n"
        "    }\n"
        "};\n"
        "var readIconName = function(window) {\n"
        "    try {\n"
        "        var iconName = window.iconName;\n"
        "        if (iconName !== undefined && iconName !== null) {\n"
        "            return stringifyWindowValue(iconName);\n"
        "        }\n"
        "        var icon = window.icon;\n"
        "        if (!icon) {\n"
        "            return \"\";\n"
        "        }\n"
        "        if (typeof icon.name === \"function\") {\n"
        "            return stringifyWindowValue(icon.name());\n"
        "        }\n"
        "        return stringifyWindowValue(icon.name);\n"
        "    } catch (error) {\n"
        "        return \"\";\n"
        "    }\n"
        "};\n"
        "var lastPublishedWindows = null;\n"
        "var publishSequence = 0;\n"
        "var lastAcknowledgedSequence = 0;\n"
        "var lastReplyAt = Date.now();\n"
        "var lastOwnerCheckAt = lastReplyAt;\n"
        "var replySequence = 0;\n"
        "var stopping = false;\n"
        "var acknowledgeReply = function() {\n"
        "    lastReplyAt = Date.now();\n"
        "    ++replySequence;\n"
        "};\n"
        "var windowFields = [\"pid\", \"title\", \"appId\", \"resourceClass\", \"resourceName\", \"desktopFileName\", \"iconName\"];\n"
        "var publishWindows = function() {\n"
        "    if (stopping) {\n"
        "        return;\n"
        "    }\n"
        "    var now = Date.now();\n"
        "    if (now < lastReplyAt || now < lastOwnerCheckAt) {\n"
        "        lastReplyAt = now;\n"
        "        lastOwnerCheckAt = now;\n"
        "    }\n"
        "    if (now - lastReplyAt >= 7000 && now - lastOwnerCheckAt >= 7000) {\n"
        "        lastOwnerCheckAt = now;\n"
        "        var checkedReplySequence = replySequence;\n"
        "        callDBus(\"org.freedesktop.DBus\", \"/org/freedesktop/DBus\", \"org.freedesktop.DBus\", \"NameHasOwner\", \"%1\", function(owned) {\n"
        "            if (owned === false && !stopping && replySequence === checkedReplySequence && Date.now() - lastReplyAt >= 7000) {\n"
        "                stopping = true;\n"
        "                publishTimer.stop();\n"
        "                callDBus(\"org.kde.KWin\", \"/Scripting\", \"org.kde.kwin.Scripting\", \"unloadScript\", \"%3\");\n"
        "            }\n"
        "        });\n"
        "    }\n"
        "    var windows = [];\n"
        "    var clients = workspace.windowList();\n"
        "    for (var windowIndex = 0; windowIndex < clients.length; ++windowIndex) {\n"
        "        var window = clients[windowIndex];\n"
        "        if (!window || window.pid <= 0 || window.skipTaskbar) {\n"
        "            continue;\n"
        "        }\n"
        "        var resourceClass = stringifyWindowValue(window.resourceClass);\n"
        "        var resourceName = stringifyWindowValue(window.resourceName);\n"
        "        var desktopFileName = stringifyWindowValue(window.desktopFileName);\n"
        "        var iconName = readIconName(window);\n"
        "        windows.push({ pid: window.pid, title: stringifyWindowValue(window.caption), "
        "appId: resourceClass, "
        "resourceClass: resourceClass, "
        "resourceName: resourceName, "
        "desktopFileName: desktopFileName, "
        "iconName: iconName });\n"
        "    }\n"
        "    var unchanged = lastPublishedWindows !== null && publishSequence === lastAcknowledgedSequence && windows.length === lastPublishedWindows.length;\n"
        "    for (var windowIndex = 0; unchanged && windowIndex < windows.length; ++windowIndex) {\n"
        "        for (var fieldIndex = 0; fieldIndex < windowFields.length; ++fieldIndex) {\n"
        "            var field = windowFields[fieldIndex];\n"
        "            if (windows[windowIndex][field] !== lastPublishedWindows[windowIndex][field]) {\n"
        "                unchanged = false;\n"
        "                break;\n"
        "            }\n"
        "        }\n"
        "    }\n"
        "    if (unchanged) {\n"
        "        callDBus(\"%1\", \"%2\", \"org.memonitor.WindowList\", \"heartbeat\", acknowledgeReply);\n"
        "        return;\n"
        "    }\n"
        "    var sequence = ++publishSequence;\n"
        "    callDBus(\"%1\", \"%2\", \"org.memonitor.WindowList\", \"update\", JSON.stringify(windows), function() {\n"
        "        acknowledgeReply();\n"
        "        if (sequence > lastAcknowledgedSequence) {\n"
        "            lastAcknowledgedSequence = sequence;\n"
        "            lastPublishedWindows = windows;\n"
        "        }\n"
        "    });\n"
        "};\n"
        "var publishTimer = new QTimer();\n"
        "publishTimer.interval = 2000;\n"
        "publishTimer.timeout.connect(publishWindows);\n"
        "publishTimer.start();\n"
        "publishWindows();\n")
        .arg(serviceName, receiverPath, scriptName);
}

} // namespace

WindowTracker::WindowTracker(UpdateHandler handler, QObject* parent)
    : QObject(parent)
    , handler_(std::move(handler))
{
    const QString suffix = QString::number(QCoreApplication::applicationPid());
    serviceName_ = QStringLiteral("org.memonitor.MemMonitor.p%1.%2")
                       .arg(suffix, QStringLiteral("x%1").arg(QUuid::createUuid().toString(QUuid::Id128)));

    retryTimer_ = new QTimer(this);
    retryTimer_->setSingleShot(true);
    connect(retryTimer_, &QTimer::timeout, this, &WindowTracker::beginSetup);

    updateTimer_ = new QTimer(this);
    updateTimer_->setSingleShot(true);
    connect(updateTimer_, &QTimer::timeout, this, [this]() {
        failSetup(attempt_, QStringLiteral("KWin stopped sending window updates"));
    });

    beginSetup();
}

WindowTracker::~WindowTracker()
{
    stopping_ = true;
    retryTimer_->stop();
    updateTimer_->stop();

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (loadRequested_) {
        sendUnload(bus, scriptName_, QCoreApplication::instance());
    } else {
        removeScriptFile();
    }
    removeReceiver();
    if (serviceRegistered_) {
        bus.unregisterService(serviceName_);
    }
}

bool WindowTracker::isAvailable() const
{
    return scriptLoaded_ && updateReceived_ && updateTimer_->isActive();
}

void WindowTracker::beginSetup()
{
    if (stopping_ || loadRequested_ || scriptLoaded_) {
        return;
    }

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        qCWarning(windowTrackerLog) << "Session D-Bus is not connected; retrying";
        scheduleRetry();
        return;
    }

    if (!serviceRegistered_) {
        if (!bus.registerService(serviceName_)) {
            qCWarning(windowTrackerLog) << "Could not register D-Bus service" << serviceName_;
            scheduleRetry();
            return;
        }
        serviceRegistered_ = true;
    }

    ++attempt_;
    const quint64 attempt = attempt_;
    removeReceiver();
    receiverPath_ = QStringLiteral("/WindowList/x%1")
                        .arg(QUuid::createUuid().toString(QUuid::Id128));
    {
        receiver_ = new WindowListReceiver(
            [this, attempt](const QVector<WindowInfo>& windows) {
                if (stopping_ || !loadRequested_ || attempt != attempt_) {
                    return;
                }
                updateReceived_ = true;
                if (scriptLoaded_) {
                    updateTimer_->start(kFirstUpdateTimeoutMs);
                }
                if (handler_) {
                    handler_(windows);
                }
            },
            [this, attempt]() {
                if (!stopping_ && loadRequested_ && attempt == attempt_ && updateReceived_ && scriptLoaded_) {
                    updateTimer_->start(kFirstUpdateTimeoutMs);
                }
            },
            this);
        if (!bus.registerVirtualObject(receiverPath_, receiver_)) {
            qCWarning(windowTrackerLog) << "Could not register the window-list D-Bus object";
            delete receiver_;
            receiver_ = nullptr;
            receiverPath_.clear();
            bus.unregisterService(serviceName_);
            serviceRegistered_ = false;
            scheduleRetry();
            return;
        }
    }

    scriptName_ = QStringLiteral("memonitor-window-provider-p%1-%2")
                      .arg(QCoreApplication::applicationPid())
                      .arg(QUuid::createUuid().toString(QUuid::Id128));

    QTemporaryFile scriptFile;
    scriptFile.setFileTemplate(QStringLiteral("%1/memonitor-kwin-XXXXXX.js")
                                   .arg(QDir::tempPath()));
    scriptFile.setAutoRemove(false);
    if (!scriptFile.open()) {
        qCWarning(windowTrackerLog) << "Could not create the temporary KWin script";
        removeReceiver();
        scheduleRetry();
        return;
    }

    const QByteArray contents = windowScript(serviceName_, receiverPath_, scriptName_).toUtf8();
    if (scriptFile.write(contents) != static_cast<qint64>(contents.size()) || !scriptFile.flush()) {
        qCWarning(windowTrackerLog) << "Could not write the temporary KWin script";
        scriptFile.remove();
        removeReceiver();
        scheduleRetry();
        return;
    }
    scriptPath_ = scriptFile.fileName();
    scriptFile.close();

    loadRequested_ = true;
    updateReceived_ = false;
    scriptLoaded_ = false;
    const QString attemptName = scriptName_;
    const QString attemptPath = scriptPath_;
    const QPointer<WindowTracker> tracker(this);
    QObject* watcherParent = QCoreApplication::instance();
    auto* loadWatcher = sendCall(bus,
                                 QStringLiteral("/Scripting"),
                                 QString::fromLatin1(kScriptingInterface),
                                 QStringLiteral("loadScript"),
                                 {attemptPath, attemptName},
                                 watcherParent);
    connect(loadWatcher,
            &QDBusPendingCallWatcher::finished,
            loadWatcher,
            [tracker, bus, loadWatcher, attempt, attemptName, attemptPath](QDBusPendingCallWatcher*) {
                const QDBusPendingReply<int> loadReply = *loadWatcher;
                const QDBusError loadError = loadWatcher->error();
                loadWatcher->deleteLater();
                if (!tracker || tracker->stopping_ || !tracker->loadRequested_ || attempt != tracker->attempt_) {
                    QFile::remove(attemptPath);
                    sendUnload(bus, attemptName, QCoreApplication::instance());
                    return;
                }
                if (!loadReply.isValid() || loadReply.value() < 0) {
                    tracker->failSetup(attempt,
                                       loadError.isValid() ? loadError.message() : QStringLiteral("KWin rejected loadScript"));
                    return;
                }

                tracker->scriptId_ = loadReply.value();
                tracker->scriptObjectPath_ = QStringLiteral("/Scripting/Script%1").arg(tracker->scriptId_);
                auto* runWatcher = sendCall(bus,
                                            tracker->scriptObjectPath_,
                                            QString::fromLatin1(kScriptInterface),
                                            QStringLiteral("run"),
                                            {},
                                            QCoreApplication::instance(),
                                            kScriptRunTimeoutMs);
                connect(runWatcher,
                        &QDBusPendingCallWatcher::finished,
                        runWatcher,
                        [tracker, runWatcher, bus, attempt, attemptName, attemptPath](QDBusPendingCallWatcher*) {
                            const QDBusPendingReply<> runReply = *runWatcher;
                            const QDBusError runError = runWatcher->error();
                            runWatcher->deleteLater();
                            if (!tracker || tracker->stopping_ || !tracker->loadRequested_ || attempt != tracker->attempt_) {
                                QFile::remove(attemptPath);
                                sendUnload(bus, attemptName, QCoreApplication::instance());
                                return;
                            }
                            if (!runReply.isValid()) {
                                tracker->failSetup(attempt,
                                                   runError.isValid() ? runError.message() : QStringLiteral("KWin failed to start the script"));
                                return;
                            }

                            tracker->scriptLoaded_ = true;
                            tracker->removeScriptFile();
                            tracker->updateTimer_->start(kFirstUpdateTimeoutMs);
                        });
            });
}

void WindowTracker::scheduleRetry()
{
    if (!stopping_ && retryTimer_ != nullptr && !retryTimer_->isActive()) {
        retryTimer_->start(kRetryDelayMs);
    }
}

void WindowTracker::failSetup(quint64 attempt, const QString& reason)
{
    if (stopping_ || attempt != attempt_) {
        return;
    }

    qCWarning(windowTrackerLog) << "KWin window tracking setup failed:" << reason;
    retryTimer_->stop();
    updateTimer_->stop();
    if (loadRequested_) {
        sendUnload(QDBusConnection::sessionBus(), scriptName_, QCoreApplication::instance());
    }
    removeScriptFile();
    scriptObjectPath_.clear();
    scriptId_ = -1;
    scriptLoaded_ = false;
    updateReceived_ = false;
    loadRequested_ = false;
    removeReceiver();
    if (handler_) {
        handler_({});
    }
    scheduleRetry();
}

void WindowTracker::removeReceiver()
{
    if (receiver_ != nullptr) {
        QDBusConnection::sessionBus().unregisterObject(receiverPath_);
        receiver_->deleteLater();
        receiver_ = nullptr;
    }
    receiverPath_.clear();
}

void WindowTracker::removeScriptFile()
{
    if (!scriptPath_.isEmpty()) {
        QFile::remove(scriptPath_);
        scriptPath_.clear();
    }
}

} // namespace memonitor
