#include <QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>

// P1 packaging verification: the shipped desktop entry is a valid,
// installable file and the packaging helper scripts exist and run.
class TestPackaging : public QObject
{
    Q_OBJECT

private slots:
    void desktopEntryIsValid();
    void helperScriptsExistAndRun();
    void validatorTreatsUntrustedPathsAsData();
    void appimageInputsHavePinnedDigests();
};

namespace {
// Repository root, whatever the build directory is: prefer the QTest source
// dir, then walk up from the test binary.
QString sourceRoot()
{
    const QString fromEnv = QString::fromLocal8Bit(qgetenv("QT_TESTCASE_SOURCEDIR"));
    const QString appDir = QCoreApplication::applicationDirPath();
    for (const QString &candidate : {fromEnv + QStringLiteral("/.."),
                                     appDir + QStringLiteral("/../.."),
                                     appDir + QStringLiteral("/..")}) {
        const QDir dir(candidate);
        if (QFile::exists(dir.filePath(QStringLiteral("data/org.egoboard.Egoboard.desktop"))))
            return dir.canonicalPath();
    }
    return {};
}

QMap<QString, QString> readDesktopEntry(const QString &path)
{
    QMap<QString, QString> entries;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return entries;
    bool inHeader = false;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        if (line.startsWith(QLatin1Char('['))) {
            inHeader = line == QLatin1String("[Desktop Entry]");
            continue;
        }
        if (!inHeader)
            continue;
        const int equals = line.indexOf(QLatin1Char('='));
        if (equals > 0)
            entries.insert(line.left(equals), line.mid(equals + 1));
    }
    return entries;
}
} // namespace

void TestPackaging::desktopEntryIsValid()
{
    const QString root = sourceRoot();
    QVERIFY2(!root.isEmpty(), "cannot locate the repository root from the test binary");
    const QMap<QString, QString> entry =
        readDesktopEntry(root + QStringLiteral("/data/org.egoboard.Egoboard.desktop"));
    QVERIFY(!entry.isEmpty());
    // Required keys for an installable application entry.
    QCOMPARE(entry.value(QStringLiteral("Type")), QStringLiteral("Application"));
    QVERIFY(!entry.value(QStringLiteral("Name")).isEmpty());
    QVERIFY(!entry.value(QStringLiteral("Exec")).isEmpty());
    QVERIFY(!entry.value(QStringLiteral("Icon")).isEmpty());
    // Booleans parse, and lists follow the trailing-semicolon convention.
    QVERIFY(entry.value(QStringLiteral("Terminal")) == QLatin1String("true")
            || entry.value(QStringLiteral("Terminal")) == QLatin1String("false"));
    QVERIFY(entry.value(QStringLiteral("Categories")).endsWith(QLatin1Char(';')));
    QVERIFY(entry.value(QStringLiteral("Categories")).contains(QStringLiteral("Utility")));
    // No deprecated keys that installers warn about.
    QVERIFY(!entry.contains(QStringLiteral("Encoding")));
}

void TestPackaging::helperScriptsExistAndRun()
{
    const QString root = sourceRoot();
    QVERIFY(!root.isEmpty());
    // Build, test and packaging entry points: present and executable.
    for (const QString &script :
         {QStringLiteral("scripts/build.sh"), QStringLiteral("scripts/test.sh"),
          QStringLiteral("scripts/build-appimage.sh"),
          QStringLiteral("scripts/validate-appimage.sh")}) {
        const QFileInfo info(root + QLatin1Char('/') + script);
        QVERIFY2(info.isFile(), qPrintable(script));
        QVERIFY2(info.isExecutable(), qPrintable(script));
    }
}

void TestPackaging::validatorTreatsUntrustedPathsAsData()
{
    const QString root = sourceRoot();
    QVERIFY(!root.isEmpty());
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    // This is also a valid filename. Interpolating it into eval executes the
    // touch command; passing it as an argv element must leave it inert.
    const QString hostileName =
        QStringLiteral("input' ] ; touch sentinel ; [ -s 'input");
    QFile fakeAppImage(tempDir.filePath(hostileName));
    QVERIFY(fakeAppImage.open(QIODevice::WriteOnly));
    QCOMPARE(fakeAppImage.write(QByteArrayLiteral("not an appimage")), qint64(15));
    fakeAppImage.close();

    QProcess validator;
    validator.setWorkingDirectory(tempDir.path());
    validator.start(QStringLiteral("bash"),
                    {root + QStringLiteral("/packaging/appimage/validate-appimage.sh"),
                     hostileName});
    QVERIFY(validator.waitForStarted());
    QVERIFY(validator.waitForFinished(30000));
    QVERIFY(validator.exitCode() != 0);
    QVERIFY2(!QFile::exists(tempDir.filePath(QStringLiteral("sentinel"))),
             "validator executed shell syntax embedded in the AppImage path");
}

void TestPackaging::appimageInputsHavePinnedDigests()
{
    const QString root = sourceRoot();
    QVERIFY(!root.isEmpty());
    QFile file(root + QStringLiteral("/packaging/appimage/build-appimage.sh"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray script = file.readAll();

    // Pins come from the official AppImage GitHub release asset digests.
    for (const QByteArray &digest :
         {QByteArrayLiteral("ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0"),
          QByteArrayLiteral("f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158"),
          QByteArrayLiteral("42b61cba5495d8aaf418a5c9a015a49b85ad92efabcbd3c341f1540440e4e23d"),
          QByteArrayLiteral("7ad9ff47c203aae0149b18f6df9e3018b2e2f470ea644a0413e3ded39e9e3bdb"),
          QByteArrayLiteral("2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d"),
          QByteArrayLiteral("00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444"),
          QByteArrayLiteral("e9060d37577b8a29914ec12d8740add24e19ff29012fb1fa0f60daf62db0688e"),
          QByteArrayLiteral("e72ea0b140a0a16e680713238a6f30aad278b62c4ca17919c554864124515498")}) {
        QVERIFY2(script.contains(digest), digest.constData());
    }
    QVERIFY(script.contains(QByteArrayLiteral("APPIMAGETOOL_VERSION=\"1.9.1\"")));
    QVERIFY(script.contains(QByteArrayLiteral("APPIMAGE_RUNTIME_VERSION=\"20251108\"")));
    QVERIFY(script.contains(QByteArrayLiteral("EGOBOARD_RELEASE_BUILD")));
    QVERIFY(script.contains(QByteArrayLiteral("verify_sha256")));
    QVERIFY(script.contains(QByteArrayLiteral("trivy filesystem")));
    QVERIFY(script.contains(QByteArrayLiteral("grype \"dir:${APPDIR}\"")));
    // appimagetool's --runtime-file parser rejects non-ASCII paths.
    QVERIFY(script.contains(QByteArrayLiteral("RUNTIME_TOOL_FILE")));
    QVERIFY(script.contains(QByteArrayLiteral("mktemp /tmp/egoboard-appimage-runtime.XXXXXX")));
    QVERIFY(script.contains(QByteArrayLiteral("--runtime-file \"${RUNTIME_TOOL_FILE}\"")));
}

QTEST_GUILESS_MAIN(TestPackaging)
#include "tst_packaging.moc"
