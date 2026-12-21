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
    if (command == QStringList({"pm", "list", "users"})) {
        if (scenario == "users-denied") {
            output("SecurityException: permission denied\n", stderr);
            return 1;
        }
        output("Users:\r\n\tUserInfo{0:Owner:c13} running\r\n"
               "\tUserInfo{10:Jimmy:410} running\n\tUserInfo{11:QA: TV:410}\n"
               "\tUserInfo{12:Work:1030} running\n\tUserInfo{13:Paused:450}\n"
               "\tUserInfo{13:Duplicate:410}\n\tUserInfo{bad:Invalid:410}\n");
        return 0;
    }
    if (command.size() == 3 && command.mid(0, 2) == QStringList({"am", "switch-user"})) {
        if (scenario == "switch-denied") {
            output("Error: Failed to switch to user " + command.last().toUtf8() + "\n");
            return 0;
        }
        if (scenario == "switch-pending") return 0;
        auto updated = state;
        updated[scenario == "switch-delayed" ? "pendingUser" : "user"] = command.last().toInt();
        stateFile.close();
        if (!stateFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 98;
        stateFile.write(QJsonDocument(updated).toJson());
        return 0;
    }
    if (command == QStringList({"am", "get-current-user"})) {
        if (state.contains("pendingUser")) {
            auto updated = state;
            updated["user"] = updated.take("pendingUser");
            stateFile.close();
            if (!stateFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 98;
            stateFile.write(QJsonDocument(updated).toJson());
        }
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
            if (scenario == "gms") {
                apps.append(QJsonObject{{"package", "com.google.android.gms"}, {"label", "Google Play services"},
                                       {"system", true}, {"tv", false}, {"component", ""}, {"category", ""}});
            }
        }
        for (int i = 0; i < apps.size(); ++i) {
            auto app = apps.at(i).toObject();
            const bool enabled = app.value("package").toString() != state.value("disabledPackage").toString();
            app["enabled"] = enabled;
            if (!enabled) {
                app["component"] = "";
                app["category"] = "";
                app["tv"] = false;
            }
            apps[i] = app;
        }
        auto first = apps.at(0).toObject();
        if (scenario == "missing-enabled") first.remove("enabled");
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
        if (scenario == "package-installed") {
            auto added = entry("com.example.new", "New App", false, false);
            added["enabled"] = true;
            apps.append(added);
        }
        if (scenario == "empty") apps = QJsonArray();
        QJsonObject root{{"version", 2}, {"user", state.value("user").toInt(10)}, {"apps", apps}};
        if (scenario == "user-mismatch") root["user"] = 99;
        if (scenario == "invalid-version") root["version"] = 99;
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
    if (command.size() == 3 && command.mid(0, 2) == QStringList({"dumpsys", "package"})) {
        if (scenario == "version-error") {
            output("Permission Denial\n");
            return 0;
        }
        const QByteArray package = command.last().toUtf8();
        if (package == "com.google.android.gms") {
            output("  Scheme: \"version\"\nPackages:\n  Package [com.google.android.gms] (abc):\n"
                   "    versionCode=264962115 minSdk=30 targetSdk=37\n"
                   "    versionName=26.49.62 (180300-1040107430)\n"
                   "    signatures=PackageSignatures{12fc492 version:3}\n"
                   "Hidden system packages:\n  Package [com.google.android.gms] (def):\n"
                   "    versionCode=231015112 minSdk=30 targetSdk=33\n"
                   "    versionName=23.10.15 (180306-517566699)\n");
        } else if (scenario == "headerless") {
            output("versionCode=22 minSdk=30\nversionName=2.2\nversionCode=11 minSdk=29\nversionName=1.1\n");
        } else {
            if (scenario == "slow-version" && package == "com.example.alpha") QThread::msleep(900);
            output("Packages:\n  Package [com.other] (aaa):\n    versionCode=123\n    versionName=wrong\n"
                   "  Package [" + package + "] (bbb):\n    versionCode=4294967300 minSdk=23\n    versionName="
                   + (package == "com.example.alpha" ? "1.2.3" : "4.5.6") + "\n");
        }
        return 0;
    }
    if (command.size() == 5 && command.first() == "pm" && command.at(2) == "--user"
            && (command.at(1) == "enable" || command.at(1) == "disable-user")) {
        const bool enable = command.at(1) == "enable";
        if (scenario == "toggle-rejected") {
            output("Package " + command.last().toUtf8() + " new state: default\n");
            return 0;
        }
        auto updated = state;
        updated["disabledPackage"] = enable ? QString() : command.last();
        stateFile.close();
        if (!stateFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 97;
        stateFile.write(QJsonDocument(updated).toJson());
        output("Package " + command.last().toUtf8() + " new state: " + (enable ? "enabled\n" : "disabled-user\n"));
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
    if (command.size() == 5 && command.mid(0, 3) == QStringList({"pm", "uninstall", "--user"})) {
        output(scenario == "uninstall-error" ? "Failure [DELETE_FAILED_DEVICE_POLICY_MANAGER]\n" : "Success\n");
        return 0;
    }
    output("Unexpected fake adb command\n", stderr);
    return 94;
}
