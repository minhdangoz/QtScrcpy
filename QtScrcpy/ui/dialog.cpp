#include <QDebug>
#include <QFile>
#include <QFileDialog>
#include <QKeyEvent>
#include <QRandomGenerator>
#include <QSignalBlocker>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTime>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>

#include "config.h"
#include "dialog.h"
#include "devicemanagementpanel.h"
#include "notificationpanel.h"
#include "ui_dialog.h"
#include "videoform.h"
#include "../groupcontroller/groupcontroller.h"

#ifdef Q_OS_WIN32
#include "../util/winutils.h"
#endif

namespace {
enum class WorkspaceGlyph { Device, Play, Stop, Apps, Refresh };

QIcon workspaceIcon(WorkspaceGlyph glyph, const QColor &color = QColor("#93dcca"))
{
    QPixmap pixmap(48, 48);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(2, 2);
    painter.setPen(QPen(color, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (glyph == WorkspaceGlyph::Device) {
        painter.drawRoundedRect(QRectF(3, 4, 18, 13), 2, 2);
        painter.drawLine(QPointF(12, 17), QPointF(12, 21));
        painter.drawLine(QPointF(8, 21), QPointF(16, 21));
    } else if (glyph == WorkspaceGlyph::Play) {
        painter.setBrush(color);
        painter.drawPolygon(QPolygonF({QPointF(8, 5), QPointF(19, 12), QPointF(8, 19)}));
    } else if (glyph == WorkspaceGlyph::Stop) {
        painter.setBrush(color);
        painter.drawRoundedRect(QRectF(6, 6, 12, 12), 2, 2);
    } else if (glyph == WorkspaceGlyph::Apps) {
        for (int x : {4, 14}) for (int y : {4, 14}) painter.drawRoundedRect(QRectF(x, y, 6, 6), 1, 1);
    } else {
        painter.drawArc(QRectF(5, 5, 14, 14), 35 * 16, 285 * 16);
        painter.drawLine(QPointF(20, 5), QPointF(20, 10));
        painter.drawLine(QPointF(15, 10), QPointF(20, 10));
    }
    painter.end();
    pixmap.setDevicePixelRatio(2);
    return QIcon(pixmap);
}

class DeviceListDelegate : public QStyledItemDelegate
{
public:
    explicit DeviceListDelegate(QObject *parent) : QStyledItemDelegate(parent) {}
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return QSize(0, 82); }
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem background(option);
        initStyleOption(&background, index);
        background.text.clear();
        background.icon = QIcon();
        option.widget->style()->drawControl(QStyle::CE_ItemViewItem, &background, painter, option.widget);
        painter->save();
        painter->setClipRect(option.rect);
        painter->setRenderHint(QPainter::Antialiasing);
        const QRect rect = option.rect.adjusted(10, 7, -10, -7);
        workspaceIcon(WorkspaceGlyph::Device).paint(painter, QRect(rect.left(), rect.top() + 9, 30, 30));
        const QString serial = index.data(Qt::UserRole).toString();
        const bool mirroring = index.data(Qt::UserRole + 1).toBool();
        const QString badgeText = mirroring ? QObject::tr("Live") : (serial.contains(':') ? QObject::tr("Wi-Fi") : QObject::tr("USB"));
        QFont small = option.font;
        small.setPixelSize(11);
        const int badgeWidth = QFontMetrics(small).horizontalAdvance(badgeText) + 16;
        const QRect badge(rect.right() - badgeWidth, rect.top() + 7, badgeWidth, 22);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(mirroring ? "#2d5a48" : "#293e4d"));
        painter->drawRoundedRect(badge, 6, 6);
        painter->setPen(QColor(mirroring ? "#8ee9bd" : "#a9c5d7"));
        painter->setFont(small);
        painter->drawText(badge, Qt::AlignCenter, badgeText);
        const int textX = rect.left() + 42;
        QFont nameFont = option.font;
        nameFont.setBold(true);
        painter->setFont(nameFont);
        painter->setPen(QColor("#e6f0f7"));
        painter->drawText(QRect(textX, rect.top() + 5, badge.left() - textX - 8, 24), Qt::AlignVCenter,
                          QFontMetrics(nameFont).elidedText(index.data().toString(), Qt::ElideRight, badge.left() - textX - 8));
        painter->setFont(small);
        painter->setPen(QColor("#91aabd"));
        painter->drawText(QRect(textX, rect.top() + 33, rect.right() - textX, 22), Qt::AlignVCenter,
                          QFontMetrics(small).elidedText(serial, Qt::ElideMiddle, rect.right() - textX));
        painter->restore();
    }
};
}

QString s_keyMapPath = "";

const QString &getKeyMapPath()
{
    if (s_keyMapPath.isEmpty()) {
        s_keyMapPath = QString::fromLocal8Bit(qgetenv("QTSCRCPY_KEYMAP_PATH"));
        QFileInfo fileInfo(s_keyMapPath);
        if (s_keyMapPath.isEmpty() || !fileInfo.isDir()) {
            s_keyMapPath = QCoreApplication::applicationDirPath() + "/keymap";
        }
    }
    return s_keyMapPath;
}

Dialog::Dialog(QWidget *parent) : QWidget(parent), ui(new Ui::Widget)
{
    ui->setupUi(this);
    initUI();

    connect(&m_audioOutput, &AudioOutput::operationUpdated, this, [](const QString &id, const QString &message, int state) {
        NotificationCenter::instance().post(id, message, state);
    });
    updateBootConfig(true);

    on_useSingleModeCheck_clicked();
    on_updateDevice_clicked();

    connect(&m_autoUpdatetimer, &QTimer::timeout, this, [this]() {
        if (!m_adb.isRuning()) on_updateDevice_clicked();
    });
    if (ui->autoUpdatecheckBox->isChecked()) {
        m_autoUpdatetimer.start(5000);
    }

    connect(&m_adb, &qsc::AdbProcess::adbProcessResult, this, [this](qsc::AdbProcess::ADB_EXEC_RESULT processResult) {
        QString log = "";
        bool newLine = true;
        QStringList args = m_adb.arguments();
        const bool discovery = args.contains("devices");
        const QString action = args.contains("connect") ? tr("Connect over Wi-Fi")
                             : args.contains("disconnect") ? tr("Disconnect Wi-Fi")
                             : args.contains("tcpip") ? tr("Enable wireless ADB")
                             : (args.contains("wlan0") || args.contains("ip -o a")) ? tr("Find device IP")
                             : discovery ? tr("Find devices") : tr("ADB command: %1").arg(args.join(' '));
        if (!discovery && processResult == qsc::AdbProcess::AER_SUCCESS_START) {
            m_adbNotificationId = QUuid::createUuid().toString();
            NotificationCenter::instance().post(m_adbNotificationId, action, NotificationCenter::Running);
        } else if (processResult != qsc::AdbProcess::AER_SUCCESS_START) {
            const bool ok = processResult == qsc::AdbProcess::AER_SUCCESS_EXEC;
            const QString output = (m_adb.getStdOut() + "\n" + m_adb.getErrorOut()).trimmed();
            // adb connect can exit with code zero even when the connection fails.
            const bool connectionFailed = args.contains("connect") &&
                    (output.contains("failed to", Qt::CaseInsensitive) || output.contains("cannot connect", Qt::CaseInsensitive)
                     || output.contains("unable to connect", Qt::CaseInsensitive));
            if (!discovery || !ok) {
                NotificationCenter::instance().post(discovery ? "adb-discovery" : m_adbNotificationId,
                    tr("%1: %2").arg(action, output.isEmpty() ? (ok ? tr("Command finished") : tr("Could not run command; check ADB and device connection.")) : output.left(500)),
                    ok && !connectionFailed ? NotificationCenter::Success : NotificationCenter::Error);
            } else {
                NotificationCenter::instance().dismiss("adb-discovery");
            }
            m_adbNotificationId.clear();
        }

        switch (processResult) {
        case qsc::AdbProcess::AER_ERROR_START:
            break;
        case qsc::AdbProcess::AER_SUCCESS_START:
            log = "adb run";
            newLine = false;
            break;
        case qsc::AdbProcess::AER_ERROR_EXEC:
            //log = m_adb.getErrorOut();
            if (args.contains("ifconfig") && args.contains("wlan0")) {
                getIPbyIp();
            }
            break;
        case qsc::AdbProcess::AER_ERROR_MISSING_BINARY:
            log = "adb not found";
            break;
        case qsc::AdbProcess::AER_SUCCESS_EXEC:
            //log = m_adb.getStdOut();
            if (args.contains("devices")) {
                QStringList devices = m_adb.getDevicesSerialFromStdOut();
                const QString selectedSerial = m_selectedSerial;
                {
                    const QSignalBlocker serialBlocker(ui->serialBox);
                    const QSignalBlocker listBlocker(ui->connectedPhoneList);
                    ui->serialBox->clear();
                    ui->connectedPhoneList->clear();
                    for (const auto &item : devices) {
                        ui->serialBox->addItem(item);
                        auto *deviceItem = new QListWidgetItem(Config::getInstance().getNickName(item));
                        deviceItem->setData(Qt::UserRole, item);
                        deviceItem->setToolTip(deviceItem->text() + "\n" + item);
                        ui->connectedPhoneList->addItem(deviceItem);
                    }
                    const int previousIndex = ui->serialBox->findText(selectedSerial);
                    // Never silently retarget device actions when the selected device disappears.
                    ui->serialBox->setCurrentIndex(selectedSerial.isEmpty() && !devices.isEmpty() ? 0 : previousIndex);
                }
                on_serialBox_currentIndexChanged(ui->serialBox->currentIndex());
                for (auto it = m_devicePanels.cbegin(); it != m_devicePanels.cend(); ++it) {
                    if (it.value()) {
                        it.value()->setDeviceAvailable(devices.contains(it.key()));
                    }
                }
                const auto mirrors = m_mirroringSerials;
                for (const auto &serial : mirrors) {
                    if (!devices.contains(serial)) qsc::IDeviceManage::getInstance().disconnectDevice(serial);
                }
            } else if (args.contains("show") && args.contains("wlan0")) {
                QString ip = m_adb.getDeviceIPFromStdOut();
                if (ip.isEmpty()) {
                    log = "ip not find, connect to wifi?";
                    break;
                }
                ui->deviceIpEdt->setEditText(ip);
            } else if (args.contains("ifconfig") && args.contains("wlan0")) {
                QString ip = m_adb.getDeviceIPFromStdOut();
                if (ip.isEmpty()) {
                    log = "ip not find, connect to wifi?";
                    break;
                }
                ui->deviceIpEdt->setEditText(ip);
            } else if (args.contains("ip -o a")) {
                QString ip = m_adb.getDeviceIPByIpFromStdOut();
                if (ip.isEmpty()) {
                    log = "ip not find, connect to wifi?";
                    break;
                }
                ui->deviceIpEdt->setEditText(ip);
            }
            break;
        }
        if (!log.isEmpty()) {
            outLog(log, newLine);
        }
        if (processResult != qsc::AdbProcess::AER_SUCCESS_START) m_discoveryTimeout.stop();
        if (args.contains("devices")) {
            ui->workspaceStatus->setText(processResult == qsc::AdbProcess::AER_SUCCESS_START ? tr("Refreshing devices…")
                                         : (processResult == qsc::AdbProcess::AER_SUCCESS_EXEC ? tr("Ready") : tr("ADB unavailable")));
        }
        ui->stopAdbBtn->setEnabled(m_adb.isRuning());
    });

    m_hideIcon = new QSystemTrayIcon(this);
    m_hideIcon->setIcon(QIcon(":/image/tray/logo.png"));
    m_menu = new QMenu(this);
    m_quit = new QAction(this);
    m_showWindow = new QAction(this);
    m_showWindow->setText(tr("show"));
    m_quit->setText(tr("quit"));
    m_menu->addAction(m_showWindow);
    m_menu->addAction(m_quit);
    m_hideIcon->setContextMenu(m_menu);
    m_hideIcon->show();
    connect(m_showWindow, &QAction::triggered, this, &Dialog::show);
    connect(m_quit, &QAction::triggered, this, [this]() {
        m_hideIcon->hide();
        qApp->quit();
    });
    connect(m_hideIcon, &QSystemTrayIcon::activated, this, &Dialog::slotActivated);

    connect(&qsc::IDeviceManage::getInstance(), &qsc::IDeviceManage::deviceConnected, this, &Dialog::onDeviceConnected);
    connect(&qsc::IDeviceManage::getInstance(), &qsc::IDeviceManage::deviceDisconnected, this, &Dialog::onDeviceDisconnected);
}

Dialog::~Dialog()
{
    qDebug() << "~Dialog()";
    updateBootConfig(false);
    qsc::IDeviceManage::getInstance().disconnectAllDevice();
    // Destroy panels while their destroyed callbacks can still access m_devicePanels.
    const auto panels = m_devicePanels.values();
    for (const auto &panel : panels) {
        delete panel.data();
    }
    delete ui;
}

void Dialog::initUI()
{
    setAttribute(Qt::WA_DeleteOnClose);
    QFile theme(":/qss/workspace.css");
    if (theme.open(QIODevice::ReadOnly)) setStyleSheet(QString::fromUtf8(theme.readAll()));
    setMinimumSize(1000, 720);
    ui->selectedDeviceTitle->setTextFormat(Qt::PlainText);
    ui->selectedDeviceTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    ui->connectedPhoneList->setItemDelegate(new DeviceListDelegate(ui->connectedPhoneList));
    ui->connectedPhoneList->setUniformItemSizes(true);
    ui->connectedPhoneList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->brandIcon->setPixmap(workspaceIcon(WorkspaceGlyph::Device).pixmap(42, 42));
    ui->brandIcon->setFixedSize(48, 48);
    ui->selectedDeviceIcon->setPixmap(workspaceIcon(WorkspaceGlyph::Device).pixmap(42, 42));
    ui->selectedDeviceIcon->setFixedSize(48, 48);
    ui->startServerBtn->setIcon(workspaceIcon(WorkspaceGlyph::Play, QColor("#153d2e")));
    ui->stopServerBtn->setIcon(workspaceIcon(WorkspaceGlyph::Stop, QColor("#dda8b4")));
    ui->deviceControlBtn->setIcon(workspaceIcon(WorkspaceGlyph::Apps));
    ui->updateDevice->setIcon(workspaceIcon(WorkspaceGlyph::Refresh));
    ui->usbConnectBtn->setToolTip(tr("Stop all current mirrors, then mirror the first USB device"));
    ui->wifiConnectBtn->setToolTip(tr("Start mirroring every connected device"));
    ui->outEdit->document()->setMaximumBlockCount(1200);
    ui->mainLayout->insertWidget(1, new NotificationPanel(this));
    m_discoveryTimeout.setParent(this);
    m_discoveryTimeout.setObjectName("discoveryTimeout");
    m_discoveryTimeout.setSingleShot(true);
    connect(&m_discoveryTimeout, &QTimer::timeout, this, [this]() {
        NotificationCenter::instance().post("adb-discovery", tr("Device discovery timed out. Check ADB and refresh."), NotificationCenter::Error);
        outLog(tr("Device discovery timed out. Check ADB and refresh the device list."));
        ui->workspaceStatus->setText(tr("ADB unavailable"));
        m_adb.kill();
    });
    connect(ui->connectedPhoneList, &QListWidget::currentRowChanged, ui->serialBox, &QComboBox::setCurrentIndex);
    //setWindowFlags(windowFlags() | Qt::WindowMinimizeButtonHint | Qt::WindowCloseButtonHint | Qt::CustomizeWindowHint);

    setWindowTitle(Config::getInstance().getTitle());
#ifdef Q_OS_LINUX
    // Set window icon (inherits from application icon set in main.cpp)
    // If application icon was set, this will use it automatically
    if (!qApp->windowIcon().isNull()) {
        setWindowIcon(qApp->windowIcon());
    }
#endif

#ifdef Q_OS_WIN32
    WinUtils::setDarkBorderToWindow((HWND)this->winId(), true);
#endif

    ui->bitRateEdit->setValidator(new QIntValidator(1, 99999, this));

    ui->maxSizeBox->addItem("640");
    ui->maxSizeBox->addItem("720");
    ui->maxSizeBox->addItem("1080");
    ui->maxSizeBox->addItem("1280");
    ui->maxSizeBox->addItem("1920");
    ui->maxSizeBox->addItem(tr("original"));

    ui->formatBox->addItem("mp4");
    ui->formatBox->addItem("mkv");

    ui->lockOrientationBox->addItem(tr("no lock"));
    ui->lockOrientationBox->addItem("0");
    ui->lockOrientationBox->addItem("90");
    ui->lockOrientationBox->addItem("180");
    ui->lockOrientationBox->addItem("270");
    ui->lockOrientationBox->setCurrentIndex(0);

    // 加载IP历史记录
    loadIpHistory();

    // 加载端口历史记录
    loadPortHistory();

    // 为deviceIpEdt添加右键菜单
    if (ui->deviceIpEdt->lineEdit()) {
        ui->deviceIpEdt->lineEdit()->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(ui->deviceIpEdt->lineEdit(), &QWidget::customContextMenuRequested,
                this, &Dialog::showIpEditMenu);
    }
    
    // 为devicePortEdt添加右键菜单
    if (ui->devicePortEdt->lineEdit()) {
        ui->devicePortEdt->lineEdit()->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(ui->devicePortEdt->lineEdit(), &QWidget::customContextMenuRequested,
                this, &Dialog::showPortEditMenu);
    }
    on_refreshGameScriptBtn_clicked();
    updateDevicePresentation();
}

void Dialog::updateDevicePresentation()
{
    const QString serial = ui->serialBox->currentText();
    const bool selected = ui->serialBox->currentIndex() >= 0 && !serial.isEmpty();
    const bool mirroring = selected && m_mirroringSerials.contains(serial);
    ui->devicesSummary->setText(ui->serialBox->count() ? tr("%1 connected").arg(ui->serialBox->count()) : tr("No devices detected"));
    ui->emptyDevicesHint->setVisible(ui->serialBox->count() == 0);
    ui->selectedDeviceTitle->setText(selected ? Config::getInstance().getNickName(serial) : tr("Choose a device"));
    ui->selectedDeviceTitle->setToolTip(selected ? Config::getInstance().getNickName(serial) : QString());
    ui->selectedDeviceState->setText(mirroring ? tr("Mirroring") : (selected ? tr("Ready") : tr("No device")));
    ui->selectedDeviceState->setProperty("active", mirroring || selected);
    ui->selectedDeviceState->style()->unpolish(ui->selectedDeviceState);
    ui->selectedDeviceState->style()->polish(ui->selectedDeviceState);
    for (auto *button : {ui->deviceControlBtn, ui->startServerBtn, ui->getIPBtn, ui->startAdbdBtn, ui->updateNameBtn, ui->startAudioBtn, ui->installSndcpyBtn}) button->setEnabled(selected);
    ui->stopServerBtn->setEnabled(mirroring);
    ui->stopAllServerBtn->setEnabled(!m_mirroringSerials.isEmpty());
    ui->applyScriptBtn->setEnabled(mirroring);
    ui->wifiConnectBtn->setEnabled(ui->serialBox->count() > 0);
    for (int row = 0; row < ui->connectedPhoneList->count(); ++row) {
        auto *item = ui->connectedPhoneList->item(row);
        item->setData(Qt::UserRole + 1, m_mirroringSerials.contains(item->data(Qt::UserRole).toString()));
    }
}

void Dialog::updateBootConfig(bool toView)
{
    if (toView) {
        UserBootConfig config = Config::getInstance().getUserBootConfig();

        if (config.bitRate == 0) {
            ui->bitRateBox->setCurrentText("Mbps");
        } else if (config.bitRate % 1000000 == 0) {
            ui->bitRateEdit->setText(QString::number(config.bitRate / 1000000));
            ui->bitRateBox->setCurrentText("Mbps");
        } else {
            ui->bitRateEdit->setText(QString::number(config.bitRate / 1000));
            ui->bitRateBox->setCurrentText("Kbps");
        }

        ui->maxSizeBox->setCurrentIndex(config.maxSizeIndex);
        ui->formatBox->setCurrentIndex(config.recordFormatIndex);
        ui->recordPathEdt->setText(config.recordPath);
        ui->lockOrientationBox->setCurrentIndex(config.lockOrientationIndex);
        ui->framelessCheck->setChecked(config.framelessWindow);
        ui->recordScreenCheck->setChecked(config.recordScreen);
        ui->notDisplayCheck->setChecked(config.recordBackground);
        ui->useReverseCheck->setChecked(config.reverseConnect);
        ui->fpsCheck->setChecked(config.showFPS);
        ui->alwaysTopCheck->setChecked(config.windowOnTop);
        ui->closeScreenCheck->setChecked(config.autoOffScreen);
        ui->stayAwakeCheck->setChecked(config.keepAlive);
        ui->useSingleModeCheck->setChecked(config.simpleMode);
        ui->autoUpdatecheckBox->setChecked(config.autoUpdateDevice);
        ui->showToolbar->setChecked(config.showToolbar);
    } else {
        UserBootConfig config;

        config.bitRate = getBitRate();
        config.maxSizeIndex = ui->maxSizeBox->currentIndex();
        config.recordFormatIndex = ui->formatBox->currentIndex();
        config.recordPath = ui->recordPathEdt->text();
        config.lockOrientationIndex = ui->lockOrientationBox->currentIndex();
        config.recordScreen = ui->recordScreenCheck->isChecked();
        config.recordBackground = ui->notDisplayCheck->isChecked();
        config.reverseConnect = ui->useReverseCheck->isChecked();
        config.showFPS = ui->fpsCheck->isChecked();
        config.windowOnTop = ui->alwaysTopCheck->isChecked();
        config.autoOffScreen = ui->closeScreenCheck->isChecked();
        config.framelessWindow = ui->framelessCheck->isChecked();
        config.keepAlive = ui->stayAwakeCheck->isChecked();
        config.simpleMode = ui->useSingleModeCheck->isChecked();
        config.autoUpdateDevice = ui->autoUpdatecheckBox->isChecked();
        config.showToolbar = ui->showToolbar->isChecked();

        // 保存当前IP到历史记录
        QString currentIp = ui->deviceIpEdt->currentText().trimmed();
        if (!currentIp.isEmpty()) {
            saveIpHistory(currentIp);
        }

        Config::getInstance().setUserBootConfig(config);
    }
}

void Dialog::execAdbCmd()
{
    if (checkAdbRun()) {
        return;
    }
    QString cmd = ui->adbCommandEdt->text().trimmed();
    outLog("adb " + cmd, false);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    m_adb.execute(ui->serialBox->currentText().trimmed(), cmd.split(" ", Qt::SkipEmptyParts));
#else
    m_adb.execute(ui->serialBox->currentText().trimmed(), cmd.split(" ", QString::SkipEmptyParts));
#endif
}

void Dialog::delayMs(int ms)
{
    QTime dieTime = QTime::currentTime().addMSecs(ms);

    while (QTime::currentTime() < dieTime) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
    }
}

QString Dialog::getGameScript(const QString &fileName)
{
    if (fileName.isEmpty()) {
        return "";
    }

    QFile loadFile(getKeyMapPath() + "/" + fileName);
    if (!loadFile.open(QIODevice::ReadOnly)) {
        NotificationCenter::instance().post(QString(), tr("Could not read keymap: %1").arg(fileName), NotificationCenter::Error);
        outLog("open file failed:" + fileName, true);
        return "";
    }

    QString ret = loadFile.readAll();
    loadFile.close();
    return ret;
}

void Dialog::slotActivated(QSystemTrayIcon::ActivationReason reason)
{
    switch (reason) {
    case QSystemTrayIcon::Trigger:
#ifdef Q_OS_WIN32
        this->show();
#endif
        break;
    default:
        break;
    }
}

void Dialog::closeEvent(QCloseEvent *event)
{
    this->hide();
    if (!Config::getInstance().getTrayMessageShown()) {
        Config::getInstance().setTrayMessageShown(true);
        m_hideIcon->showMessage(tr("Notice"),
                                tr("Hidden here!"),
                                QSystemTrayIcon::Information,
                                3000);
    }
    event->ignore();
}

void Dialog::on_updateDevice_clicked()
{
    if (checkAdbRun()) {
        return;
    }
    outLog("update devices...", false);
    m_discoveryTimeout.start(10000);
    m_adb.execute("", QStringList() << "devices");
}

void Dialog::on_startServerBtn_clicked()
{
    const QString serial = ui->serialBox->currentText().trimmed();
    if (serial.isEmpty()) {
        NotificationCenter::instance().post(QString(), tr("Choose a device before starting mirroring."), NotificationCenter::Error);
        return;
    }
    if (m_mirroringSerials.contains(serial)) {
        NotificationCenter::instance().post("mirror/" + serial, tr("%1: Mirroring is already running.").arg(serial));
        return;
    }
    if (ui->recordScreenCheck->isChecked() && ui->recordPathEdt->text().trimmed().isEmpty()) {
        NotificationCenter::instance().post(QString(), tr("Choose a recording folder before starting recording."), NotificationCenter::Error);
        return;
    }
    outLog("start server...", false);

    // this is ok that "original" toUshort is 0
    quint16 videoSize = ui->maxSizeBox->currentText().trimmed().toUShort();
    qsc::DeviceParams params;
    params.serial = ui->serialBox->currentText().trimmed();
    params.maxSize = videoSize;
    params.bitRate = getBitRate();
    // on devices with Android >= 10, the capture frame rate can be limited
    params.maxFps = static_cast<quint32>(Config::getInstance().getMaxFps());
    params.closeScreen = ui->closeScreenCheck->isChecked();
    params.useReverse = ui->useReverseCheck->isChecked();
    params.display = !ui->notDisplayCheck->isChecked();
    params.renderExpiredFrames = Config::getInstance().getRenderExpiredFrames();
    if (ui->lockOrientationBox->currentIndex() > 0) {
        params.captureOrientationLock = 1;
        params.captureOrientation = (ui->lockOrientationBox->currentIndex() - 1) * 90;
    }
    params.stayAwake = ui->stayAwakeCheck->isChecked();
    params.recordFile = ui->recordScreenCheck->isChecked();
    params.recordPath = ui->recordPathEdt->text().trimmed();
    params.recordFileFormat = ui->formatBox->currentText().trimmed();
    params.serverLocalPath = getServerPath();
    params.serverRemotePath = Config::getInstance().getServerPath();
    params.pushFilePath = Config::getInstance().getPushFilePath();
    params.gameScript = getGameScript(ui->gameBox->currentText());
    params.logLevel = Config::getInstance().getLogLevel();
    params.codecOptions = Config::getInstance().getCodecOptions();
    params.codecName = Config::getInstance().getCodecName();
    params.scid = QRandomGenerator::global()->bounded(1, 10000) & 0x7FFFFFFF;

    NotificationCenter::instance().post("mirror/" + serial, tr("%1: Starting mirroring…").arg(serial), NotificationCenter::Running);
    if (!qsc::IDeviceManage::getInstance().connectDevice(params)) {
        NotificationCenter::instance().post("mirror/" + serial, tr("%1: Could not start mirroring. Check the connection and server settings.").arg(serial), NotificationCenter::Error);
    }
}

void Dialog::on_stopServerBtn_clicked()
{
    if (qsc::IDeviceManage::getInstance().disconnectDevice(ui->serialBox->currentText().trimmed())) {
        outLog("stop server");
    }
}

void Dialog::on_wirelessConnectBtn_clicked()
{
    if (checkAdbRun()) {
        return;
    }
    QString addr = ui->deviceIpEdt->currentText().trimmed();
    if (addr.isEmpty()) {
        NotificationCenter::instance().post(QString(), tr("Enter a device IP address."), NotificationCenter::Error);
        outLog("error: device ip is null", false);
        return;
    }

    if (!ui->devicePortEdt->currentText().isEmpty()) {
        addr += ":";
        addr += ui->devicePortEdt->currentText().trimmed();
    } else if (!ui->devicePortEdt->lineEdit()->placeholderText().isEmpty()) {
        addr += ":";
        addr += ui->devicePortEdt->lineEdit()->placeholderText().trimmed();
    } else {
        NotificationCenter::instance().post(QString(), tr("Enter a device port."), NotificationCenter::Error);
        outLog("error: device port is null", false);
        return;
    }

    // 保存IP历史记录 - 只保存IP部分,不包含端口
    QString ip = addr.split(":").first();
    if (!ip.isEmpty()) {
        saveIpHistory(ip);
    }
    
    // 保存端口历史记录
    QString port = addr.split(":").last();
    if (!port.isEmpty() && port != ip) {
        savePortHistory(port);
    }

    outLog("wireless connect...", false);
    QStringList adbArgs;
    adbArgs << "connect";
    adbArgs << addr;
    m_adb.execute("", adbArgs);
}

void Dialog::on_startAdbdBtn_clicked()
{
    if (checkAdbRun()) {
        return;
    }
    outLog("start devices adbd...", false);
    // adb tcpip 5555
    QStringList adbArgs;
    adbArgs << "tcpip";
    adbArgs << "5555";
    m_adb.execute(ui->serialBox->currentText().trimmed(), adbArgs);
}

void Dialog::outLog(const QString &log, bool newLine)
{
    // avoid sub thread update ui
    QString backLog = log;
    QTimer::singleShot(0, this, [this, backLog, newLine]() {
        ui->outEdit->append(backLog);
        if (newLine) {
            ui->outEdit->append("<br/>");
        }
    });
}

bool Dialog::filterLog(const QString &log)
{
    if (log.contains("app_proces")) {
        return true;
    }
    if (log.contains("Unable to set geometry")) {
        return true;
    }
    return false;
}

bool Dialog::checkAdbRun()
{
    if (m_adb.isRuning()) {
        NotificationCenter::instance().post("adb-busy", tr("ADB is busy. Wait for the current command to finish."));
        outLog("wait for the end of the current command to run");
    }
    return m_adb.isRuning();
}

void Dialog::on_getIPBtn_clicked()
{
    if (checkAdbRun()) {
        return;
    }

    outLog("get ip...", false);
    // adb -s P7C0218510000537 shell ifconfig wlan0
    // or
    // adb -s P7C0218510000537 shell ip -f inet addr show wlan0
    QStringList adbArgs;
#if 0
    adbArgs << "shell";
    adbArgs << "ip";
    adbArgs << "-f";
    adbArgs << "inet";
    adbArgs << "addr";
    adbArgs << "show";
    adbArgs << "wlan0";
#else
    adbArgs << "shell";
    adbArgs << "ifconfig";
    adbArgs << "wlan0";
#endif
    m_adb.execute(ui->serialBox->currentText().trimmed(), adbArgs);
}

void Dialog::getIPbyIp()
{
    if (checkAdbRun()) {
        return;
    }

    QStringList adbArgs;
    adbArgs << "shell";
    adbArgs << "ip -o a";

    m_adb.execute(ui->serialBox->currentText().trimmed(), adbArgs);
}

void Dialog::onDeviceConnected(bool success, const QString &serial, const QString &deviceName, const QSize &size)
{
    Q_UNUSED(deviceName);
    if (!success) {
        NotificationCenter::instance().post("mirror/" + serial, tr("%1: Mirroring failed. Check the device connection and Activity log.").arg(serial), NotificationCenter::Error);
        return;
    }
    NotificationCenter::instance().post("mirror/" + serial, tr("%1: Mirroring connected.").arg(serial), NotificationCenter::Success);
    auto device = qsc::IDeviceManage::getInstance().getDevice(serial);
    connect(device.data(), &qsc::IDevice::operationUpdated, this, [](const QString &id, const QString &message, int state) {
        NotificationCenter::instance().post(id, message, state);
    });
    auto videoForm = new VideoForm(ui->framelessCheck->isChecked(), Config::getInstance().getSkin(), ui->showToolbar->isChecked());
    videoForm->setSerial(serial);

    qsc::IDeviceManage::getInstance().getDevice(serial)->setUserData(static_cast<void*>(videoForm));
    qsc::IDeviceManage::getInstance().getDevice(serial)->registerDeviceObserver(videoForm);


    videoForm->showFPS(ui->fpsCheck->isChecked());

    if (ui->alwaysTopCheck->isChecked()) {
        videoForm->staysOnTop();
    }

#ifndef Q_OS_WIN32
    // must be show before updateShowSize
    videoForm->show();
#endif
    QString name = Config::getInstance().getNickName(serial);
    if (name.isEmpty()) {
        name = Config::getInstance().getTitle();
    }
    videoForm->setWindowTitle(name + "-" + serial);
    videoForm->updateShowSize(size);

    bool deviceVer = size.height() > size.width();
    QRect rc = Config::getInstance().getRect(serial);
    bool rcVer = rc.height() > rc.width();
    // same width/height rate
    if (rc.isValid() && (deviceVer == rcVer)) {
        // mark: resize is for fix setGeometry magneticwidget bug
        videoForm->resize(rc.size());
        videoForm->setGeometry(rc);
    }

#ifdef Q_OS_WIN32
    // windows是show太早可以看到resize的过程
    QTimer::singleShot(200, videoForm, [videoForm](){videoForm->show();});
#endif

    GroupController::instance().addDevice(serial);
    m_mirroringSerials.insert(serial);
    updateDevicePresentation();
}

void Dialog::onDeviceDisconnected(QString serial)
{
    const auto entries = NotificationCenter::instance().entries();
    for (const auto &entry : entries) {
        if (entry.state == NotificationCenter::Running && entry.text.contains(serial + ":") && !entry.id.startsWith("recording/")) {
            NotificationCenter::instance().post(entry.id, tr("%1: Connection ended; completion is unconfirmed. Check the device before retrying.").arg(serial), NotificationCenter::Error);
        }
    }
    NotificationCenter::instance().post("mirror/" + serial, tr("%1: Mirroring stopped or disconnected.").arg(serial));
    GroupController::instance().removeDevice(serial);
    m_mirroringSerials.remove(serial);
    updateDevicePresentation();
    auto device = qsc::IDeviceManage::getInstance().getDevice(serial);
    if (!device) {
        return;
    }
    auto data = device->getUserData();
    if (data) {
        VideoForm* vf = static_cast<VideoForm*>(data);
        qsc::IDeviceManage::getInstance().getDevice(serial)->deRegisterDeviceObserver(vf);
        vf->close();
        vf->deleteLater();
    }
}

void Dialog::on_wirelessDisConnectBtn_clicked()
{
    if (checkAdbRun()) {
        return;
    }
    QString addr = ui->deviceIpEdt->currentText().trimmed();
    outLog("wireless disconnect...", false);
    QStringList adbArgs;
    adbArgs << "disconnect";
    adbArgs << addr;
    m_adb.execute("", adbArgs);
}

void Dialog::on_selectRecordPathBtn_clicked()
{
    QFileDialog::Options options = QFileDialog::DontResolveSymlinks | QFileDialog::ShowDirsOnly;
    QString directory = QFileDialog::getExistingDirectory(this, tr("select path"), "", options);
    ui->recordPathEdt->setText(directory);
}

void Dialog::on_recordPathEdt_textChanged(const QString &arg1)
{
    ui->recordPathEdt->setToolTip(arg1.trimmed());
    ui->notDisplayCheck->setCheckable(!arg1.trimmed().isEmpty());
}

void Dialog::on_adbCommandBtn_clicked()
{
    execAdbCmd();
}

void Dialog::on_stopAdbBtn_clicked()
{
    m_adb.kill();
}

void Dialog::on_clearOut_clicked()
{
    ui->outEdit->clear();
}

void Dialog::on_stopAllServerBtn_clicked()
{
    qsc::IDeviceManage::getInstance().disconnectAllDevice();
}

void Dialog::on_refreshGameScriptBtn_clicked()
{
    ui->gameBox->clear();
    QDir dir(getKeyMapPath());
    if (!dir.exists()) {
        outLog("keymap directory not find", true);
        return;
    }
    dir.setFilter(QDir::Files | QDir::NoSymLinks);
    QFileInfoList list = dir.entryInfoList();
    QFileInfo fileInfo;
    int size = list.size();
    for (int i = 0; i < size; ++i) {
        fileInfo = list.at(i);
        ui->gameBox->addItem(fileInfo.fileName());
    }
}

void Dialog::on_applyScriptBtn_clicked()
{
    auto curSerial = ui->serialBox->currentText().trimmed();
    auto device = qsc::IDeviceManage::getInstance().getDevice(curSerial);
    if (!device) {
        return;
    }

    const QString script = getGameScript(ui->gameBox->currentText());
    if (!ui->gameBox->currentText().isEmpty() && script.isEmpty()) return;
    device->updateScript(script);
    NotificationCenter::instance().post(QString(), tr("%1: Keymap change requested: %2").arg(curSerial, ui->gameBox->currentText().isEmpty() ? tr("Default controls") : ui->gameBox->currentText()), NotificationCenter::Info);
}

void Dialog::on_recordScreenCheck_clicked(bool checked)
{
    if (!checked) {
        return;
    }

    QString fileDir(ui->recordPathEdt->text().trimmed());
    if (fileDir.isEmpty()) {
        qWarning() << "please select record save path!!!";
        ui->recordScreenCheck->setChecked(false);
    }
}

void Dialog::on_usbConnectBtn_clicked()
{
    on_stopAllServerBtn_clicked();
    delayMs(200);
    on_updateDevice_clicked();
    delayMs(200);

    int firstUsbDevice = findDeviceFromeSerialBox(false);
    if (-1 == firstUsbDevice) {
        qWarning() << "No use device is found!";
        return;
    }
    ui->serialBox->setCurrentIndex(firstUsbDevice);

    on_startServerBtn_clicked();
}

int Dialog::findDeviceFromeSerialBox(bool wifi)
{
    QString regStr = "\\b(?:(?:25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\\.){3}(?:25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\\:([0-9]|[1-9]\\d|[1-9]\\d{2}|[1-9]\\d{3}|[1-5]\\d{4}|6[0-4]\\d{3}|65[0-4]\\d{2}|655[0-2]\\d|6553[0-5])\\b";
#if (QT_VERSION < QT_VERSION_CHECK(6, 0, 0))
    QRegExp regIP(regStr);
#else
    QRegularExpression regIP(regStr);
#endif
    for (int i = 0; i < ui->serialBox->count(); ++i) {
#if (QT_VERSION < QT_VERSION_CHECK(6, 0, 0))
        bool isWifi = regIP.exactMatch(ui->serialBox->itemText(i));
#else
        bool isWifi = regIP.match(ui->serialBox->itemText(i)).hasMatch();
#endif
        bool found = wifi ? isWifi : !isWifi;
        if (found) {
            return i;
        }
    }

    return -1;
}

void Dialog::on_wifiConnectBtn_clicked()
{
    if (ui->connectedPhoneList->count() == 0) {
        qWarning() << "No devices connected!";
        outLog("No devices connected!", true);
        return;
    }

    outLog("Starting all connected devices...", true);
    
    for (int i = 0; i < ui->serialBox->count(); ++i) {
        ui->serialBox->setCurrentIndex(i);
        on_startServerBtn_clicked();
        delayMs(1500); // Small delay between device connections
    }
}

void Dialog::on_connectedPhoneList_itemDoubleClicked(QListWidgetItem *item)
{
    Q_UNUSED(item);
    ui->serialBox->setCurrentIndex(ui->connectedPhoneList->currentRow());
    on_startServerBtn_clicked();
}

void Dialog::on_updateNameBtn_clicked()
{
    if (ui->serialBox->count() != 0) {
        if (ui->userNameEdt->text().isEmpty()) {
            Config::getInstance().setNickName(ui->serialBox->currentText(), "Phone");
        } else {
            Config::getInstance().setNickName(ui->serialBox->currentText(), ui->userNameEdt->text());
        }

        on_updateDevice_clicked();

        qDebug() << "Update OK!";
    } else {
        qWarning() << "No device is connected!";
    }
}

void Dialog::on_useSingleModeCheck_clicked()
{
    const bool simple = ui->useSingleModeCheck->isChecked();
    const QList<QPair<QWidget *, QString>> pages = {
        {ui->displayPage, tr("Display")}, {ui->recordingPage, tr("Recording")}, {ui->controlsPage, tr("Controls")}
    };
    int position = 1;
    for (const auto &page : pages) {
        const int index = ui->rightWidget->indexOf(page.first);
        if (simple && index >= 0) ui->rightWidget->removeTab(index);
        else if (!simple && index < 0) ui->rightWidget->insertTab(position, page.first, page.second);
        ++position;
    }
}

void Dialog::on_serialBox_currentIndexChanged(int index)
{
    if (index >= 0) {
        m_selectedSerial = ui->serialBox->currentText();
    }
    const QSignalBlocker listBlocker(ui->connectedPhoneList);
    ui->connectedPhoneList->setCurrentRow(index);
    ui->userNameEdt->setText(Config::getInstance().getNickName(ui->serialBox->currentText()));
    updateDevicePresentation();
}

void Dialog::on_deviceControlBtn_clicked()
{
    const QString serial = ui->serialBox->currentText().trimmed();
    if (serial.isEmpty()) {
        return;
    }
    auto panel = m_devicePanels.value(serial);
    if (!panel) {
        panel = new DeviceManagementPanel(serial, this);
        const auto geometry = Config::getInstance().getDeviceControlGeometry(serial);
        if (!geometry.isEmpty()) panel->restoreGeometry(geometry);
        const auto savePanelGeometry = [serial, panel]() {
            Config::getInstance().setDeviceControlGeometry(serial, panel->saveGeometry());
        };
        connect(panel.data(), &QDialog::finished, panel.data(), savePanelGeometry);
        connect(qApp, &QCoreApplication::aboutToQuit, panel.data(), savePanelGeometry);
        connect(panel.data(), &DeviceManagementPanel::operationUpdated, this, [serial](const QString &message, int state) {
            NotificationCenter::instance().post("apps/" + serial, serial + ": " + message, state);
        });
        m_devicePanels.insert(serial, panel);
        connect(panel.data(), &QObject::destroyed, this, [this, serial]() {
            m_devicePanels.remove(serial);
        });
    }
    panel->show();
    panel->raise();
    panel->activateWindow();
}

quint32 Dialog::getBitRate()
{
    return ui->bitRateEdit->text().trimmed().toUInt() *
            (ui->bitRateBox->currentText() == QString("Mbps") ? 1000000 : 1000);
}

const QString &Dialog::getServerPath()
{
    static QString serverPath;
    if (serverPath.isEmpty()) {
        serverPath = QString::fromLocal8Bit(qgetenv("QTSCRCPY_SERVER_PATH"));
        QFileInfo fileInfo(serverPath);
        if (serverPath.isEmpty() || !fileInfo.isFile()) {
            serverPath = QCoreApplication::applicationDirPath() + "/scrcpy-server";
        }
    }
    return serverPath;
}

void Dialog::on_startAudioBtn_clicked()
{
    if (ui->serialBox->count() == 0) {
        qWarning() << "No device is connected!";
        return;
    }

    m_audioOutput.start(ui->serialBox->currentText(), 28200);
}

void Dialog::on_stopAudioBtn_clicked()
{
    m_audioOutput.stop();
    NotificationCenter::instance().post("audio", tr("Audio stopped."));
}

void Dialog::on_installSndcpyBtn_clicked()
{
    if (ui->serialBox->count() == 0) {
        qWarning() << "No device is connected!";
        return;
    }
    m_audioOutput.installonly(ui->serialBox->currentText(), 28200);
}

void Dialog::on_autoUpdatecheckBox_toggled(bool checked)
{
    if (checked) {
        m_autoUpdatetimer.start(5000);
    } else {
        m_autoUpdatetimer.stop();
    }
}

void Dialog::loadIpHistory()
{
    QStringList ipList = Config::getInstance().getIpHistory();
    ui->deviceIpEdt->clear();
    ui->deviceIpEdt->addItems(ipList);
    ui->deviceIpEdt->setContentsMargins(0, 0, 0, 0);

    if (ui->deviceIpEdt->lineEdit()) {
        ui->deviceIpEdt->lineEdit()->setMaxLength(128);
        ui->deviceIpEdt->lineEdit()->setPlaceholderText("192.168.0.1");
    }
}

void Dialog::saveIpHistory(const QString &ip)
{
    if (ip.isEmpty()) {
        return;
    }
    
    Config::getInstance().saveIpHistory(ip);
    
    // 更新ComboBox
    loadIpHistory();
    ui->deviceIpEdt->setCurrentText(ip);
}

void Dialog::showIpEditMenu(const QPoint &pos)
{
    QMenu *menu = ui->deviceIpEdt->lineEdit()->createStandardContextMenu();
    menu->addSeparator();
    
    QAction *clearHistoryAction = new QAction(tr("Clear History"), menu);
    connect(clearHistoryAction, &QAction::triggered, this, [this]() {
        Config::getInstance().clearIpHistory();
        loadIpHistory();
    });
    
    menu->addAction(clearHistoryAction);
    menu->exec(ui->deviceIpEdt->lineEdit()->mapToGlobal(pos));
    delete menu;
}

void Dialog::loadPortHistory()
{
    QStringList portList = Config::getInstance().getPortHistory();
    ui->devicePortEdt->clear();
    ui->devicePortEdt->addItems(portList);
    ui->devicePortEdt->setContentsMargins(0, 0, 0, 0);

    if (ui->devicePortEdt->lineEdit()) {
        ui->devicePortEdt->lineEdit()->setMaxLength(6);
        ui->devicePortEdt->lineEdit()->setPlaceholderText("5555");
    }
}

void Dialog::savePortHistory(const QString &port)
{
    if (port.isEmpty()) {
        return;
    }
    
    Config::getInstance().savePortHistory(port);
    
    // 更新ComboBox
    loadPortHistory();
    ui->devicePortEdt->setCurrentText(port);
}

void Dialog::showPortEditMenu(const QPoint &pos)
{
    QMenu *menu = ui->devicePortEdt->lineEdit()->createStandardContextMenu();
    menu->addSeparator();
    
    QAction *clearHistoryAction = new QAction(tr("Clear History"), menu);
    connect(clearHistoryAction, &QAction::triggered, this, [this]() {
        Config::getInstance().clearPortHistory();
        loadPortHistory();
    });
    
    menu->addAction(clearHistoryAction);
    menu->exec(ui->devicePortEdt->lineEdit()->mapToGlobal(pos));
    delete menu;
}
