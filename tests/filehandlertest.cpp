#include "filehandler.h"
#include "apkmanifest.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

namespace {
#ifdef Q_OS_WIN
// A cold PowerShell archive probe can exceed QtTest's default five seconds.
constexpr int operationTimeoutMs = 15000;
#else
constexpr int operationTimeoutMs = 5000;
#endif

QByteArray utf8Manifest(const QString &package)
{
    const auto u16 = [](quint16 value) {
        const quint16 little = qToLittleEndian(value);
        return QByteArray(reinterpret_cast<const char *>(&little), 2);
    };
    const auto u32 = [](quint32 value) {
        const quint32 little = qToLittleEndian(value);
        return QByteArray(reinterpret_cast<const char *>(&little), 4);
    };
    QByteArray offsets, strings;
    for (const QString &text : {QString("manifest"), QString("package"), package}) {
        offsets += u32(quint32(strings.size()));
        const QByteArray bytes = text.toUtf8();
        const auto length = [](int value) {
            return value < 128 ? QByteArray(1, char(value))
                               : QByteArray(1, char(0x80 | (value >> 8))) + char(value & 0xff);
        };
        strings += length(text.size()) + length(bytes.size()) + bytes + '\0';
    }
    while (strings.size() % 4) strings += '\0';
    const QByteArray pool = u16(1) + u16(28) + u32(28 + offsets.size() + strings.size())
            + u32(3) + u32(0) + u32(0x100) + u32(28 + offsets.size()) + u32(0) + offsets + strings;
    const QByteArray element = u16(0x102) + u16(16) + u32(56) + u32(1) + u32(0xffffffff)
            + u32(0xffffffff) + u32(0) + u16(20) + u16(20) + u16(1) + u16(0) + u16(0) + u16(0)
            + u32(0xffffffff) + u32(1) + u32(2) + u16(8) + char(0) + char(3) + u32(2);
    return u16(3) + u16(8) + u32(8 + pool.size() + element.size()) + pool + element;
}
}

class FileHandlerTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_directory;
    QString m_statePath;
    QByteArray m_apk;
    QJsonObject m_state;

    void setState(const QJsonObject &values)
    {
        for (auto it = values.begin(); it != values.end(); ++it) m_state.insert(it.key(), it.value());
        writeFile(m_statePath, QJsonDocument(m_state).toJson());
    }

    QList<QStringList> calls()
    {
        QFile log(m_statePath + ".log");
        if (!log.open(QIODevice::ReadOnly)) return {};
        QList<QStringList> result;
        for (const auto &line : log.readAll().trimmed().split('\n')) {
            QStringList args;
            for (const auto &arg : QJsonDocument::fromJson(line).array()) args << arg.toString();
            result << args;
        }
        return result;
    }

    void writeFile(const QString &path, const QByteArray &contents)
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), qint64(contents.size()));
    }

    void makeArchive(const QString &path, bool containsApks)
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        const QString source = m_directory.filePath("source");
        QDir(source).removeRecursively();
        writeFile(source + "/metadata.json", "{}");
        if (containsApks) {
            writeFile(source + "/base.apk", m_apk);
            writeFile(source + "/splits/config.EN.APK", m_apk);
        }
        QProcess zip;
        zip.setWorkingDirectory(source);
        const QString zipPath = path + ".zip";
        zip.start("zip", {"-q", "-r", zipPath, "."});
        QVERIFY(zip.waitForFinished(5000));
        QCOMPARE(zip.exitCode(), 0);
        QVERIFY(QFile::rename(zipPath, path));
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_directory.isValid());
        m_statePath = m_directory.filePath("state.json");
        QFile apk(QString::fromUtf8(TEST_APK_PATH));
        QVERIFY(apk.open(QIODevice::ReadOnly));
        m_apk = apk.readAll();
        qputenv("QTSCRCPY_TEST_STATE", m_statePath.toUtf8());
        qputenv("QTSCRCPY_ADB_PATH", QByteArray(FAKE_ADB_PATH));
        if (QStandardPaths::findExecutable("zip").isEmpty() || QStandardPaths::findExecutable("unzip").isEmpty()) {
            QSKIP("Archive fixtures require zip and unzip on PATH");
        }
    }

    void init()
    {
        QFile::remove(m_statePath + ".log");
        QDir(m_directory.filePath("input")).removeRecursively();
        m_state = {{"scenario", "file-handler"}, {"user", 10}, {"apkContents", QString::fromLatin1(m_apk.toBase64())}};
        setState({});
    }

    void droppedFiles_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("archive");
        QTest::addColumn<bool>("apks");
        QTest::addColumn<QString>("command");
        QTest::addColumn<int>("user");
        for (const int user : {0, 10}) {
            const auto row = [user](const char *name) { return QString("%1-user%2").arg(name).arg(user).toLatin1(); };
            QTest::newRow(row("apk")) << "single.APK" << false << false << "install" << user;
            QTest::newRow(row("apkm")) << "package.APKM" << true << true << "install-multiple" << user;
            QTest::newRow(row("apks")) << "package.apks" << true << true << "install-multiple" << user;
            QTest::newRow(row("xapk")) << "package.xapk" << true << true << "install-multiple" << user;
            QTest::newRow(row("zip-bundle")) << "package.zip" << true << true << "install-multiple" << user;
            QTest::newRow(row("unknown-extension")) << "package.bundle" << true << true << "install-multiple" << user;
            QTest::newRow(row("no-extension")) << "package" << true << true << "install-multiple" << user;
            QTest::newRow(row("ordinary-zip")) << "documents.zip" << true << false << "push" << user;
            QTest::newRow(row("ordinary-file")) << "notes.txt" << false << false << "push" << user;
            QTest::newRow(row("aab-without-apks")) << "app.aab" << true << false << "push" << user;
        }
    }

    void droppedFiles()
    {
        QFETCH(QString, name);
        QFETCH(bool, archive);
        QFETCH(bool, apks);
        QFETCH(QString, command);
        QFETCH(int, user);
        setState({{"user", user}});
        const QString path = m_directory.filePath("input/file with spaces ' " + name);
        if (archive) makeArchive(path, apks);
        else writeFile(path, m_apk);

        FileHandler handler;
        QSignalSpy updates(&handler, &FileHandler::operationUpdated);
        int classifications = 0;
        handler.classifyDroppedFile(path, [&](bool install) {
            ++classifications;
            if (install) handler.onInstallApkRequest("DROP-SERIAL", path);
            else handler.onPushFileRequest("DROP-SERIAL", path, "/sdcard/" + name);
        });
        QTRY_COMPARE_WITH_TIMEOUT(updates.count(), command == "push" ? 2 : 3, operationTimeoutMs);
        QCOMPARE(classifications, 1);
        QCOMPARE(updates.last().at(2).toInt(), 1);

        const auto commands = calls();
        QCOMPARE(commands.size(), command == "push" ? 1 : 3);
        const auto args = commands.last();
        QCOMPARE(args.mid(0, 3), QStringList({"-s", "DROP-SERIAL", command}));
        if (command != "push") {
            QCOMPARE(commands.first(), QStringList({"-s", "DROP-SERIAL", "shell", "am", "get-current-user"}));
            QCOMPARE(commands.at(1), QStringList({"-s", "DROP-SERIAL", "shell", "pm", "list", "packages",
                                                 "-u", "--user", "all", "com.rom1v.sndcpy"}));
            QCOMPARE(args.mid(3, 3), QStringList({"-r", "--user", QString::number(user)}));
            QVERIFY(updates.last().at(1).toString().contains(QString("Android user %1").arg(user)));
        }
        if (command == "install-multiple") {
            QCOMPARE(args.size(), 8);
            QVERIFY(args.at(6).endsWith("base.apk"));
            QVERIFY(args.at(7).endsWith("splits/config.EN.APK"));
        } else {
            QCOMPARE(args.at(command == "push" ? 3 : 6), path);
        }
    }

    void invalidBundleReportsFailure()
    {
        const QString path = m_directory.filePath("input/broken.apkm");
        writeFile(path, "not a zip");
        FileHandler handler;
        QSignalSpy updates(&handler, &FileHandler::operationUpdated);
        handler.onInstallApkRequest("DROP-SERIAL", path);
        QTRY_COMPARE_WITH_TIMEOUT(updates.count(), 3, operationTimeoutMs);
        QCOMPARE(updates.last().at(2).toInt(), 2);
        QCOMPARE(calls(), QList<QStringList>({{"-s", "DROP-SERIAL", "shell", "am", "get-current-user"}}));
    }

    void existingPackage_data()
    {
        QTest::addColumn<bool>("archive");
        QTest::addColumn<int>("user");
        for (const int user : {0, 10}) {
            QTest::newRow(qPrintable(QString("apk-user%1").arg(user))) << false << user;
            QTest::newRow(qPrintable(QString("apks-user%1").arg(user))) << true << user;
        }
    }

    void existingPackage()
    {
        QFETCH(bool, archive);
        QFETCH(int, user);
        setState({{"existing", true}, {"user", user}});
        const QString path = m_directory.filePath(archive ? "input/app.apks" : "input/app.apk");
        if (archive) makeArchive(path, true);
        else writeFile(path, m_apk);
        FileHandler handler;
        QSignalSpy updates(&handler, &FileHandler::operationUpdated);
        handler.onInstallApkRequest("DROP-SERIAL", path);
        QTRY_COMPARE_WITH_TIMEOUT(updates.count(), 3, operationTimeoutMs);
        QCOMPARE(updates.last().at(2).toInt(), 1);
        QVERIFY(updates.last().at(1).toString().contains("Using version already on device"));
        QCOMPARE(calls().size(), 3);
        QCOMPARE(calls().at(1).mid(3), QStringList({"pm", "list", "packages", "-u", "--user", "all", "com.rom1v.sndcpy"}));
        QCOMPARE(calls().last(), QStringList({"-s", "DROP-SERIAL", "shell", "pm", "install-existing", "--user",
                                            QString::number(user), "com.rom1v.sndcpy"}));
        // No install/install-multiple or push: the existing version is preserved.
    }

    void userLookupFailure_data()
    {
        QTest::addColumn<QString>("output");
        QTest::addColumn<int>("exitCode");
        QTest::addColumn<bool>("archive");
        for (const bool archive : {false, true}) {
            const auto row = [archive](const char *name) { return QString("%1-%2").arg(name, archive ? "apks" : "apk").toLatin1(); };
            QTest::newRow(row("nonnumeric")) << "unexpected output" << 0 << archive;
            QTest::newRow(row("empty")) << "" << 0 << archive;
            QTest::newRow(row("negative")) << "-1" << 0 << archive;
            QTest::newRow(row("overflow")) << "999999999999999999" << 0 << archive;
            QTest::newRow(row("command-failed")) << "10" << 1 << archive;
        }
    }

    void userLookupFailure()
    {
        QFETCH(QString, output);
        QFETCH(int, exitCode);
        QFETCH(bool, archive);
        setState({{"userOutput", output}, {"userExitCode", exitCode}});
        FileHandler handler;
        QSignalSpy updates(&handler, &FileHandler::operationUpdated);
        handler.onInstallApkRequest("DROP-SERIAL", archive ? "missing.apks" : "missing.apk");
        QTRY_COMPARE_WITH_TIMEOUT(updates.count(), 2, operationTimeoutMs);
        QCOMPARE(updates.last().at(2).toInt(), 2);
        QCOMPARE(calls().size(), 1);
    }

    void lookupTimeoutDoesNotInstall()
    {
        setState({{"userDelayMs", 15000}});
        FileHandler handler;
        QSignalSpy updates(&handler, &FileHandler::operationUpdated);
        handler.onInstallApkRequest("DROP-SERIAL", "missing.apk");
        QTRY_COMPARE_WITH_TIMEOUT(updates.count(), 2, 12000);
        QCOMPARE(updates.last().at(2).toInt(), 2);
        QVERIFY(updates.last().at(1).toString().contains("timed out"));
        QCOMPARE(calls().size(), 1);
        QTest::qWait(50);
        QCOMPARE(updates.count(), 2);
    }

    void failuresDoNotFallBack_data()
    {
        QTest::addColumn<QString>("setting");
        QTest::addColumn<int>("commands");
        QTest::newRow("query-failed") << "packageQueryError" << 2;
        QTest::newRow("query-bad-output") << "packageQueryMalformed" << 2;
        QTest::newRow("existing-denied") << "existingInstallError" << 3;
        QTest::newRow("existing-bad-output") << "existingInstallMalformed" << 3;
        QTest::newRow("file-install-denied") << "fileInstallError" << 3;
    }

    void failuresDoNotFallBack()
    {
        QFETCH(QString, setting);
        QFETCH(int, commands);
        setState({{setting, true}, {"existing", setting != "fileInstallError"}});
        const QString path = m_directory.filePath("input/app.apk");
        writeFile(path, m_apk);
        FileHandler handler;
        QSignalSpy updates(&handler, &FileHandler::operationUpdated);
        handler.onInstallApkRequest("DROP-SERIAL", path);
        QTRY_COMPARE_WITH_TIMEOUT(updates.count(), 3, operationTimeoutMs);
        QCOMPARE(updates.last().at(2).toInt(), 2);
        QCOMPARE(calls().size(), commands);
    }

    void currentUserIsReadForEveryInstall()
    {
        const QString path = m_directory.filePath("input/app.apk");
        writeFile(path, m_apk);
        FileHandler handler;
        QSignalSpy updates(&handler, &FileHandler::operationUpdated);
        for (const int user : {10, 0, 10}) {
            setState({{"user", user}});
            updates.clear();
            handler.onInstallApkRequest("DROP-SERIAL", path);
            QTRY_COMPARE_WITH_TIMEOUT(updates.count(), 3, operationTimeoutMs);
            QCOMPARE(updates.last().at(2).toInt(), 1);
            QCOMPARE(calls().last().mid(3, 3), QStringList({"-r", "--user", QString::number(user)}));
        }
        QCOMPARE(calls().size(), 9);
    }

    void userIsPinnedBeforeArchiveExtraction()
    {
        const QString path = m_directory.filePath("input/app.apks");
        makeArchive(path, true);
        FileHandler handler;
        QSignalSpy updates(&handler, &FileHandler::operationUpdated);
        connect(&handler, &FileHandler::operationUpdated, this, [this](const QString &, const QString &message, int status) {
            if (status == 0 && message.contains("Android user 10")) setState({{"user", 0}, {"expectedUser", 10}});
        });
        handler.onInstallApkRequest("DROP-SERIAL", path);
        QTRY_COMPARE_WITH_TIMEOUT(updates.count(), 3, operationTimeoutMs);
        QCOMPARE(updates.last().at(2).toInt(), 1);
        QCOMPARE(calls().last().mid(3, 3), QStringList({"-r", "--user", "10"}));
    }

    void similarlyNamedPackageIsNotReused()
    {
        setState({{"substringOnly", true}});
        const QString path = m_directory.filePath("input/app.apk");
        writeFile(path, m_apk);
        FileHandler handler;
        QSignalSpy updates(&handler, &FileHandler::operationUpdated);
        handler.onInstallApkRequest("DROP-SERIAL", path);
        QTRY_COMPARE_WITH_TIMEOUT(updates.count(), 3, operationTimeoutMs);
        QCOMPARE(updates.last().at(2).toInt(), 1);
        QCOMPARE(calls().last().at(2), QString("install"));
    }

    void unreadableMetadataUsesNormalInstaller()
    {
        const QByteArray contents("test APK contents");
        setState({{"apkContents", QString::fromLatin1(contents.toBase64())}, {"existing", true}});
        const QString path = m_directory.filePath("input/app.apk");
        writeFile(path, contents);
        FileHandler handler;
        QSignalSpy updates(&handler, &FileHandler::operationUpdated);
        handler.onInstallApkRequest("DROP-SERIAL", path);
        QTRY_COMPARE_WITH_TIMEOUT(updates.count(), 3, operationTimeoutMs);
        QCOMPARE(updates.last().at(2).toInt(), 1);
        QCOMPARE(calls().size(), 2);
        QCOMPARE(calls().last().mid(2, 4), QStringList({"install", "-r", "--user", "10"}));
    }

    void missingSerialDoesNotRunAdb()
    {
        FileHandler handler;
        QSignalSpy updates(&handler, &FileHandler::operationUpdated);
        handler.onInstallApkRequest({}, "missing.apk");
        QCOMPARE(updates.count(), 2);
        QCOMPARE(updates.last().at(2).toInt(), 2);
        QVERIFY(calls().isEmpty());
    }

    void realBinaryManifestAndTruncations()
    {
        QProcess unzip;
        unzip.start("unzip", {"-p", QString::fromUtf8(TEST_APK_PATH), "AndroidManifest.xml"});
        QVERIFY(unzip.waitForFinished(5000));
        QCOMPARE(unzip.exitCode(), 0);
        const auto manifest = unzip.readAllStandardOutput();
        QCOMPARE(apkManifestPackage(manifest), QString("com.rom1v.sndcpy"));
        for (int i = 0; i < manifest.size(); ++i) QVERIFY(apkManifestPackage(manifest.left(i)).isEmpty());
        QByteArray corrupt = manifest;
        corrupt[12] = char(0xff); // Invalid string-pool chunk size.
        QVERIFY(apkManifestPackage(corrupt).isEmpty());
    }

    void utf8Manifests_data()
    {
        QTest::addColumn<QString>("package");
        QTest::addColumn<bool>("valid");
        QTest::newRow("regular") << "com.example.app" << true;
        QTest::newRow("long-utf8-length") << "com.example." + QString(140, 'a') << true;
        QTest::newRow("trailing-newline") << "com.example.app\n" << false;
        QTest::newRow("shell-metacharacters") << "com.example;reboot" << false;
        QTest::newRow("not-a-package") << "file-name.apk?" << false;
    }

    void utf8Manifests()
    {
        QFETCH(QString, package);
        QFETCH(bool, valid);
        const auto manifest = utf8Manifest(package);
        QCOMPARE(apkManifestPackage(manifest), valid ? package : QString());
        for (int i = 0; i < manifest.size(); ++i) QVERIFY(apkManifestPackage(manifest.left(i)).isEmpty());
    }
};

QTEST_GUILESS_MAIN(FileHandlerTest)
#include "filehandlertest.moc"
