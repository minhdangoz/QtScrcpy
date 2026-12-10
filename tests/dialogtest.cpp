#include "dialog.h"
#include "devicemanagementpanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTabWidget>
#include <QLineEdit>
#include <QLabel>
#include <QTimer>

class DeviceDialogTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_directory;
    QString m_statePath;
    Dialog *m_dialog = nullptr;
    QComboBox *m_serials = nullptr;
    QListWidget *m_devices = nullptr;
    QPushButton *m_control = nullptr;

    void setDevices(const QStringList &devices)
    {
        QFile file(m_statePath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            qFatal("Cannot write fake device list");
        }
        file.write(QJsonDocument(QJsonObject{{"devices", QJsonArray::fromStringList(devices)}, {"user", 10}}).toJson());
    }

    void refresh()
    {
        m_dialog->findChild<QPushButton *>("updateDevice")->click();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_directory.isValid());
        m_statePath = m_directory.filePath("state.json");
        qputenv("QTSCRCPY_ADB_PATH", QByteArray(FAKE_ADB_PATH));
        qputenv("QTSCRCPY_TEST_STATE", m_statePath.toUtf8());
        qputenv("QTSCRCPY_CONFIG_PATH", m_directory.path().toUtf8());
    }

    void init()
    {
        setDevices({"SERIAL-A", "SERIAL-B"});
        m_dialog = new Dialog;
        m_dialog->show();
        m_dialog->findChild<QCheckBox *>("autoUpdatecheckBox")->setChecked(false);
        m_serials = m_dialog->findChild<QComboBox *>("serialBox");
        m_devices = m_dialog->findChild<QListWidget *>("connectedPhoneList");
        m_control = m_dialog->findChild<QPushButton *>("deviceControlBtn");
        QTRY_COMPARE(m_serials->count(), 2);
    }

    void cleanup()
    {
        delete m_dialog;
        m_dialog = nullptr;
    }

    void selectionSurvivesReorderAndPanelsRemainPinned()
    {
        m_devices->setCurrentRow(1);
        QCOMPARE(m_serials->currentText(), QString("SERIAL-B"));
        m_control->click();
        auto panels = m_dialog->findChildren<DeviceManagementPanel *>();
        QCOMPARE(panels.size(), 1);
        QPointer<DeviceManagementPanel> panelB = panels.first();
        QTRY_COMPARE(panelB->findChild<QTableWidget *>("appTable")->rowCount(), 5);

        setDevices({"SERIAL-B", "SERIAL-A"});
        refresh();
        QTRY_COMPARE(m_devices->currentRow(), 0);
        QCOMPARE(m_serials->currentText(), QString("SERIAL-B"));
        m_control->click();
        QCOMPARE(m_dialog->findChildren<DeviceManagementPanel *>().size(), 1);

        m_serials->setCurrentIndex(1);
        QCOMPARE(m_devices->currentRow(), 1);
        m_control->click();
        QCOMPARE(m_dialog->findChildren<DeviceManagementPanel *>().size(), 2);
        QVERIFY(panelB->windowTitle().contains("SERIAL-B"));
        QVERIFY(!panelB->windowTitle().contains("SERIAL-A"));

        // This also checks that destroyed callbacks do not access an already-destroyed panel map.
        delete m_dialog;
        m_dialog = nullptr;
        QVERIFY(panelB.isNull());
    }

    void disconnectedSelectionDoesNotFallBackToAnotherDevice()
    {
        m_serials->setCurrentIndex(1);
        setDevices({"SERIAL-A"});
        refresh();
        QTRY_COMPARE(m_serials->count(), 1);
        QCOMPARE(m_serials->currentIndex(), -1);
        QCOMPARE(m_devices->currentRow(), -1);
        QVERIFY(!m_control->isEnabled());
        refresh();
        QTest::qWait(100);
        QCOMPARE(m_serials->currentIndex(), -1);
    }

    void simpleModeAndCloseReopen()
    {
        auto *simple = m_dialog->findChild<QCheckBox *>("useSingleModeCheck");
        if (!simple->isChecked()) {
            simple->click();
        }
        QVERIFY(m_control->isVisible());
        m_control->click();
        auto *panel = m_dialog->findChild<DeviceManagementPanel *>();
        QVERIFY(panel);
        QPointer<DeviceManagementPanel> oldPanel = panel;
        panel->close();
        QTRY_VERIFY(oldPanel.isNull());
        m_control->click();
        QCOMPARE(m_dialog->findChildren<DeviceManagementPanel *>().size(), 1);
    }

    void workspaceTabsRetainSettingsInSimpleMode()
    {
        auto *simple = m_dialog->findChild<QCheckBox *>("useSingleModeCheck");
        auto *tabs = m_dialog->findChild<QTabWidget *>("rightWidget");
        if (simple->isChecked()) simple->click();
        QCOMPARE(tabs->count(), 5);
        auto *display = m_dialog->findChild<QWidget *>("displayPage");
        auto *fps = m_dialog->findChild<QCheckBox *>("fpsCheck");
        auto *rate = m_dialog->findChild<QLineEdit *>("bitRateEdit");
        fps->setChecked(true);
        rate->setText("8");
        tabs->setCurrentWidget(display);
        simple->click();
        QCOMPARE(tabs->count(), 2);
        QVERIFY(m_control->isVisible());
        simple->click();
        QCOMPARE(tabs->count(), 5);
        QCOMPARE(tabs->indexOf(display), 1);
        QCOMPARE(rate->text(), QString("8"));
        QVERIFY(fps->isChecked());
        m_dialog->resize(1180, 800);
        QTest::qWait(30);
        const QString screenshots = qEnvironmentVariable("QTSCRCPY_MAIN_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            tabs->setCurrentIndex(0);
            QTest::qWait(30);
            QVERIFY(m_dialog->grab().save(screenshots + "/workspace-connection.png"));
            tabs->setCurrentWidget(display);
            QTest::qWait(30);
            QVERIFY(m_dialog->grab().save(screenshots + "/workspace-display.png"));
            tabs->setCurrentWidget(m_dialog->findChild<QWidget *>("activityPage"));
            QTest::qWait(30);
            QVERIFY(m_dialog->grab().save(screenshots + "/workspace-activity.png"));
        }
    }

    void stalledDiscoveryKeepsUiResponsiveAndRecovers()
    {
        QFile state(m_statePath);
        QVERIFY(state.open(QIODevice::WriteOnly | QIODevice::Truncate));
        state.write(QJsonDocument(QJsonObject{{"scenario", "discovery-stall"}, {"devices", QJsonArray{"SERIAL-A", "SERIAL-B"}}}).toJson());
        state.close();
        auto *timeout = m_dialog->findChild<QTimer *>("discoveryTimeout");
        refresh();
        QVERIFY(timeout->isActive());
        int heartbeats = 0;
        QTimer heartbeat;
        connect(&heartbeat, &QTimer::timeout, [&]() { ++heartbeats; });
        heartbeat.start(10);
        QTest::qWait(150);
        QVERIFY(heartbeats >= 5);
        auto *simple = m_dialog->findChild<QCheckBox *>("useSingleModeCheck");
        const bool previous = simple->isChecked();
        simple->click();
        QCOMPARE(simple->isChecked(), !previous);
        timeout->start(30);
        QTRY_VERIFY(!m_dialog->findChild<QPushButton *>("stopAdbBtn")->isEnabled());
        setDevices({"SERIAL-A"});
        refresh();
        QTRY_COMPARE(m_serials->count(), 1);
        QCOMPARE(m_dialog->findChild<QLabel *>("workspaceStatus")->text(), QString("Ready"));
    }
};

QTEST_MAIN(DeviceDialogTest)
#include "dialogtest.moc"
