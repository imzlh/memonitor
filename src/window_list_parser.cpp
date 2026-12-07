#include "window_list_parser.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include <utility>

namespace memonitor {
namespace {

constexpr qsizetype kMaximumWindowEntries = 4096;
constexpr qsizetype kMaximumWindowFieldCharacters = 4096;

QString jsonString(const QJsonObject& object, const QString& key)
{
    const QJsonValue value = object.value(key);
    return value.isString() ? value.toString().trimmed() : QString();
}

bool windowFieldsWithinLimit(const QJsonObject& object)
{
    static const QStringList keys{
        QStringLiteral("title"), QStringLiteral("appId"), QStringLiteral("resourceName"),
        QStringLiteral("desktopFileName"), QStringLiteral("iconName"), QStringLiteral("resourceClass"),
    };
    for (const QString& key : keys) {
        const QJsonValue value = object.value(key);
        if (value.isString() && value.toString().size() > kMaximumWindowFieldCharacters) {
            return false;
        }
    }
    return true;
}

} // namespace

bool parseWindowListJson(const QByteArray& json, QVector<WindowInfo>& windows, QString& error)
{
    if (json.size() > kMaximumWindowListJsonBytes) {
        error = QStringLiteral("Window list exceeds the JSON size limit");
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isArray()) {
        error = QStringLiteral("Expected a valid window array");
        return false;
    }

    const QJsonArray entries = document.array();
    if (entries.size() > kMaximumWindowEntries) {
        error = QStringLiteral("Window list exceeds the entry limit");
        return false;
    }

    QVector<WindowInfo> parsedWindows;
    parsedWindows.reserve(entries.size());
    for (const QJsonValue& entry : entries) {
        if (!entry.isObject()) {
            continue;
        }
        const QJsonObject object = entry.toObject();
        if (!windowFieldsWithinLimit(object)) {
            error = QStringLiteral("Window list contains an oversized field");
            return false;
        }

        bool pidOk = false;
        const qint64 pid = object.value(QStringLiteral("pid")).toVariant().toLongLong(&pidOk);
        const QString title = jsonString(object, QStringLiteral("title"));
        if (!pidOk || pid <= 0 || !object.value(QStringLiteral("title")).isString()) {
            continue;
        }

        const QString legacyAppId = jsonString(object, QStringLiteral("appId"));
        QString resourceClass = jsonString(object, QStringLiteral("resourceClass"));
        if (resourceClass.isEmpty()) {
            resourceClass = legacyAppId;
        }
        QString appId = legacyAppId;
        if (appId.isEmpty()) {
            appId = resourceClass;
        }

        WindowInfo windowInfo;
        windowInfo.pid = pid;
        windowInfo.title = title;
        windowInfo.appId = appId;
        windowInfo.resourceName = jsonString(object, QStringLiteral("resourceName"));
        windowInfo.desktopFileName = jsonString(object, QStringLiteral("desktopFileName"));
        windowInfo.iconName = jsonString(object, QStringLiteral("iconName"));
        windowInfo.resourceClass = resourceClass;
        parsedWindows.push_back(std::move(windowInfo));
    }

    windows = std::move(parsedWindows);
    error.clear();
    return true;
}

} // namespace memonitor
