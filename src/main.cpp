#include "gui_backend.h"
#include "main_window.h"
#include "snapshot_dump.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QTextStream>

#include <cstdio>
#include <cstdlib>

namespace {

void setApplicationMetadata()
{
    QCoreApplication::setApplicationName(QStringLiteral("MemMonitor"));
    QCoreApplication::setApplicationVersion(QStringLiteral(MEMONITOR_VERSION));
}

} // namespace

int main(int argc, char* argv[])
{
    bool headless = false;
    for (int index = 1; index < argc; ++index) {
        const QString argument = QString::fromLocal8Bit(argv[index]);
        if (argument == QStringLiteral("--")) {
            break;
        }
        if (argument == QStringLiteral("--dump") || argument == QStringLiteral("--help")
            || argument == QStringLiteral("--help-all") || argument == QStringLiteral("-h")
            || argument == QStringLiteral("--version") || argument == QStringLiteral("-v")) {
            headless = true;
        }
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Monitor Linux memory, processes and zram."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({QStringLiteral("dump"), QStringLiteral("Print one memory snapshot without opening a window.")});

    if (headless) {
        QCoreApplication app(argc, argv);
        setApplicationMetadata();
        parser.process(app);
        const memonitor::MemorySnapshot snapshot = memonitor::MemorySampler::collect();
        QTextStream out(stdout);
        if (!memonitor::writeSnapshot(out, snapshot) || std::fflush(stdout) != 0) {
            QTextStream(stderr) << "Could not write memory snapshot to stdout.\n";
            return EXIT_FAILURE;
        }
        if (!snapshot.memoryInfoComplete) {
            QTextStream(stderr) << "Could not read complete memory information from /proc/meminfo.\n";
            return EXIT_FAILURE;
        }
        return EXIT_SUCCESS;
    }

    memonitor::prepareGuiBackend(argc, argv);
    QApplication app(argc, argv);
    setApplicationMetadata();
    app.setApplicationDisplayName(QStringLiteral("MemMonitor"));
    parser.process(app);
    app.setQuitOnLastWindowClosed(false);

    memonitor::MainWindow window;
    window.show();
    return app.exec();
}
