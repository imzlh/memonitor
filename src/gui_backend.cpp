#include "gui_backend.h"

#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QString>
#include <QStringList>

#include <algorithm>

namespace memonitor {
namespace {

struct PluginOption final {
    QString value;
    bool specified = false;
};

PluginOption pluginOption(int argc, char* argv[], const QString& option, const char* environment)
{
    PluginOption result{qEnvironmentVariable(environment), qEnvironmentVariableIsSet(environment)};
    for (int index = 1; argv != nullptr && index < argc; ++index) {
        if (argv[index] == nullptr) {
            continue;
        }
        QString argument = QString::fromLocal8Bit(argv[index]);
        if (argument.startsWith(QStringLiteral("--"))) {
            argument.remove(0, 1);
        }
        if (argument == option) {
            if (index + 1 < argc && argv[index + 1] != nullptr) {
                result.specified = true;
                result.value = QString::fromLocal8Bit(argv[++index]);
            }
        }
    }
    return result;
}

QString pluginName(const QString& value)
{
    return value.section(QLatin1Char(':'), 0, 0).trimmed();
}

bool isSupportedPlatformList(const QString& value)
{
    const QStringList candidates = value.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    if (candidates.isEmpty()) {
        return false;
    }
    return std::all_of(candidates.cbegin(), candidates.cend(), [](const QString& candidate) {
        const QString name = pluginName(candidate);
        return name.compare(QStringLiteral("wayland"), Qt::CaseInsensitive) == 0
            || name.compare(QStringLiteral("xcb"), Qt::CaseInsensitive) == 0;
    });
}

bool shouldPrepareGuiBackend(int argc, char* argv[])
{
    if (qEnvironmentVariableIsSet("QT_QUICK_BACKEND")
        || qEnvironmentVariableIsSet("QMLSCENE_DEVICE")
        || qEnvironmentVariableIsSet("QSG_RHI_BACKEND")) {
        return false;
    }

    const PluginOption platform = pluginOption(argc, argv, QStringLiteral("-platform"), "QT_QPA_PLATFORM");
    if (platform.specified) {
        if (!isSupportedPlatformList(platform.value)) {
            return false;
        }
    }

    const PluginOption theme = pluginOption(argc, argv, QStringLiteral("-platformtheme"), "QT_QPA_PLATFORMTHEME");
    if (theme.specified) {
        return pluginName(theme.value).compare(QStringLiteral("kde"), Qt::CaseInsensitive) == 0;
    }

    const QStringList desktops = qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(QLatin1Char(':'));
    for (const QString& desktop : desktops) {
        if (desktop.trimmed().compare(QStringLiteral("KDE"), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

bool loadGuiBackend(const QString& path)
{
    if (!QDir::isAbsolutePath(path) || !QFileInfo(path).isFile()) {
        return false;
    }
    QLibrary library(path);
    library.setLoadHints(QLibrary::PreventUnloadHint);
    const QFunctionPointer prepare = library.resolve("memonitor_set_software_scene_graph_v1");
    if (prepare == nullptr) {
        return false;
    }
    prepare();
    return true;
}

}

void prepareGuiBackend(int argc, char* argv[])
{
    if (!shouldPrepareGuiBackend(argc, argv)) {
        return;
    }
    const QString executable = QFileInfo(QStringLiteral("/proc/self/exe")).symLinkTarget();
    if (executable.isEmpty() || !QDir::isAbsolutePath(executable)) {
        return;
    }
    const QDir executableDirectory = QFileInfo(executable).absoluteDir();
    const QString adjacent = executableDirectory.filePath(QStringLiteral("libmemonitor_gui_backend.so"));
    if (loadGuiBackend(adjacent)) {
        return;
    }

    const QString relativePath = QString::fromUtf8(MEMONITOR_GUI_BACKEND_RELATIVE_PATH);
    if (!relativePath.isEmpty() && QDir::isRelativePath(relativePath)) {
        const QString installed = QDir::cleanPath(executableDirectory.filePath(relativePath));
        if (installed != adjacent) {
            loadGuiBackend(installed);
        }
    }
}

}
