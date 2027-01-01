#include "app/ApplicationContext.h"
#include "app/CrashReport.h"
#include "app/SettingsManager.h"
#include "app/SingleInstanceGuard.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QImageReader>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>

#include <unistd.h>

#include "Version.h"

// Local support workflow (U20): `--crash-report [dir]` collects the same
// bounded, redacted bundle Settings ▸ Diagnostics previews, and
// `--read-crash-report <file>` renders it back. Both stay clear of the
// running instance and the history database.
int runCrashReportMode(const QString &targetDir, const QString &reportFile, bool write)
{
    QTextStream out(stdout);
    if (!write) {
        QFile file(reportFile);
        if (reportFile.trimmed().isEmpty() || !file.open(QIODevice::ReadOnly)) {
            QTextStream(stderr) << QStringLiteral("Cannot read %1.\n").arg(reportFile);
            return 1;
        }
        if (file.size() > CrashReport::kMaxReportFileBytes) {
            QTextStream(stderr)
                << QStringLiteral("%1 is too large to be a crash report.\n").arg(reportFile);
            return 1;
        }
        const QByteArray raw = file.read(CrashReport::kMaxReportFileBytes + 1);
        if (raw.size() > CrashReport::kMaxReportFileBytes) {
            QTextStream(stderr)
                << QStringLiteral("%1 is too large to be a crash report.\n").arg(reportFile);
            return 1;
        }
        QJsonParseError parseError{};
        const QJsonDocument document = QJsonDocument::fromJson(raw, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            QTextStream(stderr)
                << QStringLiteral("%1 is not a valid report file.\n").arg(reportFile);
            return 1;
        }
        CrashReport::Data data;
        QString error;
        if (!CrashReport::fromJson(document.object(), &data, &error)) {
            QTextStream(stderr) << error + QLatin1Char('\n');
            return 1;
        }
        out << CrashReport::renderSummary(data);
        return 0;
    }

    CrashReport::Env env;
    env.appVersion = QStringLiteral(EGOBOARD_VERSION);
    env.qpa = QGuiApplication::platformName();
    const CrashReport::Data data = CrashReport::collect(env);
    QDir dir(targetDir.trimmed().isEmpty() ? QDir::tempPath() : targetDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        QTextStream(stderr)
            << QStringLiteral("Cannot create the folder %1.\n").arg(dir.absolutePath());
        return 1;
    }
    const QString stamp =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    const QString path =
        dir.filePath(QStringLiteral("egoboard-report-%1.json").arg(stamp));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        QTextStream(stderr)
            << QStringLiteral("Cannot write %1: %2.\n").arg(path, file.errorString());
        return 1;
    }
    // The bundle is redacted, but it still lists apps and session details:
    // keep it owner-only instead of the umask's typical 0644 in /tmp. The
    // mode must be set on the temp handle BEFORE the commit rename — a
    // chmod after the rename leaves the file world-readable for the window
    // between the two (or permanently if the process dies inside it).
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    const QByteArray payload = QJsonDocument(CrashReport::toJson(data)).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size() || !file.commit()) {
        QTextStream(stderr)
            << QStringLiteral("Write to %1 failed: %2.\n").arg(path, file.errorString());
        return 1;
    }
    out << QStringLiteral("Report written to %1.\n").arg(path);
    out << CrashReport::renderSummary(data);
    return 0;
}

// Scratch database directory for --smoke/--bench. The path is fixed under
// the temp dir so repeated runs are idempotent, which means an attacker on a
// shared system could pre-create it: as a symlink (removeRecursively would
// then empty the target) or as a world-readable directory that stages our
// files. Prepare the dir in-process: refuse symlinked paths and keep it 0700.
static bool prepareScratchDir(const QString &dirPath, const char *label)
{
    const QFileInfo info(dirPath);
    if (info.isSymLink()) {
        QTextStream(stderr)
            << QStringLiteral("%1 scratch path is a symlink; refusing.\n").arg(label);
        return false;
    }
    if (info.exists() && !QDir(dirPath).removeRecursively()) {
        QTextStream(stderr)
            << QStringLiteral("Cannot clear the %1 scratch folder %2.\n")
                   .arg(label, dirPath);
        return false;
    }
    if (!QDir().mkpath(dirPath)) {
        QTextStream(stderr)
            << QStringLiteral("Cannot create the %1 scratch folder %2.\n")
                   .arg(label, dirPath);
        return false;
    }
    QFile::setPermissions(dirPath, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    // Re-verify after creation (TOCTOU): the pre-check above can go stale if
    // another local process swaps the path between the check and mkpath. The
    // scratch dir is only safe once the directory that actually exists is our
    // own non-symlink directory.
    const QFileInfo created(dirPath);
    const QFile::Permissions createdPerms = created.permissions();
    if (created.isSymLink() || created.ownerId() != uint(::getuid())
        || (createdPerms & (QFile::WriteGroup | QFile::WriteOther
                            | QFile::ReadGroup | QFile::ReadOther
                            | QFile::ExeGroup | QFile::ExeOther))) {
        QTextStream(stderr)
            << QStringLiteral("%1 scratch folder %2 is a symlink, not owned by this "
                              "user, or still group/other accessible; refusing.\n")
                   .arg(label, dirPath);
        return false;
    }
    return true;
}

int main(int argc, char *argv[])
{
    // Bound Qt's implicit clipboard/image conversions before any MIME accessor
    // can ask an image plugin to allocate a decompression-bomb bitmap.
    QImageReader::setAllocationLimit(64);

    // The CLI modes are usually piped or captured (CI, the AppImage validator);
    // Qt routes logging to journald when stderr is not a TTY, which would hide
    // their reports. Force console logging for those runs only.
    for (int i = 1; i < argc; ++i) {
        const QLatin1String arg(argv[i]);
        if (arg == QLatin1String("--smoke") || arg.startsWith(QLatin1String("--bench"))
            || arg == QLatin1String("--crash-report") || arg.startsWith(QLatin1String("--crash-report="))
            || arg == QLatin1String("--read-crash-report")
            || arg.startsWith(QLatin1String("--read-crash-report="))) {
            qputenv("QT_FORCE_STDERR_LOGGING", "1");
            break;
        }
    }

    QApplication application(argc, argv);
    QApplication::setApplicationName(QStringLiteral("egoboard"));
    QApplication::setApplicationVersion(QStringLiteral(EGOBOARD_VERSION));
    QApplication::setWindowIcon(QIcon::fromTheme(
        QStringLiteral("egoboard"), QIcon(QStringLiteral(":/icons/egoboard.svg"))));
    QApplication::setQuitOnLastWindowClosed(false); // lives in the tray

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Clipboard history manager for KDE Plasma (X11 and Wayland)."));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption smokeOption(QStringLiteral("smoke"),
                                   QStringLiteral("Run a headless self-check and exit."));
    parser.addOption(smokeOption);
    QCommandLineOption benchOption(
        QStringLiteral("bench"),
        QStringLiteral("Run a synthetic scale benchmark and exit (optional entry count)."),
        QStringLiteral("entries"), QStringLiteral("50000"));
    parser.addOption(benchOption);
    // P6-15: p50/p95 bench runs are compared against a recorded baseline and
    // fail on a regression; the same options (re)record it.
    QCommandLineOption benchBaselineOption(
        QStringLiteral("bench-baseline"),
        QStringLiteral("Compare the --bench run against this baseline file "
                       "(default: bench/baseline-<entries>.json)."),
        QStringLiteral("file"), QString());
    parser.addOption(benchBaselineOption);
    QCommandLineOption benchRecordOption(
        QStringLiteral("bench-record-baseline"),
        QStringLiteral("Record this --bench run as the regression baseline (to the "
                       "--bench-baseline file, or the default path)."));
    parser.addOption(benchRecordOption);
    QCommandLineOption crashReportOption(
        QStringLiteral("crash-report"),
        QStringLiteral("Write a local crash/support report and exit (optional target folder)."),
        QStringLiteral("dir"), QString());
    parser.addOption(crashReportOption);
    QCommandLineOption readReportOption(
        QStringLiteral("read-crash-report"),
        QStringLiteral("Render a crash report file and exit."),
        QStringLiteral("file"));
    parser.addOption(readReportOption);
    parser.process(application);

    const bool smoke = parser.isSet(smokeOption);
    const bool bench = parser.isSet(benchOption);
    const bool crashReport = parser.isSet(crashReportOption);
    const bool readReport = parser.isSet(readReportOption);
    QString databasePath = SettingsManager::defaultDatabasePath();
    if (smoke) {
        // Start from a clean scratch database so repeated runs are idempotent.
        const QString smokeDir = QDir(QDir::tempPath()).filePath(QStringLiteral("egoboard-smoke"));
        if (!prepareScratchDir(smokeDir, "smoke"))
            return 1;
        databasePath = QDir(smokeDir).filePath(QStringLiteral("history.db"));
    } else if (bench) {
        // Start from a clean scratch database so the timings are comparable.
        const QString benchDir = QDir(QDir::tempPath()).filePath(QStringLiteral("egoboard-bench"));
        if (!prepareScratchDir(benchDir, "bench"))
            return 1;
        databasePath = QDir(benchDir).filePath(QStringLiteral("history.db"));
    }

    SingleInstanceGuard guard(
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + QStringLiteral("/instance.lock"),
        SingleInstanceGuard::defaultServerName());
    if (!smoke && !bench && !crashReport && !readReport && !guard.tryLock()) {
        // Already running: bring the existing instance up and exit quietly.
        if (!guard.sendShow()) {
            // Control interface: the caller is a second egoboard instance,
            // one of the trusted automation clients (see EgoboardDbusAdaptor).
            const QDBusMessage show = QDBusMessage::createMethodCall(
                QStringLiteral("org.egoboard.Egoboard"),
                QStringLiteral("/org/egoboard/Egoboard"),
                QStringLiteral("org.egoboard.Egoboard.Control"),
                QStringLiteral("ShowWindow"));
            QDBusConnection::sessionBus().call(show, QDBus::Block, 500);
        }
        return 0;
    }

    // Support modes leave the running instance (and its database) alone.
    if (crashReport || readReport)
        return runCrashReportMode(parser.value(crashReportOption), parser.value(readReportOption),
                                  crashReport);

    ApplicationContext context(databasePath, !smoke && !bench);
    if (smoke)
        return context.smokeTest();
    if (bench) {
        return context.benchmark(parser.value(benchOption).toInt(),
                                 parser.value(benchBaselineOption),
                                 parser.isSet(benchRecordOption));
    }

    QObject::connect(&guard, &SingleInstanceGuard::showRequested, &context,
                     &ApplicationContext::showMainWindow);

    context.start();
    return application.exec();
}
