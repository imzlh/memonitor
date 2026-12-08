#include "gui_backend.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStringList>
#include <QTemporaryDir>
#include <QtTest/QTest>

#include <cstdio>
#include <cstdlib>

namespace {

QProcessEnvironment cleanBackendEnvironment()
{
    auto environment = QProcessEnvironment::systemEnvironment();
    for (const QString& variable : {
             QStringLiteral("QT_QUICK_BACKEND"),
             QStringLiteral("QMLSCENE_DEVICE"),
             QStringLiteral("QSG_RHI_BACKEND"),
             QStringLiteral("QT_QPA_PLATFORM"),
             QStringLiteral("QT_QPA_PLATFORMTHEME"),
             QStringLiteral("XDG_CURRENT_DESKTOP"),
             QStringLiteral("XDG_SESSION_DESKTOP"),
             QStringLiteral("DESKTOP_SESSION"),
             QStringLiteral("KDE_FULL_SESSION"),
             QStringLiteral("MEMONITOR_BACKEND_TEST_PREPARED"),
         }) {
        environment.remove(variable);
    }
    return environment;
}

} // namespace

class GuiBackendTest final : public QObject {
    Q_OBJECT

private slots:
    void respectsSessionAndExplicitOverrides_data();
    void respectsSessionAndExplicitOverrides();
    void resolvesInstalledHelperFromExecutable_data();
    void resolvesInstalledHelperFromExecutable();

private:
    void verifyPreparation(const QString& executable,
                           const QStringList& arguments,
                           const QProcessEnvironment& environment,
                           bool prepared);
};

void GuiBackendTest::verifyPreparation(const QString& executable,
                                      const QStringList& arguments,
                                      const QProcessEnvironment& environment,
                                      bool prepared)
{
    QProcess process;
    process.setProcessEnvironment(environment);
    process.setWorkingDirectory(QDir::rootPath());
    process.start(executable, QStringList{QStringLiteral("--prepare-backend")} + arguments);
    QVERIFY2(process.waitForStarted(3000), qPrintable(process.errorString()));
    QVERIFY2(process.waitForFinished(3000), qPrintable(process.errorString()));
    const QByteArray standardError = process.readAllStandardError();
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), EXIT_SUCCESS);
    QVERIFY2(standardError.isEmpty(), standardError.constData());
    QCOMPARE(process.readAllStandardOutput(), prepared ? QByteArrayLiteral("1") : QByteArray());
}

void GuiBackendTest::respectsSessionAndExplicitOverrides_data()
{
    QTest::addColumn<QStringList>("environmentAssignments");
    QTest::addColumn<QStringList>("arguments");
    QTest::addColumn<bool>("prepared");
    const auto addCase = [](const char* name, const QStringList& environment,
                            const QStringList& arguments, bool prepared) {
        QTest::newRow(name) << environment << arguments << prepared;
    };
    const QStringList kde{QStringLiteral("XDG_CURRENT_DESKTOP=KDE")};
    const QStringList explicitKde{QStringLiteral("QT_QPA_PLATFORMTHEME=kde")};

    addCase("no-desktop", {}, {}, false);
    addCase("kde-desktop", kde, {}, true);
    addCase("mixed-desktops", {QStringLiteral("XDG_CURRENT_DESKTOP=GNOME:KDE")}, {}, true);
    addCase("case-and-whitespace", {QStringLiteral("XDG_CURRENT_DESKTOP=GNOME: kDe :OTHER")}, {}, true);
    addCase("non-kde-desktop", {QStringLiteral("XDG_CURRENT_DESKTOP=GNOME")}, {}, false);
    addCase("desktop-substring", {QStringLiteral("XDG_CURRENT_DESKTOP=NOTKDE")}, {}, false);
    addCase("explicit-kde-theme", explicitKde, {}, true);
    addCase("theme-options", {QStringLiteral("QT_QPA_PLATFORMTHEME=KdE:fixture")}, {}, true);
    addCase("non-kde-theme-overrides-desktop", kde + QStringList{QStringLiteral("QT_QPA_PLATFORMTHEME=gtk3")}, {}, false);
    addCase("empty-theme-overrides-desktop", kde + QStringList{QStringLiteral("QT_QPA_PLATFORMTHEME=")}, {}, false);
    addCase("wayland-platform", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=wayland")}, {}, true);
    addCase("xcb-platform", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=xcb")}, {}, true);
    addCase("platform-options", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=XcB:fixture")}, {}, true);
    addCase("platform-fallback-list", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=wayland;xcb")}, {}, true);
    addCase("platform-fallback-list-with-offscreen", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=wayland;offscreen")}, {}, false);
    addCase("offscreen-platform", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=offscreen")}, {}, false);
    addCase("minimal-platform", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=minimal")}, {}, false);
    addCase("empty-platform", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=")}, {}, false);
    addCase("command-theme", {}, {QStringLiteral("-platformtheme"), QStringLiteral("kde")}, true);
    addCase("long-command-theme", {}, {QStringLiteral("--platformtheme"), QStringLiteral("kde")}, true);
    addCase("long-command-offscreen", kde,
            {QStringLiteral("--platform"), QStringLiteral("offscreen")}, false);
    addCase("long-command-non-kde-theme", explicitKde,
            {QStringLiteral("--platformtheme"), QStringLiteral("gtk3")}, false);
    addCase("command-theme-assignment-is-ignored", {}, {QStringLiteral("-platformtheme=kde:fixture")}, false);
    addCase("command-kde-overrides-environment", {QStringLiteral("QT_QPA_PLATFORMTHEME=gtk3")},
            {QStringLiteral("-platformtheme"), QStringLiteral("kde")}, true);
    addCase("command-non-kde-overrides-environment", explicitKde,
            {QStringLiteral("-platformtheme"), QStringLiteral("gtk3")}, false);
    addCase("empty-command-theme-overrides-environment", explicitKde,
            {QStringLiteral("-platformtheme"), QString()}, false);
    addCase("missing-command-theme-keeps-environment", explicitKde,
            {QStringLiteral("-platformtheme")}, true);
    addCase("command-theme-assignment-does-not-override", explicitKde,
            {QStringLiteral("-platformtheme=gtk3")}, true);
    addCase("last-command-theme-wins", {},
            {QStringLiteral("-platformtheme"), QStringLiteral("kde"),
             QStringLiteral("-platformtheme"), QStringLiteral("gtk3")}, false);
    addCase("last-command-theme-enables", {},
            {QStringLiteral("-platformtheme"), QStringLiteral("gtk3"),
             QStringLiteral("-platformtheme"), QStringLiteral("kde")}, true);
    addCase("command-platform-overrides-offscreen", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=offscreen")},
            {QStringLiteral("-platform"), QStringLiteral("xcb")}, true);
    addCase("command-platform-assignment-is-ignored", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=minimal")},
            {QStringLiteral("-platform=wayland")}, false);
    addCase("command-offscreen-overrides-environment", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=wayland")},
            {QStringLiteral("-platform"), QStringLiteral("offscreen")}, false);
    addCase("command-platform-assignment-does-not-override-environment",
            kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=xcb")},
            {QStringLiteral("-platform=minimal")}, true);
    addCase("double-dash-does-not-stop-theme-enabling", {},
            {QStringLiteral("--"), QStringLiteral("-platformtheme"), QStringLiteral("kde")}, true);
    addCase("double-dash-does-not-stop-theme-disabling", explicitKde,
            {QStringLiteral("--"), QStringLiteral("-platformtheme"), QStringLiteral("gtk3")}, false);
    addCase("double-dash-does-not-stop-platform-disabling", kde,
            {QStringLiteral("--"), QStringLiteral("-platform"), QStringLiteral("offscreen")}, false);
    addCase("double-dash-does-not-stop-platform-enabling", kde + QStringList{QStringLiteral("QT_QPA_PLATFORM=offscreen")},
            {QStringLiteral("--"), QStringLiteral("-platform"), QStringLiteral("xcb")}, true);

    for (const char* variable : {"QT_QUICK_BACKEND", "QMLSCENE_DEVICE", "QSG_RHI_BACKEND"}) {
        const QString assignment = QString::fromLatin1(variable) + QLatin1Char('=');
        const QByteArray valueName = QByteArray("explicit-backend-") + variable;
        const QByteArray emptyName = QByteArray("empty-backend-") + variable;
        addCase(valueName.constData(), kde + QStringList{assignment + QStringLiteral("software")}, {}, false);
        addCase(emptyName.constData(), kde + QStringList{assignment}, {}, false);
    }
}

void GuiBackendTest::respectsSessionAndExplicitOverrides()
{
    QFETCH(QStringList, environmentAssignments);
    QFETCH(QStringList, arguments);
    QFETCH(bool, prepared);
    auto environment = cleanBackendEnvironment();
    for (const QString& assignment : environmentAssignments) {
        const qsizetype separator = assignment.indexOf(QLatin1Char('='));
        QVERIFY(separator > 0);
        environment.insert(assignment.left(separator), assignment.mid(separator + 1));
    }
    verifyPreparation(QCoreApplication::applicationFilePath(), arguments, environment, prepared);
}

void GuiBackendTest::resolvesInstalledHelperFromExecutable_data()
{
    QTest::addColumn<bool>("useSymlink");
    QTest::addColumn<bool>("helperPresent");
    QTest::newRow("installed-executable") << false << true;
    QTest::newRow("symlinked-executable") << true << true;
    QTest::newRow("missing-helper") << false << false;
    QTest::newRow("symlinked-missing-helper") << true << false;
}

void GuiBackendTest::resolvesInstalledHelperFromExecutable()
{
    QFETCH(bool, useSymlink);
    QFETCH(bool, helperPresent);
    QTemporaryDir installation;
    QVERIFY(installation.isValid());
    QVERIFY(QDir().mkpath(installation.filePath(QStringLiteral("bin"))));
    const QString executable = installation.filePath(QStringLiteral("bin/memonitor-backend-test"));
    const QString sourceExecutable = QCoreApplication::applicationFilePath();
    QVERIFY2(QFile::copy(sourceExecutable, executable), qPrintable(executable));
    QVERIFY(QFile::setPermissions(executable, QFile::permissions(sourceExecutable)));
    if (helperPresent) {
        const QString helper = QDir(QFileInfo(executable).absolutePath())
                                   .filePath(QString::fromUtf8(MEMONITOR_BACKEND_TEST_RELATIVE_PATH));
        const QString helperDirectory = QFileInfo(helper).absolutePath();
        QVERIFY(QDir().mkpath(helperDirectory));
        const QString sourceHelper = QDir(QCoreApplication::applicationDirPath())
                                         .filePath(QStringLiteral("libmemonitor_gui_backend.so"));
        QVERIFY2(QFile::copy(sourceHelper, helper), qPrintable(sourceHelper));
    }
    QString launchedExecutable = executable;
    if (useSymlink) {
        QVERIFY(QDir().mkpath(installation.filePath(QStringLiteral("launchers"))));
        launchedExecutable = installation.filePath(QStringLiteral("launchers/memonitor-backend-test"));
        QVERIFY(QFile::link(executable, launchedExecutable));
        QVERIFY(QFileInfo(launchedExecutable).isSymLink());
    }
    auto environment = cleanBackendEnvironment();
    environment.insert(QStringLiteral("XDG_CURRENT_DESKTOP"), QStringLiteral("KDE"));
    verifyPreparation(launchedExecutable, {}, environment, helperPresent);
}

int main(int argc, char* argv[])
{
    if (argc > 1 && QByteArray(argv[1]) == QByteArrayLiteral("--prepare-backend")) {
        memonitor::prepareGuiBackend(argc, argv);
        const QByteArray marker = qgetenv("MEMONITOR_BACKEND_TEST_PREPARED");
        const auto bytesWritten = std::fwrite(marker.constData(), 1, static_cast<std::size_t>(marker.size()), stdout);
        return bytesWritten == static_cast<std::size_t>(marker.size()) && std::fflush(stdout) == 0
            ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    QCoreApplication application(argc, argv);
    GuiBackendTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "gui_backend_test.moc"
