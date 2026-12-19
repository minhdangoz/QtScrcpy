#include <QCoreApplication>
#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>

#include <cstdio>

namespace {
void output(const QByteArray &text, FILE *stream = stdout)
{
    fwrite(text.constData(), 1, static_cast<size_t>(text.size()), stream);
    fflush(stream);
}
}

// A strict local test double. Unknown commands fail; it never invokes a real adb.
int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments().mid(1);
    const QString statePath = qEnvironmentVariable("QTSCRCPY_TEST_STATE");
    QFile stateFile(statePath);
    if (statePath.isEmpty() || !stateFile.open(QIODevice::ReadOnly)) {
        return 90;
    }
    const auto state = QJsonDocument::fromJson(stateFile.readAll()).object();
    const QString scenario = state.value("scenario").toString();
    const QString installUser = QString::number(state.value("expectedUser").toInt(state.value("user").toInt(10)));
    QFile log(statePath + ".log");
    if (!log.open(QIODevice::WriteOnly | QIODevice::Append)) {
        return 91;
    }
    log.write(QJsonDocument(QJsonArray::fromStringList(args)).toJson(QJsonDocument::Compact) + '\n');
    log.close();
    if (scenario == "file-handler" && args.size() >= 4 && args.at(0) == "-s" && args.at(1) == "DROP-SERIAL") {
        if (args.mid(2) == QStringList({"shell", "am", "get-current-user"})) {
            QThread::msleep(state.value("userDelayMs").toInt());
            output(state.contains("userOutput") ? state.value("userOutput").toString().toUtf8()
                                                 : QByteArray::number(state.value("user").toInt(10)) + '\n');
            return state.value("userExitCode").toInt();
        }
        if (args.mid(2, 6) == QStringList({"shell", "pm", "list", "packages", "-u", "--user"})
                && args.size() == 10 && args.at(8) == "all") {
            if (state.value("packageQueryError").toBool()) {
                output("error: device offline\n", stderr);
                return 1;
            }
            if (state.value("packageQueryMalformed").toBool()) output("Error: permission denied\n");
            else if (state.value("existing").toBool()) output("package:" + args.at(9).toUtf8() + '\n');
            else if (state.value("substringOnly").toBool()) output("package:" + args.at(9).toUtf8() + ".other\n");
            return 0;
        }
        if (args.mid(2, 4) == QStringList({"shell", "pm", "install-existing", "--user"}) && args.size() == 8
                && args.at(6) == installUser && state.value("existing").toBool()) {
            if (state.value("existingInstallError").toBool()) {
                output("SecurityException: install not allowed\n", stderr);
                return 1;
            }
            if (state.value("existingInstallMalformed").toBool()) output("Error: install failed\n");
            else output("Package " + args.at(7).toUtf8() + " installed for user: " + args.at(6).toUtf8() + '\n');
            return 0;
        }
        if ((args.at(2) == "install" || args.at(2) == "install-multiple") && args.size() >= 7
                && args.mid(3, 2) == QStringList({"-r", "--user"})
                && args.at(5) == installUser) {
            // The installer must keep extracted files alive until ADB reads them.
            QThread::msleep(30);
            const QByteArray expected = state.contains("apkContents")
                    ? QByteArray::fromBase64(state.value("apkContents").toString().toLatin1()) : QByteArray("test APK contents");
            for (const auto &path : args.mid(6)) {
                QFile apk(path);
                if (!apk.open(QIODevice::ReadOnly) || apk.readAll() != expected) return 96;
            }
            if (state.value("fileInstallError").toBool()) {
                output("Failure [INSTALL_FAILED_USER_RESTRICTED]\n", stderr);
                return 1;
            }
            output("Success\n");
            return 0;
        }
        if (args.at(2) == "push" && args.size() == 5 && QFile::exists(args.at(3))) {
            output("1 file pushed\n");
            return 0;
        }
    }
    if (args == QStringList({"devices"})) {
        if (scenario == "discovery-stall") QThread::sleep(10);
        output("List of devices attached\n");
        for (const auto &serial : state.value("devices").toArray()) {
            output(serial.toString().toUtf8() + "\tdevice\n");
        }
        return 0;
    }
    if (args.size() == 5 && args.at(0) == "-s" && !args.at(1).isEmpty() && args.at(2) == "push") {
        QFile dex(args.at(3));
        if (!dex.open(QIODevice::ReadOnly) || dex.read(4) != "dex\n") {
            return 95;
        }
        if (scenario == "push-error") {
            output("error: permission denied\n", stderr);
            return 1;
        }
        output("1 file pushed\n");
        return 0;
    }
    if (args.size() < 3 || args.at(0) != "-s" || args.at(1).isEmpty() || args.at(2) != "shell") {
        output("Unpinned or unknown command\n", stderr);
        return 92;
    }
    const QStringList command = args.mid(3);
    if (scenario == "offline" || scenario == "unauthorized") {
        output(scenario == "offline" ? "error: device offline\n" : "error: device unauthorized\n", stderr);
        return 1;
    }
    if (scenario == "slow" || scenario == "delayed") {
        if (scenario == "delayed") {
            QThread::msleep(60);
        } else {
            QThread::sleep(10);
        }
    }
    if (command == QStringList({"am", "get-current-user"})) {
        output(scenario == "bad-user" ? "unexpected output\n" : QByteArray::number(state.value("user").toInt(10)) + '\n');
        return 0;
    }
    if ((command.size() == 5 || (command.size() == 6 && command.last() == "all"))
            && command.at(0).startsWith("CLASSPATH=/data/local/tmp/qtscrcpy-app-catalog-")
            && command.at(1) == "app_process" && command.at(3) == "com.qtscrcpy.AppCatalog") {
        if (scenario == "catalog-error") {
            output("SecurityException: permission denied\n", stderr);
            return 1;
        }
        QImage image(scenario == "large-icon" ? 300 : 96, scenario == "large-icon" ? 300 : 96, QImage::Format_ARGB32);
        image.fill(qRgb(56, 199, 164));
        QByteArray png;
        QBuffer pngBuffer(&png);
        pngBuffer.open(QIODevice::WriteOnly);
        image.save(&pngBuffer, "PNG");
        const QString icon = scenario == "corrupt-icon" ? "invalid-image" : QString::fromLatin1(png.toBase64());
        const auto entry = [&icon](const QString &package, const QString &label, bool system, bool tv, bool phone = true) {
            return QJsonObject{{"package", package}, {"label", label}, {"system", system}, {"tv", tv},
                {"component", package + "/.Main$Activity"},
                {"category", phone ? "android.intent.category.LAUNCHER" : "android.intent.category.LEANBACK_LAUNCHER"}, {"icon", icon}};
        };
        QJsonArray apps{
            entry("com.example.alpha", "Alpha Notes", false, false),
            entry("com.example.tv", "TV Player", false, true, false),
            entry("com.example.dual", "Dual Launcher", false, true),
            entry("com.android.settings", "Settings", true, false),
            entry("com.android.camera", "Camera", true, false)
        };
        if (command.last() == "all") {
            apps.append(QJsonObject{{"package", "com.example.service"}, {"label", "Background Service"},
                                   {"system", false}, {"tv", false}, {"component", ""}, {"category", ""}});
            apps.append(QJsonObject{{"package", "android"}, {"label", "Android System"},
                                   {"system", true}, {"tv", false}, {"component", ""}, {"category", ""}});
        }
        auto first = apps.at(0).toObject();
        if (scenario == "foreign-component") first["component"] = "com.other.app/.MainActivity";
        if (scenario == "invalid-category") first["category"] = "android.intent.category.HOME";
        if (scenario == "missing-component") first["component"] = "";
        if (scenario == "missing-category") first["category"] = "";
        if (scenario == "invalid-package") first["package"] = "com.example.alpha;reboot";
        if (scenario == "empty-label") first["label"] = "";
        if (scenario == "chunked-unicode") first["label"] = QString::fromUtf8("Ghi ch\xC3\xBA \xF0\x9F\x93\xB1");
        if (scenario == "missing-icon") first.remove("icon");
        apps[0] = first;
        if (scenario == "duplicate") apps.append(first);
        if (scenario == "package-installed") apps.append(entry("com.example.new", "New App", false, false));
        if (scenario == "empty") apps = QJsonArray();
        QJsonObject root{{"version", 1}, {"user", state.value("user").toInt(10)}, {"apps", apps}};
        if (scenario == "user-mismatch") root["user"] = 99;
        if (scenario == "invalid-version") root["version"] = 2;
        if (scenario == "malformed") {
            output("invalid-json\n");
            return 0;
        }
        const QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Compact) + '\n';
        if (scenario == "chunked-unicode") {
            const int split = json.indexOf("\xC3\xBA") + 1;
            output(json.left(split));
            QThread::msleep(50);
            output(json.mid(split));
        } else if (scenario == "chunked") {
            const int split = json.size() / 3;
            output(json.left(split));
            QThread::msleep(50);
            output(json.mid(split, split));
            QThread::msleep(50);
            output(json.mid(split * 2));
        } else {
            output(json);
        }
        return 0;
    }
    if (command.size() == 12 && command.mid(0, 3) == QStringList({"am", "start", "--user"})) {
        output("Starting: Intent { act=android.intent.action.MAIN }\n");
        if (scenario == "launch-error") {
            output("Error: Activity not started, permission denied\n", stderr);
        }
        return 0;
    }
    if (command.size() == 5 && command.mid(0, 3) == QStringList({"pm", "clear", "--user"})) {
        output(scenario == "clear-error" ? "Failed\n" : "Success\n");
        return 0;
    }
    output("Unexpected fake adb command\n", stderr);
    return 94;
}
