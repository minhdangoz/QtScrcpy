#ifndef DEVICEMANAGEMENTPANEL_H
#define DEVICEMANAGEMENTPANEL_H

#include <QDialog>
#include <QIcon>
#include <QStringList>
#include <QTemporaryFile>
#include <QTimer>
#include <QVector>

#include "adbprocess.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QStackedWidget;
class QProgressBar;

class DeviceManagementPanel : public QDialog
{
    Q_OBJECT

public:
    explicit DeviceManagementPanel(const QString &serial, QWidget *parent = nullptr);
    ~DeviceManagementPanel() override;
    void setDeviceAvailable(bool available);

private:
    enum class Operation { None, CurrentUser, PushCatalog, QueryCatalog, Launch, Clear };
    struct AppEntry {
        QString package;
        QString label;
        QString component;
        QString category;
        QIcon icon;
        bool system = false;
        bool tv = false;
    };

    void refreshApps();
    void openApp();
    void clearAppData();
    void execute(Operation operation, const QStringList &arguments);
    void handleResult(qsc::AdbProcess::ADB_EXEC_RESULT result);
    void pushCatalogHelper();
    void populateApps();
    void filterApps();
    void updateActions();
    void finish(const QString &message, bool error = false);
    QString selectedPackage() const;
    bool parseCatalog(const QString &output, QString &error);

    const QString m_serial;
    qsc::AdbProcess m_adb;
    QTimer m_timeout;
    Operation m_operation = Operation::None;
    bool m_busy = false;
    bool m_timedOut = false;
    bool m_deviceAvailable = true;
    bool m_loaded = false;
    bool m_connectionChangedDuringLoad = false;
    int m_userId = -1;
    QString m_actionPackage;
    QVector<AppEntry> m_catalog;
    QTemporaryFile m_helperFile;
    QString m_remoteHelper;
    QLabel *m_deviceLabel;
    QLabel *m_deviceState;
    QLineEdit *m_search;
    QComboBox *m_typeFilter;
    QPushButton *m_refreshButton;
    QPushButton *m_openButton;
    QPushButton *m_clearButton;
    QTableWidget *m_apps;
    QLabel *m_countLabel;
    QLabel *m_status;
    QLabel *m_selectedName;
    QLabel *m_selectedPackage;
    QLabel *m_selectedIcon;
    QStackedWidget *m_results;
    QLabel *m_emptyTitle;
    QLabel *m_emptyHint;
    QProgressBar *m_progress;
};

#endif // DEVICEMANAGEMENTPANEL_H
