#include "dialog.h"
#include "devicemanagementpanel.h"
#include "notificationpanel.h"
#include "config.h"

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
#include <QSettings>
#include <QScreen>
#include <QVBoxLayout>
#include <QWindow>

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
        // Existing installs may have persisted the old screen-off choice.
        QSettings settings(m_directory.filePath("userdata.ini"), QSettings::IniFormat);
        settings.setValue("common/AutoOffScreen", true);
        settings.sync();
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

    void screenOffMigrationPreservesLaterOptIn()
    {
        QVERIFY(!m_dialog->findChild<QCheckBox *>("closeScreenCheck")->isChecked());
        auto config = Config::getInstance().getUserBootConfig();
        QVERIFY(!config.autoOffScreen);
        config.autoOffScreen = true;
        Config::getInstance().setUserBootConfig(config);
        QVERIFY(Config::getInstance().getUserBootConfig().autoOffScreen);
        config.autoOffScreen = false;
        Config::getInstance().setUserBootConfig(config);
        QSettings settings(m_directory.filePath("userdata.ini"), QSettings::IniFormat);
        QVERIFY(settings.value("common/ScreenOffDefaultMigrated").toBool());
    }

    void notificationsStayBoundedAndSynchronizeAcrossWindows()
    {
        auto &center = NotificationCenter::instance();
        const auto previous = center.entries();
        for (const auto &entry : previous) center.dismiss(entry.id);
        auto *mainPanel = m_dialog->findChild<NotificationPanel *>();
        QVERIFY(mainPanel->isHidden());
        QWidget mirror;
        mirror.resize(320, 480);
        NotificationPanel overlay(&mirror, true);
        for (int i = 0; i < 5; ++i) center.post(QString::number(i), QString("SERIAL-A: file%1.apk").arg(i), NotificationCenter::Running);
        QCOMPARE(center.entries().size(), 3);
        QCOMPARE(center.entries().first().id, QString("4"));
        QCOMPARE(mainPanel->layout()->count(), 3);
        QCOMPARE(overlay.layout()->count(), 3);
        QVERIFY(!mainPanel->isHidden());
        center.post("3", "SERIAL-B: <b>install failed</b>", NotificationCenter::Error);
        QCOMPARE(center.entries().size(), 3);
        QCOMPARE(center.entries().first().id, QString("3"));
        QCOMPARE(center.entries().first().state, int(NotificationCenter::Error));
        const auto labels = overlay.findChildren<QLabel *>("notificationMessage");
        bool sawPlainText = false;
        for (const auto *label : labels) {
            if (label->text().contains("<b>install failed</b>")) {
                QCOMPARE(label->textFormat(), Qt::PlainText);
                sawPlainText = true;
            }
        }
        QVERIFY(sawPlainText);
        center.dismiss("3");
        QCOMPARE(mainPanel->layout()->count(), 2);
        QCOMPARE(overlay.layout()->count(), 2);
        const auto remaining = center.entries();
        for (const auto &entry : remaining) center.dismiss(entry.id);
        QVERIFY(mainPanel->isHidden());
        QVERIFY(overlay.isHidden());
    }

    void selectionSurvivesReorderAndPanelsRemainPinned()
    {
        m_devices->setCurrentRow(1);
        QCOMPARE(m_serials->currentText(), QString("SERIAL-B"));
        m_control->click();
        auto panels = m_dialog->findChildren<DeviceManagementPanel *>();
        QCOMPARE(panels.size(), 1);
        QPointer<DeviceManagementPanel> panelB = panels.first();
        QTRY_COMPARE(panelB->findChild<QTableWidget *>("appTable")->rowCount(), 7);
        QVERIFY(!panelB->findChild<NotificationPanel *>());
        QVERIFY(panelB->findChild<QLabel *>("appStatus")->isHidden());
        QVERIFY(m_dialog->findChild<NotificationPanel *>());
        const QSize available = m_dialog->windowHandle()->screen()->availableGeometry().size();
        if (available.width() >= 1232 && available.height() >= 896) {
            QCOMPARE(panelB->size(), QSize(1200, 840));
        } else {
            QVERIFY(panelB->width() <= qMax(available.width(), panelB->minimumWidth()));
            QVERIFY(panelB->height() <= qMax(available.height(), panelB->minimumHeight()));
        }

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

    void deviceControlRestoresGeometryPerDevice()
    {
        auto &config = Config::getInstance();
        const QString serial = m_serials->currentText();
        const QString other = m_serials->itemText(1);
        QVERIFY(!serial.isEmpty() && serial != other);
        const auto otherGeometry = config.getDeviceControlGeometry(other);
        const QRect mirror = config.getRect(serial);
        m_control->click();
        QPointer<DeviceManagementPanel> panel = m_dialog->findChild<DeviceManagementPanel *>();
        QVERIFY(panel);
        const QRect available = m_dialog->windowHandle()->screen()->availableGeometry();
        panel->resize(QSize(1060, 760).boundedTo(available.size() - QSize(40, 40)));
        // Leave room for the title bar that Qt reserves when restoring a window.
        panel->move(available.topLeft() + QPoint(16, 26));
        QCoreApplication::processEvents();
        const QRect expected = panel->geometry();
        panel->close();
        QTRY_VERIFY(panel.isNull());
        QSettings saved(m_directory.filePath("userdata.ini"), QSettings::IniFormat);
        QVERIFY(!saved.value(serial + "/DeviceControlGeometry").toByteArray().isEmpty());
        QCOMPARE(config.getDeviceControlGeometry(other), otherGeometry);
        QCOMPARE(config.getRect(serial), mirror);

        m_control->click();
        panel = m_dialog->findChild<DeviceManagementPanel *>();
        QVERIFY(panel);
        QCOMPARE(panel->geometry(), expected);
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
