#include "devicemanagementpanel.h"

#include <QComboBox>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

class DeviceManagementPanelTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_directory;
    QString m_statePath;
    QString m_adbPath;
    std::unique_ptr<DeviceManagementPanel> m_panel;
    QTableWidget *m_table = nullptr;
    QPushButton *m_refresh = nullptr;
    QPushButton *m_open = nullptr;
    QPushButton *m_clear = nullptr;
    QPushButton *m_uninstall = nullptr;
    QPushButton *m_toggle = nullptr;
    QLabel *m_version = nullptr;
    QLabel *m_status = nullptr;

    void state(const QString &scenario, int user = 10)
    {
        QFile file(m_statePath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            qFatal("Cannot create test state");
        }
        file.write(QJsonDocument(QJsonObject{{"scenario", scenario}, {"user", user}}).toJson());
    }

    void createPanel(const QString &scenario = QString(), const QString &serial = QStringLiteral("TEST-SERIAL"), int user = 10)
    {
        state(scenario, user);
        m_panel.reset(new DeviceManagementPanel(serial));
        m_table = m_panel->findChild<QTableWidget *>("appTable");
        m_refresh = m_panel->findChild<QPushButton *>("refreshAppsButton");
        m_open = m_panel->findChild<QPushButton *>("openAppButton");
        m_clear = m_panel->findChild<QPushButton *>("clearDataButton");
        m_uninstall = m_panel->findChild<QPushButton *>("uninstallButton");
        m_toggle = m_panel->findChild<QPushButton *>("togglePackageButton");
        m_version = m_panel->findChild<QLabel *>("selectedAppVersion");
        m_status = m_panel->findChild<QLabel *>("appStatus");
        m_panel->show();
    }

    bool select(const QString &package)
    {
        for (int row = 0; row < m_table->rowCount(); ++row) {
            if (m_table->item(row, 0)->data(Qt::UserRole).toString() == package && !m_table->isRowHidden(row)) {
                m_table->setCurrentCell(row, 0);
                m_table->selectRow(row);
                return true;
            }
        }
        return false;
    }

    QList<QStringList> commands() const
    {
        QList<QStringList> result;
        QFile log(m_statePath + ".log");
        if (log.open(QIODevice::ReadOnly)) {
            while (!log.atEnd()) {
                QStringList args;
                for (const auto &value : QJsonDocument::fromJson(log.readLine()).array()) {
                    args.append(value.toString());
                }
                result.append(args);
            }
        }
        return result;
    }

    void answerConfirmation(QMessageBox::StandardButton answer, bool disconnect = false,
                            const QString &package = QStringLiteral("com.example.alpha"),
                            const QString &prompt = QStringLiteral("Delete all app data"))
    {
        QTimer::singleShot(0, m_panel.get(), [this, answer, disconnect, package, prompt]() {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            // macOS ignores QMessageBox window titles. Check the visible action and exact target.
            if (!box) qFatal("Expected a modal package confirmation");
            const QString target = QStringLiteral("\n\nPackage: %1\nDevice: TEST-SERIAL\nAndroid user: 10").arg(package);
            if (!box->text().startsWith(prompt) || !box->text().endsWith(target)
                    || !box->button(answer) || !box->button(QMessageBox::Cancel)
                    || box->defaultButton() != box->button(QMessageBox::Cancel)) {
                box->reject();
                QFAIL("Unexpected package action, target or confirmation buttons");
            }
            if (disconnect) {
                m_panel->setDeviceAvailable(false);
            }
            box->button(answer)->click();
        });
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_directory.isValid());
        m_statePath = m_directory.filePath("state.json");
#ifdef Q_OS_WIN
        m_adbPath = m_directory.filePath("fake-adb.exe");
#else
        m_adbPath = m_directory.filePath("fake-adb");
#endif
        QVERIFY(QFile::copy(QString::fromUtf8(FAKE_ADB_PATH), m_adbPath));
        qputenv("QTSCRCPY_ADB_PATH", m_adbPath.toUtf8());
        qputenv("QTSCRCPY_TEST_STATE", m_statePath.toUtf8());
    }

    void cleanup()
    {
        // Keep session-cache tests isolated while allowing reopen within one test.
        if (m_panel) {
            m_panel->setDeviceAvailable(false);
        }
        m_panel.reset();
        QFile::remove(m_statePath + ".log");
        // Also restore after an assertion failure in the missing-binary test.
        if (!QFile::exists(m_adbPath)) {
            QFile::rename(m_adbPath + ".hidden", m_adbPath);
        }
    }

    void chunkedOutputAndUserScope()
    {
        createPanel("chunked");
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(m_status->text().startsWith("Apps loaded"));
        QVERIFY(m_panel->findChild<QLabel *>("deviceLabel")->text().contains("Android user: 10"));
        QCOMPARE(commands().size(), 4);
        for (const auto &command : commands()) {
            QCOMPARE(command.mid(0, 2), QStringList({"-s", "TEST-SERIAL"}));
            QVERIFY(!command.contains("packages"));
            if (command.contains("com.qtscrcpy.AppCatalog")) {
                QCOMPARE(command.mid(6), QStringList({"com.qtscrcpy.AppCatalog", "10", "all"}));
            }
        }
    }

    void switchAndroidUser()
    {
        createPanel("switch-delayed");
        QTRY_COMPARE(m_table->rowCount(), 7);
        auto *users = m_panel->findChild<QTabBar *>("userProfiles");
        QVERIFY(users && users->isVisible());
        QCOMPARE(users->count(), 5);
        QCOMPARE(users->tabData(users->currentIndex()).toInt(), 10);
        QVERIFY(users->tabText(2).contains("QA: TV"));
        QVERIFY(!users->isTabEnabled(3));
        QVERIFY(!users->isTabEnabled(4));
        QTest::mouseClick(users, Qt::LeftButton, Qt::NoModifier, users->tabRect(1).center());
        QTest::mouseClick(users, Qt::LeftButton, Qt::NoModifier, users->tabRect(3).center());
        QCOMPARE(commands().size(), 4);
        QVERIFY(select("com.example.alpha"));
        QTest::mouseClick(users, Qt::LeftButton, Qt::NoModifier, users->tabRect(0).center());
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_toggle->isEnabled());
        QVERIFY(!m_clear->isEnabled());
        QVERIFY(!m_uninstall->isEnabled());
        QVERIFY(!users->isEnabled());
        QCOMPARE(m_table->rowCount(), 0);
        QTRY_COMPARE(m_table->rowCount(), 7);
        const auto calls = commands();
        QCOMPARE(calls.at(4), QStringList({"-s", "TEST-SERIAL", "shell", "am", "switch-user", "0"}));
        QCOMPARE(calls.at(5).mid(3), QStringList({"am", "get-current-user"}));
        QCOMPARE(calls.at(6), calls.at(5));
        QCOMPARE(calls.last().mid(6), QStringList({"com.qtscrcpy.AppCatalog", "0", "all"}));
        QVERIFY(users->isEnabled());
        QCOMPARE(users->tabData(users->currentIndex()).toInt(), 0);
        QVERIFY(m_panel->findChild<QLabel *>("deviceLabel")->text().contains("Android user: 0"));
        QVERIFY(!m_clear->isEnabled());
        QVERIFY(select("com.example.alpha"));
        m_open->click();
        QTRY_VERIFY(m_status->text().startsWith("Launch requested"));
        const auto launch = commands().last();
        QCOMPARE(launch.at(launch.indexOf("--user") + 1), QString("0"));
    }

    void userSwitchDenied()
    {
        createPanel("switch-denied");
        QTRY_COMPARE(m_table->rowCount(), 7);
        auto *users = m_panel->findChild<QTabBar *>("userProfiles");
        QTest::mouseClick(users, Qt::LeftButton, Qt::NoModifier, users->tabRect(2).center());
        QTRY_VERIFY(m_status->text().contains("Cannot switch to Android user 11"));
        QVERIFY(m_status->isVisible());
        QCOMPARE(users->tabData(users->currentIndex()).toInt(), 10);
        QCOMPARE(commands().last().mid(6), QStringList({"com.qtscrcpy.AppCatalog", "10", "all"}));
        QVERIFY(select("com.example.alpha"));
        QVERIFY(m_open->isEnabled());
    }

    void userSwitchInterrupted()
    {
        createPanel("switch-pending");
        QTRY_COMPARE(m_table->rowCount(), 7);
        auto *users = m_panel->findChild<QTabBar *>("userProfiles");
        QTest::mouseClick(users, Qt::LeftButton, Qt::NoModifier, users->tabRect(2).center());
        QTRY_VERIFY(commands().size() >= 6);
        m_panel->setDeviceAvailable(false);
        m_panel->setDeviceAvailable(true);
        QTRY_VERIFY(m_status->text().contains("interrupted"));
        QVERIFY(!m_clear->isEnabled());
        QCOMPARE(m_table->rowCount(), 0);
        state("", 11);
        m_refresh->click();
        QTRY_COMPARE(m_table->rowCount(), 7);
        QCOMPARE(users->tabData(users->currentIndex()).toInt(), 11);
    }

    void userListDeniedStillLoadsApps()
    {
        createPanel("users-denied");
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(m_panel->findChild<QTabBar *>("userProfiles")->isHidden());
        QVERIFY(select("com.example.alpha"));
        QVERIFY(m_open->isEnabled());
    }

    void filterSortAndHiddenSelection()
    {
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(select("com.example.alpha"));
        QVERIFY(m_open->isEnabled());
        auto *filter = m_panel->findChild<QComboBox *>("appTypeFilter");
        auto *search = m_panel->findChild<QLineEdit *>("appSearch");
        auto *count = m_panel->findChild<QLabel *>("appCount");
        filter->setCurrentIndex(2);
        QCOMPARE(count->text(), QString("2 / 5 apps"));
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_clear->isEnabled());
        m_table->sortItems(0, Qt::DescendingOrder);
        QCOMPARE(count->text(), QString("2 / 5 apps"));
        for (int row = 0; row < m_table->rowCount(); ++row) {
            QCOMPARE(!m_table->isRowHidden(row), m_table->item(row, 1)->text() == "System"
                     && m_table->item(row, 2)->text() != "None");
        }
        filter->setCurrentIndex(1);
        search->setText("ALPHA");
        QCOMPARE(count->text(), QString("1 / 5 apps"));
        QVERIFY(select("com.example.alpha"));
        QVERIFY(m_open->isEnabled());
    }

    void appNamesIconsAndLauncherBadges()
    {
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(select("com.example.alpha"));
        const auto *app = m_table->item(m_table->currentRow(), 0);
        QCOMPARE(app->text(), QString("Alpha Notes"));
        const QImage image = app->icon().pixmap(96, 96).toImage();
        QVERIFY(!image.isNull());
        QCOMPARE(image.pixelColor(48, 48), QColor(56, 199, 164));
        QCOMPARE(m_panel->findChild<QLabel *>("selectedAppName")->text(), QString("Alpha Notes"));
        auto *search = m_panel->findChild<QLineEdit *>("appSearch");
        search->setText("notes");
        QCOMPARE(m_panel->findChild<QLabel *>("appCount")->text(), QString("1 / 5 apps"));
        search->clear();
        QVERIFY(select("com.example.dual"));
        QCOMPARE(m_table->item(m_table->currentRow(), 2)->text(), QString("Phone · TV"));
        QVERIFY(select("com.example.tv"));
        QCOMPARE(m_table->item(m_table->currentRow(), 2)->text(), QString("TV"));
        QVERIFY(select("com.example.alpha"));
        const QString screenshot = qEnvironmentVariable("QTSCRCPY_TEST_SCREENSHOT");
        if (!screenshot.isEmpty()) {
            QVERIFY(m_panel->grab().save(screenshot));
        }
    }

    void utf8LabelsAcrossAdbChunks()
    {
        createPanel("chunked-unicode");
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(select("com.example.alpha"));
        QCOMPARE(m_table->item(m_table->currentRow(), 0)->text(), QString::fromUtf8("Ghi ch\xC3\xBA \xF0\x9F\x93\xB1"));
    }

    void fallbackIcons_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto &name : {"missing-icon", "corrupt-icon", "large-icon"}) {
            QTest::newRow(name) << QString::fromLatin1(name);
        }
    }

    void fallbackIcons()
    {
        QFETCH(QString, scenario);
        createPanel(scenario);
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(select("com.example.alpha"));
        const QImage image = m_table->item(m_table->currentRow(), 0)->icon().pixmap(96, 96).toImage();
        QVERIFY(!image.isNull());
        QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
        QVERIFY(m_open->isEnabled());
    }

    void duplicateAppsAndMissingLabels_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::newRow("deduplicate") << "duplicate";
        QTest::newRow("missing-label") << "empty-label";
    }

    void duplicateAppsAndMissingLabels()
    {
        QFETCH(QString, scenario);
        createPanel(scenario);
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(select("com.example.alpha"));
        if (scenario == "empty-label") {
            QCOMPARE(m_table->item(m_table->currentRow(), 0)->text(), QString("com.example.alpha"));
        }
    }

    void phoneAndTvLaunch_data()
    {
        QTest::addColumn<QString>("package");
        QTest::addColumn<QString>("category");
        QTest::newRow("phone") << "com.example.alpha" << "android.intent.category.LAUNCHER";
        QTest::newRow("tv") << "com.example.tv" << "android.intent.category.LEANBACK_LAUNCHER";
    }

    void phoneAndTvLaunch()
    {
        QFETCH(QString, package);
        QFETCH(QString, category);
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(select(package));
        m_open->click();
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_clear->isEnabled());
        QVERIFY(!m_refresh->isEnabled());
        QTRY_VERIFY(m_status->text().startsWith("Launch requested"));
        const auto recorded = commands();
        QCOMPARE(recorded.size(), 5);
        const auto launch = recorded.last();
        QCOMPARE(launch.mid(0, 3), QStringList({"-s", "TEST-SERIAL", "shell"}));
        QVERIFY(launch.contains(category));
        QCOMPARE(launch.at(launch.indexOf("--user") + 1), QString("10"));
        QCOMPARE(launch.last(), "'" + package + "/.Main$Activity'");
    }

    void nonLaunchablePackagesAreExcluded()
    {
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        QCOMPARE(m_panel->findChild<QComboBox *>("appScopeFilter")->currentData().toBool(), false);
        QVERIFY(!select("com.example.service"));
        QVERIFY(!select("android"));
        for (const auto &command : commands()) {
            QVERIFY(!command.contains("packages"));
            QVERIFY(!command.contains("resolve-activity"));
        }
    }

    void googlePlayServicesVisibleWithoutLauncher()
    {
        createPanel("gms");
        QTRY_COMPARE(m_table->rowCount(), 8);
        const QString package = QStringLiteral("com.google.android.gms");
        QCOMPARE(m_panel->findChild<QLabel *>("appCount")->text(), QString("6 / 6 apps"));
        QVERIFY(select(package));
        QCOMPARE(m_table->item(m_table->currentRow(), 2)->text(), QString("None"));
        QVERIFY(!m_open->isEnabled());
        QVERIFY(m_clear->isEnabled());
        QVERIFY(m_uninstall->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(m_table, "cellDoubleClicked", Qt::DirectConnection,
                                         Q_ARG(int, m_table->currentRow()), Q_ARG(int, 0)));
        QVERIFY(m_clear->isEnabled());
        m_panel->findChild<QLineEdit *>("appSearch")->setText(package);
        QCOMPARE(m_panel->findChild<QLabel *>("appCount")->text(), QString("1 / 6 apps"));
        auto *type = m_panel->findChild<QComboBox *>("appTypeFilter");
        type->setCurrentIndex(1);
        QVERIFY(!select(package));
        QVERIFY(!m_uninstall->isEnabled());
        type->setCurrentIndex(2);
        QVERIFY(select(package));
        QCOMPARE(commands().size(), 4);
    }

    void selectedPackageVersions()
    {
        createPanel("gms");
        QTRY_COMPARE(m_table->rowCount(), 8);
        QVERIFY(select("com.google.android.gms"));
        QTRY_COMPARE(m_version->text(), QString("Current: 26.49.62 (180300-1040107430)  ·  versionCode 264962115\n"
                                                "System image: 23.10.15 (180306-517566699)  ·  versionCode 231015112"));
        QCOMPARE(commands().last(), QStringList({"-s", "TEST-SERIAL", "shell", "dumpsys", "package", "com.google.android.gms"}));
        const QString screenshot = qEnvironmentVariable("QTSCRCPY_TEST_VERSION_SCREENSHOT");
        if (!screenshot.isEmpty()) QVERIFY(m_panel->grab().save(screenshot));
        QVERIFY(select("com.example.alpha"));
        QTRY_COMPARE(m_version->text(), QString("Current: 1.2.3  ·  versionCode 4294967300"));
        QVERIFY(select("com.google.android.gms"));
        QVERIFY(m_version->text().contains("System image:"));
        QCOMPARE(commands().size(), 6);
        m_panel->setDeviceAvailable(false);
        QVERIFY(m_version->isHidden());
        QVERIFY(!m_toggle->isEnabled());
    }

    void versionSelectionChangesAndErrors()
    {
        createPanel("slow-version");
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(select("com.example.alpha"));
        QTRY_COMPARE(commands().size(), 5);
        QVERIFY(m_open->isEnabled());
        QVERIFY(select("com.example.tv"));
        QTRY_COMPARE(m_version->text(), QString("Current: 4.5.6  ·  versionCode 4294967300"));
        state("version-error");
        QVERIFY(select("com.android.settings"));
        QTRY_COMPARE(m_version->text(), QString("Version unavailable"));
        QVERIFY(m_open->isEnabled());
        state("headerless");
        m_refresh->click();
        QTRY_COMPARE(m_version->text(), QString("Current: 2.2  ·  versionCode 22\nOther version: 1.1  ·  versionCode 11"));
    }

    void togglePackage_data()
    {
        QTest::addColumn<QString>("package");
        QTest::addColumn<bool>("launcher");
        QTest::newRow("user-launcher") << "com.example.alpha" << true;
        QTest::newRow("system-no-launcher") << "com.google.android.gms" << false;
    }

    void togglePackage()
    {
        QFETCH(QString, package);
        QFETCH(bool, launcher);
        createPanel("gms");
        QTRY_COMPARE(m_table->rowCount(), 8);
        if (!launcher) {
            m_panel.reset();
            createPanel("gms");
            QTRY_VERIFY(m_status->text().startsWith("Apps loaded from cache"));
        }
        m_table->sortItems(0, Qt::DescendingOrder);
        QVERIFY(select(package));
        QCOMPARE(m_toggle->text(), QString("Disable…"));
        answerConfirmation(QMessageBox::Yes, false, package, "Disable this package");
        m_toggle->click();
        QVERIFY(!m_toggle->isEnabled());
        QTRY_VERIFY(m_status->text().startsWith("Disabled") && m_toggle->isEnabled());
        QVERIFY(commands().contains(QStringList({"-s", "TEST-SERIAL", "shell", "pm", "disable-user", "--user", "10", package})));
        QCOMPARE(m_panel->findChild<QLabel *>("selectedAppPackage")->text(), package);
        QCOMPARE(m_table->item(m_table->currentRow(), 2)->text(), QString("Disabled"));
        QVERIFY(!m_open->isEnabled());
        QCOMPARE(m_toggle->text(), QString("Enable…"));
        answerConfirmation(QMessageBox::Yes, false, package, "Enable this package");
        m_toggle->click();
        QTRY_VERIFY(m_status->text().startsWith("Enabled") && m_toggle->isEnabled());
        QVERIFY(commands().contains(QStringList({"-s", "TEST-SERIAL", "shell", "pm", "enable", "--user", "10", package})));
        QCOMPARE(m_panel->findChild<QLabel *>("selectedAppPackage")->text(), package);
        QCOMPARE(m_toggle->text(), QString("Disable…"));
        QCOMPARE(m_open->isEnabled(), launcher);
    }

    void togglePackageCancelledOrRejected()
    {
        createPanel("toggle-rejected");
        QTRY_COMPARE(m_table->rowCount(), 7);
        const QString package = QStringLiteral("com.example.alpha");
        QVERIFY(select(package));
        answerConfirmation(QMessageBox::Cancel, false, package, "Disable this package");
        m_toggle->click();
        QCOMPARE(commands().size(), 4);
        answerConfirmation(QMessageBox::Yes, false, package, "Disable this package");
        m_toggle->click();
        QTRY_VERIFY(m_status->text().contains("Could not change state"));
        QCOMPARE(m_toggle->text(), QString("Disable…"));
        QVERIFY(m_open->isEnabled());
        answerConfirmation(QMessageBox::Yes, true, package, "Disable this package");
        m_toggle->click();
        QVERIFY(!m_toggle->isEnabled());
        QCOMPARE(commands().size(), 5);
    }

    void allPackagesAndReturnToLaunchableApps()
    {
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        auto *scope = m_panel->findChild<QComboBox *>("appScopeFilter");
        const int initialCommands = commands().size();
        scope->setCurrentIndex(1);
        QVERIFY(scope->isEnabled());
        QCOMPARE(m_table->rowCount(), 7);
        QCOMPARE(commands().size(), initialCommands);
        QCOMPARE(commands().last().mid(6), QStringList({"com.qtscrcpy.AppCatalog", "10", "all"}));
        QCOMPARE(m_panel->findChild<QLabel *>("appCount")->text(), QString("7 / 7 packages"));
        QVERIFY(select("com.example.service"));
        QCOMPARE(m_table->item(m_table->currentRow(), 2)->text(), QString("None"));
        QVERIFY(!m_open->isEnabled());
        QVERIFY(m_clear->isEnabled());
        // Double-click is connected directly to openApp, bypassing the disabled button.
        const int commandCount = commands().size();
        QVERIFY(QMetaObject::invokeMethod(m_table, "cellDoubleClicked", Qt::DirectConnection,
                                         Q_ARG(int, m_table->currentRow()), Q_ARG(int, 0)));
        QCOMPARE(commands().size(), commandCount);
        answerConfirmation(QMessageBox::Yes, false, "com.example.service");
        m_clear->click();
        QTRY_VERIFY(m_status->text().startsWith("Data cleared"));
        QCOMPARE(commands().last(), QStringList({"-s", "TEST-SERIAL", "shell", "pm", "clear", "--user", "10", "com.example.service"}));
        auto *search = m_panel->findChild<QLineEdit *>("appSearch");
        search->setText("service");
        QCOMPARE(m_panel->findChild<QLabel *>("appCount")->text(), QString("1 / 7 packages"));
        search->clear();
        auto *type = m_panel->findChild<QComboBox *>("appTypeFilter");
        type->setCurrentIndex(2);
        QVERIFY(select("android"));
        QVERIFY(!select("com.example.service"));
        QCOMPARE(m_panel->findChild<QLabel *>("appCount")->text(), QString("3 / 7 packages"));
        type->setCurrentIndex(0);
        QVERIFY(select("com.example.alpha"));
        QVERIFY(m_open->isEnabled());
        scope->setCurrentIndex(0);
        QCOMPARE(m_table->rowCount(), 7);
        QCOMPARE(commands().size(), initialCommands + 1); // Only the explicit clear-data action.
        QCOMPARE(m_panel->findChild<QLabel *>("appCount")->text(), QString("5 / 5 apps"));
        QVERIFY(!select("com.example.service"));
        QVERIFY(!select("android"));
    }

    void reopenedPanelUsesCacheAndRefreshReplacesIt()
    {
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        QCOMPARE(commands().size(), 4);
        m_panel.reset();
        createPanel();
        QTRY_VERIFY(m_status->text().startsWith("Apps loaded from cache"));
        QCOMPARE(m_table->rowCount(), 7);
        QCOMPARE(commands().size(), 6);
        QCOMPARE(commands().at(4), QStringList({"-s", "TEST-SERIAL", "shell", "am", "get-current-user"}));
        QCOMPARE(commands().last(), QStringList({"-s", "TEST-SERIAL", "shell", "pm", "list", "users"}));
        auto *scope = m_panel->findChild<QComboBox *>("appScopeFilter");
        scope->setCurrentIndex(1);
        m_table->sortItems(0, Qt::DescendingOrder);
        m_panel->findChild<QLineEdit *>("appSearch")->setText("service");
        QVERIFY(select("com.example.service"));
        QCOMPARE(commands().size(), 6);
        state("package-installed");
        m_refresh->click();
        // Keep browsing the existing cache while the replacement loads.
        QCOMPARE(m_table->rowCount(), 7);
        QVERIFY(m_table->isEnabled());
        QVERIFY(scope->isEnabled());
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_clear->isEnabled());
        QTRY_COMPARE(m_table->rowCount(), 8);
        QTRY_VERIFY(m_refresh->isEnabled());
        QCOMPARE(commands().size(), 10);
        m_panel->findChild<QLineEdit *>("appSearch")->clear();
        QVERIFY(select("com.example.new"));
        m_panel.reset();
        createPanel();
        QTRY_VERIFY(m_status->text().startsWith("Apps loaded from cache"));
        QCOMPARE(m_table->rowCount(), 8);
        QCOMPARE(commands().size(), 12);
        QVERIFY(select("com.example.new"));
    }

    void cacheIsScopedToAndroidUser()
    {
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        m_panel.reset();
        createPanel(QString(), "TEST-SERIAL", 11);
        QTRY_COMPARE(m_table->rowCount(), 7);
        QCOMPARE(commands().size(), 8);
        QVERIFY(m_panel->findChild<QLabel *>("deviceLabel")->text().contains("Android user: 11"));
        QCOMPARE(commands().last().mid(6), QStringList({"com.qtscrcpy.AppCatalog", "11", "all"}));
    }

    void cacheIsScopedToDevice()
    {
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        m_panel.reset();
        createPanel(QString(), "OTHER-SERIAL");
        QTRY_COMPARE(m_table->rowCount(), 7);
        QCOMPARE(commands().size(), 8);
        QCOMPARE(commands().last().mid(0, 2), QStringList({"-s", "OTHER-SERIAL"}));
        m_panel->setDeviceAvailable(false);
        m_panel.reset();
        createPanel();
        QTRY_VERIFY(m_status->text().startsWith("Apps loaded from cache"));
        QCOMPARE(commands().size(), 10);
    }

    void reconnectInvalidatesReopenCache()
    {
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        m_panel->setDeviceAvailable(false);
        m_panel->setDeviceAvailable(true);
        m_panel.reset();
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        QCOMPARE(commands().size(), 8);
        QVERIFY(!m_status->text().contains("from cache"));
    }

    void allPackagesRejectInvalidLaunchers_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto &name : {"missing-component", "missing-category", "foreign-component", "invalid-category", "invalid-package", "missing-enabled"}) {
            QTest::newRow(name) << QString::fromLatin1(name);
        }
    }

    void allPackagesRejectInvalidLaunchers()
    {
        QFETCH(QString, scenario);
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        state(scenario);
        m_refresh->click();
        QTRY_VERIFY(m_status->text().startsWith("Error:"));
        QCOMPARE(m_table->rowCount(), 7); // Failed refresh preserves the previous snapshot.
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_clear->isEnabled());
    }

    void semanticLaunchError()
    {
        createPanel("launch-error");
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(select("com.example.alpha"));
        m_open->click();
        QTRY_VERIFY(m_status->text().contains("Could not open"));
        QVERIFY(m_refresh->isEnabled());
    }

    void clearData_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<bool>("confirm");
        QTest::addColumn<bool>("disconnect");
        QTest::newRow("cancel") << "" << false << false;
        QTest::newRow("success") << "" << true << false;
        QTest::newRow("semantic-error") << "clear-error" << true << false;
        QTest::newRow("disconnect-during-confirmation") << "" << true << true;
    }

    void clearData()
    {
        QFETCH(QString, scenario);
        QFETCH(bool, confirm);
        QFETCH(bool, disconnect);
        createPanel(scenario);
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(select("com.example.alpha"));
        answerConfirmation(confirm ? QMessageBox::Yes : QMessageBox::Cancel, disconnect);
        m_clear->click();
        if (!confirm || disconnect) {
            QCOMPARE(commands().size(), 4);
        } else {
            QTRY_VERIFY(m_status->text().contains(scenario.isEmpty() ? "Data cleared" : "Could not clear"));
            QCOMPARE(commands().last(), QStringList({"-s", "TEST-SERIAL", "shell", "pm", "clear", "--user", "10", "com.example.alpha"}));
        }
    }

    void uninstallNonLauncherForDisplayedUser()
    {
        createPanel("gms");
        QTRY_COMPARE(m_table->rowCount(), 8);
        const QString package = QStringLiteral("com.google.android.gms");
        m_table->sortItems(0, Qt::DescendingOrder);
        QVERIFY(select(package));
        answerConfirmation(QMessageBox::Yes, false, package, "Uninstall this package");
        m_uninstall->click();
        QVERIFY(!m_uninstall->isEnabled());
        QVERIFY(!m_clear->isEnabled());
        QTRY_COMPARE(m_table->rowCount(), 7);
        QCOMPARE(commands().last(), QStringList({"-s", "TEST-SERIAL", "shell", "pm", "uninstall", "--user", "10", package}));
        QCOMPARE(m_status->text(), QString("Uninstalled com.google.android.gms for Android user 10."));
        QCOMPARE(m_panel->findChild<QLabel *>("appCount")->text(), QString("5 / 5 apps"));
        QVERIFY(!m_uninstall->isEnabled());
        m_panel->findChild<QComboBox *>("appScopeFilter")->setCurrentIndex(1);
        QVERIFY(!select(package));
        QVERIFY(select("com.example.service"));
        QVERIFY(m_uninstall->isEnabled());
        m_panel.reset();
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        QCOMPARE(commands().size(), 9); // A fresh catalog replaces the pre-uninstall cache.
    }

    void uninstallCancelledOrRejected()
    {
        createPanel("uninstall-error");
        QTRY_COMPARE(m_table->rowCount(), 7);
        const QString package = QStringLiteral("com.example.alpha");
        QVERIFY(select(package));
        answerConfirmation(QMessageBox::Cancel, false, package, "Uninstall this package");
        m_uninstall->click();
        QCOMPARE(commands().size(), 4);
        answerConfirmation(QMessageBox::Yes, false, package, "Uninstall this package");
        m_uninstall->click();
        QTRY_VERIFY(m_status->text().contains("DELETE_FAILED_DEVICE_POLICY_MANAGER"));
        QCOMPARE(m_table->rowCount(), 7);
        QVERIFY(select(package));
        QVERIFY(m_uninstall->isEnabled());
        answerConfirmation(QMessageBox::Yes, true, package, "Uninstall this package");
        m_uninstall->click();
        QVERIFY(!m_uninstall->isEnabled());
        QCOMPARE(commands().size(), 5);
    }

    void loadFailures_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto &name : {"offline", "unauthorized", "bad-user", "malformed", "push-error", "catalog-error", "user-mismatch", "invalid-version", "foreign-component", "invalid-category", "invalid-package"}) {
            QTest::newRow(name) << QString::fromLatin1(name);
        }
    }

    void loadFailures()
    {
        QFETCH(QString, scenario);
        createPanel(scenario);
        QTRY_VERIFY(m_status->text().startsWith("Error:"));
        QCOMPARE(m_table->rowCount(), 0);
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_clear->isEnabled());
        QVERIFY(m_refresh->isEnabled());
        state("");
        m_refresh->click();
        QTRY_VERIFY(m_refresh->isEnabled());
        QTRY_COMPARE(m_table->rowCount(), 7);
    }

    void emptyList()
    {
        createPanel("empty");
        QTRY_VERIFY(m_status->text().startsWith("Apps loaded"));
        QCOMPARE(m_table->rowCount(), 0);
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_clear->isEnabled());
    }

    void reconnectRequiresRefresh()
    {
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(select("com.example.alpha"));
        m_panel->setDeviceAvailable(false);
        QVERIFY(!m_open->isEnabled());
        m_panel->setDeviceAvailable(true);
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_clear->isEnabled());
        QVERIFY(!m_panel->findChild<QTabBar *>("userProfiles")->isEnabled());
        state("", 11);
        m_refresh->click();
        QTRY_VERIFY(m_refresh->isEnabled());
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(m_panel->findChild<QLabel *>("deviceLabel")->text().contains("Android user: 11"));
        QVERIFY(m_panel->findChild<QTabBar *>("userProfiles")->isEnabled());
        QVERIFY(select("com.example.alpha"));
        QVERIFY(m_open->isEnabled());
    }

    void timeoutAndRecovery()
    {
        createPanel("slow");
        QTRY_COMPARE(commands().size(), 1);
        m_panel->findChild<QTimer *>("commandTimeout")->start(30);
        QTRY_VERIFY(m_status->text().contains("timed out"));
        QVERIFY(m_refresh->isEnabled());
        state("");
        m_refresh->click();
        QTRY_VERIFY(m_refresh->isEnabled());
        QTRY_COMPARE(m_table->rowCount(), 7);
    }

    void reconnectDuringLoadRequiresAnotherRefresh()
    {
        createPanel("delayed");
        QTRY_COMPARE(commands().size(), 1);
        m_panel->setDeviceAvailable(false);
        m_panel->setDeviceAvailable(true);
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(m_status->text().contains("connection changed"));
        QVERIFY(select("com.example.alpha"));
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_clear->isEnabled());
        state("");
        m_refresh->click();
        QTRY_VERIFY(m_refresh->isEnabled());
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(select("com.example.alpha"));
        QVERIFY(m_open->isEnabled());
    }

    void missingBinaryAndRecovery()
    {
        // Prime the shared ADB path cache, then simulate removal of the configured binary.
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 7);
        QVERIFY(QFile::rename(m_adbPath, m_adbPath + ".hidden"));
        m_refresh->click();
        QTRY_VERIFY(m_status->text().contains("could not be started"));
        QVERIFY(!m_open->isEnabled());
        QVERIFY(QFile::rename(m_adbPath + ".hidden", m_adbPath));
        m_refresh->click();
        QTRY_VERIFY(m_refresh->isEnabled());
        QTRY_COMPARE(m_table->rowCount(), 7);
    }

    void closeWhileLoading()
    {
        createPanel("slow");
        QTRY_COMPARE(commands().size(), 1);
        QPointer<DeviceManagementPanel> panel = m_panel.release();
        panel->close();
        QTRY_VERIFY(panel.isNull());
    }
};

QTEST_MAIN(DeviceManagementPanelTest)
#include "devicemanagementpaneltest.moc"
