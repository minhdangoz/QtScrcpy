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
    QLabel *m_status = nullptr;

    void state(const QString &scenario, int user = 10)
    {
        QFile file(m_statePath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            qFatal("Cannot create test state");
        }
        file.write(QJsonDocument(QJsonObject{{"scenario", scenario}, {"user", user}}).toJson());
    }

    void createPanel(const QString &scenario = QString())
    {
        state(scenario);
        m_panel.reset(new DeviceManagementPanel("TEST-SERIAL"));
        m_table = m_panel->findChild<QTableWidget *>("appTable");
        m_refresh = m_panel->findChild<QPushButton *>("refreshAppsButton");
        m_open = m_panel->findChild<QPushButton *>("openAppButton");
        m_clear = m_panel->findChild<QPushButton *>("clearDataButton");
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

    void answerConfirmation(QMessageBox::StandardButton answer, bool disconnect = false)
    {
        QTimer::singleShot(0, m_panel.get(), [this, answer, disconnect]() {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!box) {
                qFatal("Clear data confirmation was not shown");
            }
            if (!box->text().contains("TEST-SERIAL") || !box->text().contains("com.example.alpha")
                    || !box->text().contains("10") || box->defaultButton() != box->button(QMessageBox::Cancel)) {
                qFatal("Clear data confirmation did not identify the target or default to Cancel");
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
        QTRY_COMPARE(m_table->rowCount(), 5);
        QVERIFY(m_status->text().startsWith("Apps loaded"));
        QVERIFY(m_panel->findChild<QLabel *>("deviceLabel")->text().contains("Android user: 10"));
        QCOMPARE(commands().size(), 3);
        for (const auto &command : commands()) {
            QCOMPARE(command.mid(0, 2), QStringList({"-s", "TEST-SERIAL"}));
            QVERIFY(!command.contains("packages"));
            if (command.contains("com.qtscrcpy.AppCatalog")) {
                QCOMPARE(command.last(), QString("10"));
            }
        }
    }

    void filterSortAndHiddenSelection()
    {
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 5);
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
            QCOMPARE(!m_table->isRowHidden(row), m_table->item(row, 1)->text() == "System");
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
        QTRY_COMPARE(m_table->rowCount(), 5);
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
        QTRY_COMPARE(m_table->rowCount(), 5);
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
        QTRY_COMPARE(m_table->rowCount(), 5);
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
        QTRY_COMPARE(m_table->rowCount(), 5);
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
        QTRY_COMPARE(m_table->rowCount(), 5);
        QVERIFY(select(package));
        m_open->click();
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_clear->isEnabled());
        QVERIFY(!m_refresh->isEnabled());
        QTRY_VERIFY(m_status->text().startsWith("Launch requested"));
        const auto recorded = commands();
        QCOMPARE(recorded.size(), 4);
        const auto launch = recorded.last();
        QCOMPARE(launch.mid(0, 3), QStringList({"-s", "TEST-SERIAL", "shell"}));
        QVERIFY(launch.contains(category));
        QCOMPARE(launch.at(launch.indexOf("--user") + 1), QString("10"));
        QCOMPARE(launch.last(), "'" + package + "/.Main$Activity'");
    }

    void nonLaunchablePackagesAreExcluded()
    {
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 5);
        QVERIFY(!select("com.example.service"));
        QVERIFY(!select("android"));
        for (const auto &command : commands()) {
            QVERIFY(!command.contains("packages"));
            QVERIFY(!command.contains("resolve-activity"));
        }
    }

    void semanticLaunchError()
    {
        createPanel("launch-error");
        QTRY_COMPARE(m_table->rowCount(), 5);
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
        QTRY_COMPARE(m_table->rowCount(), 5);
        QVERIFY(select("com.example.alpha"));
        answerConfirmation(confirm ? QMessageBox::Yes : QMessageBox::Cancel, disconnect);
        m_clear->click();
        if (!confirm || disconnect) {
            QCOMPARE(commands().size(), 3);
        } else {
            QTRY_VERIFY(m_status->text().contains(scenario.isEmpty() ? "Data cleared" : "Could not clear"));
            QCOMPARE(commands().last(), QStringList({"-s", "TEST-SERIAL", "shell", "pm", "clear", "--user", "10", "com.example.alpha"}));
        }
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
        QTRY_COMPARE(m_table->rowCount(), 5);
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
        QTRY_COMPARE(m_table->rowCount(), 5);
        QVERIFY(select("com.example.alpha"));
        m_panel->setDeviceAvailable(false);
        QVERIFY(!m_open->isEnabled());
        m_panel->setDeviceAvailable(true);
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_clear->isEnabled());
        state("", 11);
        m_refresh->click();
        QTRY_COMPARE(m_table->rowCount(), 5);
        QVERIFY(m_panel->findChild<QLabel *>("deviceLabel")->text().contains("Android user: 11"));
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
        QTRY_COMPARE(m_table->rowCount(), 5);
    }

    void reconnectDuringLoadRequiresAnotherRefresh()
    {
        createPanel("delayed");
        QTRY_COMPARE(commands().size(), 1);
        m_panel->setDeviceAvailable(false);
        m_panel->setDeviceAvailable(true);
        QTRY_COMPARE(m_table->rowCount(), 5);
        QVERIFY(m_status->text().contains("connection changed"));
        QVERIFY(select("com.example.alpha"));
        QVERIFY(!m_open->isEnabled());
        QVERIFY(!m_clear->isEnabled());
        state("");
        m_refresh->click();
        QTRY_COMPARE(m_table->rowCount(), 5);
        QVERIFY(select("com.example.alpha"));
        QVERIFY(m_open->isEnabled());
    }

    void missingBinaryAndRecovery()
    {
        // Prime the shared ADB path cache, then simulate removal of the configured binary.
        createPanel();
        QTRY_COMPARE(m_table->rowCount(), 5);
        QVERIFY(QFile::rename(m_adbPath, m_adbPath + ".hidden"));
        m_refresh->click();
        QTRY_VERIFY(m_status->text().contains("could not be started"));
        QVERIFY(!m_open->isEnabled());
        QVERIFY(QFile::rename(m_adbPath + ".hidden", m_adbPath));
        m_refresh->click();
        QTRY_COMPARE(m_table->rowCount(), 5);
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
