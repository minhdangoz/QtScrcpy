#include "devicemanagementpanel.h"

#include <QApplication>
#include <QBuffer>
#include <QComboBox>
#include <QCryptographicHash>
#include <QFile>
#include <QFrame>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QImageReader>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTableWidget>
#include <QThread>
#include <QVBoxLayout>

#include <memory>

namespace {
enum AppRole { PackageRole = Qt::UserRole, ComponentRole, CategoryRole };

QString shellQuote(QString value)
{
    value.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + value + QLatin1Char('\'');
}

QIcon fallbackIcon()
{
    QPixmap pixmap(96, 96);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#263d4a"));
    painter.drawRoundedRect(QRectF(0, 0, 96, 96), 22, 22);
    painter.setBrush(QColor("#6ed7c2"));
    for (int x : {25, 53}) {
        for (int y : {25, 53}) {
            painter.drawRoundedRect(QRectF(x, y, 18, 18), 4, 4);
        }
    }
    return QIcon(pixmap);
}

QImage decodeIcon(const QString &encoded)
{
    if (encoded.isEmpty() || encoded.size() > 131072) {
        return QImage();
    }
    QBuffer buffer;
    buffer.setData(QByteArray::fromBase64(encoded.toLatin1()));
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "PNG");
    const QSize size = reader.size();
    // Check dimensions before decoding a device-supplied image.
    if (!size.isValid() || size.width() > 256 || size.height() > 256) {
        return QImage();
    }
    return reader.read();
}

class AppDelegate : public QStyledItemDelegate
{
public:
    explicit AppDelegate(QObject *parent) : QStyledItemDelegate(parent) {}

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem background(option);
        initStyleOption(&background, index);
        background.text.clear();
        background.icon = QIcon();
        const auto *widget = option.widget;
        (widget ? widget->style() : QApplication::style())->drawControl(QStyle::CE_ItemViewItem, &background, painter, widget);
        painter->save();
        painter->setClipRect(option.rect);
        painter->setRenderHint(QPainter::Antialiasing);
        const QRect rect = option.rect.adjusted(14, 0, -14, 0);
        if (index.column() == 0) {
            qvariant_cast<QIcon>(index.data(Qt::DecorationRole)).paint(painter, QRect(rect.left(), rect.center().y() - 22, 44, 44));
            const QRect textRect = rect.adjusted(58, 0, 0, 0);
            QFont nameFont = option.font;
            nameFont.setBold(true);
            painter->setFont(nameFont);
            painter->setPen(QColor("#edf4fa"));
            painter->drawText(QRect(textRect.left(), rect.top() + 13, textRect.width(), 23), Qt::AlignVCenter,
                              QFontMetrics(nameFont).elidedText(index.data().toString(), Qt::ElideRight, textRect.width()));
            painter->setFont(option.font);
            painter->setPen(QColor("#96a9ba"));
            painter->drawText(QRect(textRect.left(), rect.top() + 36, textRect.width(), 20), Qt::AlignVCenter,
                              QFontMetrics(option.font).elidedText(index.data(PackageRole).toString(), Qt::ElideRight, textRect.width()));
        } else if (index.column() == 1) {
            const bool system = index.data(Qt::UserRole).toString() == "system";
            const QString label = index.data().toString();
            const QRect badge(rect.left(), rect.center().y() - 13, QFontMetrics(option.font).horizontalAdvance(label) + 22, 26);
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(system ? "#3a3340" : "#203e3c"));
            painter->drawRoundedRect(badge, 7, 7);
            painter->setFont(option.font);
            painter->setPen(QColor(system ? "#ddbbdd" : "#87e2c7"));
            painter->drawText(badge, Qt::AlignCenter, label);
        } else {
            painter->setFont(option.font);
            painter->setPen(QColor("#a8bac9"));
            painter->drawText(rect, Qt::AlignVCenter | Qt::AlignLeft, index.data().toString());
        }
        painter->restore();
    }
};
}

DeviceManagementPanel::DeviceManagementPanel(const QString &serial, QWidget *parent)
    : QDialog(parent), m_serial(serial), m_timeout(this)
{
    setObjectName("deviceManagementPanel");
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Device control — %1").arg(serial));
    resize(960, 720);
    setMinimumSize(760, 560);
    setStyleSheet(QStringLiteral(R"(
        QDialog#deviceManagementPanel { background: #111b25; }
        QWidget { font-size: 13px; color: #e2edf5; }
        QLabel#panelTitle { font-size: 23px; font-weight: 600; color: #f5f9fc; }
        QLabel#deviceLabel, QLabel#catalogHint, QLabel#appCount { color: #91a6b8; }
        QLabel#deviceState { color: #77ddbb; background: #203b36; border-radius: 10px; padding: 5px 12px; }
        QLabel#deviceState[online="false"] { color: #efb1b8; background: #402c37; }
        QTabWidget::pane { border: 0; background: #111b25; }
        QTabBar::tab { min-height: 22px; min-width: 120px; padding: 10px 18px; background: #111b25; border: 0; color: #91a6b8; }
        QTabBar::tab:selected { color: #7ee2c9; border-bottom: 2px solid #65d4b7; }
        QLineEdit#appSearch, QComboBox#appTypeFilter, QComboBox#appScopeFilter { background: #1b2835; border: 1px solid #304253; border-radius: 8px; padding: 0 12px; min-height: 40px; }
        QLineEdit#appSearch:focus { border: 1px solid #69d8bb; }
        QComboBox#appTypeFilter { min-width: 125px; }
        QComboBox QAbstractItemView { background: #1b2835; selection-background-color: #294b49; }
        QPushButton { background: #263747; border: 1px solid #354b5d; border-radius: 8px; padding: 10px 16px; color: #deebf4; }
        QPushButton:hover { background: #30485a; border-color: #547285; }
        QPushButton:disabled { color: #647b8d; background: #1b2935; border-color: #2a3a47; }
        QPushButton#openAppButton { color: #102b25; background: #79ddc1; border-color: #79ddc1; font-weight: 600; }
        QPushButton#openAppButton:hover { background: #98ebd3; }
        QPushButton#openAppButton:disabled { color: #617e76; background: #28463e; border-color: #28463e; }
        QPushButton#clearDataButton { color: #e8a6ae; background: #2c2731; border-color: #553844; }
        QPushButton#clearDataButton:hover { background: #44303b; }
        QPushButton#clearDataButton:disabled { color: #7e6872; background: #25232c; border-color: #39303b; }
        QTableWidget#appTable { background: #17232f; alternate-background-color: #1a2835; border: 1px solid #2b3c4c; border-radius: 9px; gridline-color: transparent; outline: none; }
        QTableWidget#appTable::item { border: 0; padding: 0; }
        QTableWidget#appTable::item:selected { background: #244641; }
        QTableWidget#appTable::item:hover { background: #213847; }
        QHeaderView::section { background: #1e2d3b; color: #a4b9c9; padding: 10px 14px; border: 0; border-bottom: 1px solid #304354; font-weight: 600; }
        QFrame#selectedAppCard { background: #1b2b38; border: 1px solid #304657; border-radius: 10px; }
        QFrame#selectedAppCard QLabel { background: transparent; border: 0; }
        QLabel#selectedAppName { font-weight: 600; font-size: 15px; }
        QLabel#selectedAppPackage { color: #92a8ba; font-size: 12px; }
        QLabel#appStatus { color: #9ab0c0; padding: 4px 0; }
        QLabel#appStatus[error="true"] { color: #f0a9b0; }
        QLabel#emptyTitle { font-size: 18px; font-weight: 600; color: #d7e5ef; }
        QLabel#emptyHint { color: #91a6b8; }
        QProgressBar { background: #203240; border: 0; border-radius: 2px; max-height: 3px; }
        QProgressBar::chunk { background: #75ddbf; }
    )"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 22, 24, 18);
    layout->setSpacing(16);
    auto *heading = new QHBoxLayout;
    auto *titles = new QVBoxLayout;
    titles->setSpacing(6);
    auto *title = new QLabel(tr("Device control"), this);
    title->setObjectName("panelTitle");
    titles->addWidget(title);
    m_deviceLabel = new QLabel(tr("Device: %1").arg(serial), this);
    m_deviceLabel->setObjectName("deviceLabel");
    m_deviceLabel->setTextFormat(Qt::PlainText);
    m_deviceLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    titles->addWidget(m_deviceLabel);
    heading->addLayout(titles, 1);
    m_deviceState = new QLabel(tr("Connected"), this);
    m_deviceState->setObjectName("deviceState");
    heading->addWidget(m_deviceState, 0, Qt::AlignTop);
    layout->addLayout(heading);
    auto *tabs = new QTabWidget(this);
    layout->addWidget(tabs, 1);
    auto *appTab = new QWidget(tabs);
    tabs->addTab(appTab, tr("App management"));
    auto *appLayout = new QVBoxLayout(appTab);
    appLayout->setContentsMargins(0, 16, 0, 0);
    appLayout->setSpacing(12);
    auto *description = new QHBoxLayout;
    auto *hint = new QLabel(tr("Manage apps and packages for the active Android user"), appTab);
    hint->setObjectName("catalogHint");
    description->addWidget(hint, 1);
    m_countLabel = new QLabel(appTab);
    m_countLabel->setObjectName("appCount");
    description->addWidget(m_countLabel);
    appLayout->addLayout(description);
    auto *filters = new QHBoxLayout;
    filters->setSpacing(10);
    m_search = new QLineEdit(appTab);
    m_search->setObjectName("appSearch");
    m_search->setPlaceholderText(tr("Search apps or packages…"));
    m_search->setClearButtonEnabled(true);
    m_scopeFilter = new QComboBox(appTab);
    m_scopeFilter->setObjectName("appScopeFilter");
    m_scopeFilter->addItem(tr("Launchable apps"), false);
    m_scopeFilter->addItem(tr("All packages"), true);
    m_scopeFilter->setToolTip(tr("Include installed packages without a phone or TV launcher"));
    m_typeFilter = new QComboBox(appTab);
    m_typeFilter->setObjectName("appTypeFilter");
    m_typeFilter->addItem(tr("All types"), QString());
    m_typeFilter->addItem(tr("User apps"), QStringLiteral("user"));
    m_typeFilter->addItem(tr("System apps"), QStringLiteral("system"));
    m_refreshButton = new QPushButton(tr("Refresh"), appTab);
    m_refreshButton->setIcon(style()->standardIcon(QStyle::SP_BrowserReload));
    m_refreshButton->setObjectName("refreshAppsButton");
    filters->addWidget(m_search, 1);
    filters->addWidget(m_scopeFilter);
    filters->addWidget(m_typeFilter);
    filters->addWidget(m_refreshButton);
    appLayout->addLayout(filters);
    m_progress = new QProgressBar(appTab);
    m_progress->setRange(0, 0);
    m_progress->setTextVisible(false);
    appLayout->addWidget(m_progress);
    m_results = new QStackedWidget(appTab);
    m_apps = new QTableWidget(0, 3, m_results);
    m_apps->setObjectName("appTable");
    m_apps->setHorizontalHeaderLabels({tr("Application"), tr("Type"), tr("Launcher")});
    m_apps->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_apps->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_apps->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_apps->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_apps->setColumnWidth(1, 110);
    m_apps->setColumnWidth(2, 125);
    m_apps->verticalHeader()->hide();
    m_apps->verticalHeader()->setDefaultSectionSize(72);
    m_apps->setShowGrid(false);
    m_apps->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_apps->setSelectionMode(QAbstractItemView::SingleSelection);
    m_apps->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_apps->setAlternatingRowColors(true);
    m_apps->setSortingEnabled(true);
    m_apps->sortItems(0, Qt::AscendingOrder);
    m_apps->setItemDelegate(new AppDelegate(m_apps));
    m_apps->setToolTip(tr("Double-click an app to open it. Click a column header to sort."));
    m_results->addWidget(m_apps);
    auto *empty = new QWidget(m_results);
    auto *emptyLayout = new QVBoxLayout(empty);
    emptyLayout->setSpacing(12);
    emptyLayout->addStretch();
    auto *emptyIcon = new QLabel(empty);
    emptyIcon->setPixmap(fallbackIcon().pixmap(64, 64));
    emptyIcon->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(emptyIcon);
    m_emptyTitle = new QLabel(empty);
    m_emptyTitle->setObjectName("emptyTitle");
    m_emptyTitle->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(m_emptyTitle);
    m_emptyHint = new QLabel(empty);
    m_emptyHint->setObjectName("emptyHint");
    m_emptyHint->setWordWrap(true);
    m_emptyHint->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(m_emptyHint);
    emptyLayout->addStretch();
    m_results->addWidget(empty);
    appLayout->addWidget(m_results, 1);
    auto *selection = new QFrame(appTab);
    selection->setObjectName("selectedAppCard");
    auto *actions = new QHBoxLayout(selection);
    actions->setContentsMargins(16, 14, 16, 14);
    actions->setSpacing(12);
    m_selectedIcon = new QLabel(selection);
    m_selectedIcon->setFixedSize(44, 44);
    actions->addWidget(m_selectedIcon);
    auto *selectionText = new QVBoxLayout;
    selectionText->setSpacing(4);
    m_selectedName = new QLabel(selection);
    m_selectedName->setObjectName("selectedAppName");
    m_selectedName->setTextFormat(Qt::PlainText);
    m_selectedName->setMinimumWidth(0);
    m_selectedName->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_selectedPackage = new QLabel(selection);
    m_selectedPackage->setObjectName("selectedAppPackage");
    m_selectedPackage->setTextFormat(Qt::PlainText);
    m_selectedPackage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    selectionText->addWidget(m_selectedName);
    selectionText->addWidget(m_selectedPackage);
    actions->addLayout(selectionText, 1);
    m_openButton = new QPushButton(tr("Open app"), selection);
    m_openButton->setObjectName("openAppButton");
    m_openButton->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
    m_clearButton = new QPushButton(tr("Clear data…"), selection);
    m_clearButton->setObjectName("clearDataButton");
    m_clearButton->setToolTip(tr("Delete the selected app's data for the displayed Android user"));
    for (auto *button : {m_refreshButton, m_openButton, m_clearButton}) {
        button->setAutoDefault(false);
    }
    actions->addWidget(m_openButton);
    actions->addWidget(m_clearButton);
    appLayout->addWidget(selection);
    m_status = new QLabel(appTab);
    m_status->setObjectName("appStatus");
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    appLayout->addWidget(m_status);
    connect(m_search, &QLineEdit::textChanged, this, &DeviceManagementPanel::filterApps);
    connect(m_scopeFilter, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this, &DeviceManagementPanel::filterApps);
    connect(m_typeFilter, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this, &DeviceManagementPanel::filterApps);
    connect(m_refreshButton, &QPushButton::clicked, this, &DeviceManagementPanel::refreshApps);
    connect(m_openButton, &QPushButton::clicked, this, &DeviceManagementPanel::openApp);
    connect(m_clearButton, &QPushButton::clicked, this, &DeviceManagementPanel::clearAppData);
    connect(m_apps, &QTableWidget::itemSelectionChanged, this, &DeviceManagementPanel::updateActions);
    connect(m_apps, &QTableWidget::cellDoubleClicked, this, &DeviceManagementPanel::openApp);
    connect(m_apps->model(), &QAbstractItemModel::layoutChanged, this, &DeviceManagementPanel::filterApps);
    connect(&m_adb, &qsc::AdbProcess::adbProcessResult, this, &DeviceManagementPanel::handleResult);
    // The catalog contains base64 PNGs; keep it out of the main-window log.
    m_adb.setLogOutput(false);
    m_timeout.setSingleShot(true);
    m_timeout.setObjectName("commandTimeout");
    connect(&m_timeout, &QTimer::timeout, this, [this]() { m_timedOut = true; m_adb.kill(); });
    filterApps();
    QTimer::singleShot(0, this, [this]() { loadApps(true); });
}

DeviceManagementPanel::~DeviceManagementPanel()
{
    if (m_busy) emit operationUpdated(tr("Panel closed during an operation; completion is unconfirmed. Check the device before retrying."), 3);
    m_timeout.stop();
    disconnect(&m_adb, nullptr, this, nullptr);
    m_adb.kill();
}

void DeviceManagementPanel::setDeviceAvailable(bool available)
{
    if (m_deviceAvailable == available) {
        return;
    }
    m_deviceAvailable = available;
    invalidateCatalogCache();
    m_loaded = false;
    m_connectionChangedDuringLoad = m_busy;
    m_deviceState->setText(available ? tr("Connected") : tr("Disconnected"));
    m_deviceState->setProperty("online", available);
    m_deviceState->style()->unpolish(m_deviceState);
    m_deviceState->style()->polish(m_deviceState);
    if (!m_busy) {
        finish(available ? tr("Device reconnected. Refresh the app list before continuing.")
                         : tr("Device disconnected or unauthorized. Reconnect and refresh the app list."), !available);
    }
    updateActions();
}

void DeviceManagementPanel::refreshApps()
{
    loadApps(false);
}

void DeviceManagementPanel::loadApps(bool useCache)
{
    if (m_busy) {
        return;
    }
    if (!useCache) {
        invalidateCatalogCache();
    }
    m_useCachedCatalog = useCache;
    m_userId = -1;
    m_loaded = false;
    m_connectionChangedDuringLoad = false;
    m_deviceLabel->setText(tr("Device: %1").arg(m_serial));
    filterApps();
    m_status->setText(tr("Loading all packages in the background…"));
    execute(Operation::CurrentUser, {"shell", "am", "get-current-user"});
}

void DeviceManagementPanel::execute(Operation operation, const QStringList &arguments)
{
    m_busy = true;
    m_timedOut = false;
    m_operation = operation;
    if (operation == Operation::CurrentUser || operation == Operation::Launch || operation == Operation::Clear) {
        emit operationUpdated(operation == Operation::Launch ? tr("Requesting launch of %1…").arg(m_actionPackage)
                              : operation == Operation::Clear ? tr("Clearing data for %1…").arg(m_actionPackage)
                              : tr("Loading apps…"), 0);
    }
    updateActions();
    m_timeout.start(30000);
    m_adb.execute(m_serial, arguments);
}

void DeviceManagementPanel::pushCatalogHelper()
{
    if (m_remoteHelper.isEmpty()) {
        QFile resource(":/devicehelper/app-catalog.dex");
        if (!resource.open(QIODevice::ReadOnly) || !m_helperFile.open()) {
            finish(tr("Cannot prepare the app catalog helper."), true);
            return;
        }
        const QByteArray dex = resource.readAll();
        if (dex.isEmpty() || m_helperFile.write(dex) != dex.size() || !m_helperFile.flush()) {
            m_helperFile.close();
            m_helperFile.remove();
            finish(tr("Cannot write the app catalog helper."), true);
            return;
        }
        // Release the handle before adb opens the file, including on Windows.
        m_helperFile.close();
        m_remoteHelper = "/data/local/tmp/qtscrcpy-app-catalog-"
                + QString::fromLatin1(QCryptographicHash::hash(dex, QCryptographicHash::Sha256).toHex().left(16)) + ".dex";
    }
    execute(Operation::PushCatalog, {"push", m_helperFile.fileName(), m_remoteHelper});
}

QCache<QString, QVector<DeviceManagementPanel::AppEntry>> &DeviceManagementPanel::catalogCache()
{
    // Session cache shared by reopened panels; image data is implicitly shared by Qt.
    static QCache<QString, QVector<AppEntry>> cache(64 * 1024 * 1024);
    return cache;
}

QString DeviceManagementPanel::catalogCacheKey() const
{
    return QString::number(m_serial.size()) + ':' + m_serial + ':' + QString::number(m_userId);
}

void DeviceManagementPanel::invalidateCatalogCache()
{
    const QString prefix = QString::number(m_serial.size()) + ':' + m_serial + ':';
    for (const auto &key : catalogCache().keys()) {
        if (key.startsWith(prefix)) {
            catalogCache().remove(key);
        }
    }
}

DeviceManagementPanel::CatalogResult DeviceManagementPanel::parseCatalog(const QString &output, int userId)
{
    CatalogResult result;
    if (output.size() > 16 * 1024 * 1024) {
        result.error = tr("The app catalog is too large.");
        return result;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(output.toUtf8(), &parseError);
    const QJsonObject root = document.object();
    if (parseError.error != QJsonParseError::NoError || !document.isObject()
            || root.value("version").toInt(-1) != 1 || root.value("user").toInt(-1) != userId
            || !root.value("apps").isArray() || root.value("apps").toArray().size() > 2048) {
        result.error = tr("Invalid app catalog or Android user mismatch.");
        return result;
    }
    static const QRegularExpression packagePattern("^[A-Za-z0-9_]+(?:\\.[A-Za-z0-9_]+)*$");
    static const QRegularExpression componentPattern("^([A-Za-z0-9_.]+)/[A-Za-z0-9_.$]+$");
    QSet<QString> packages;
    QVector<AppEntry> entries;
    for (const auto &value : root.value("apps").toArray()) {
        const auto app = value.toObject();
        AppEntry entry;
        entry.package = app.value("package").toString();
        entry.label = app.value("label").toString().trimmed();
        entry.component = app.value("component").toString();
        entry.category = app.value("category").toString();
        const auto component = componentPattern.match(entry.component);
        const bool noLauncher = entry.component.isEmpty() && entry.category.isEmpty() && !app.value("tv").toBool();
        const bool validLauncher = component.hasMatch() && component.captured(1) == entry.package
                && (entry.category == "android.intent.category.LAUNCHER" || entry.category == "android.intent.category.LEANBACK_LAUNCHER");
        if (entry.package.size() > 255 || entry.component.size() > 1024
                || !packagePattern.match(entry.package).hasMatch() || !app.value("system").isBool()
                || !app.value("component").isString() || !app.value("category").isString() || !app.value("tv").isBool()
                || !(validLauncher || noLauncher)
                || entry.label.size() > 512) {
            result.error = tr("Invalid package or launcher entry in the app catalog.");
            return result;
        }
        if (packages.contains(entry.package)) {
            continue;
        }
        packages.insert(entry.package);
        if (entry.label.isEmpty()) {
            entry.label = entry.package;
        }
        entry.label.replace('\n', ' ').replace('\r', ' ');
        entry.system = app.value("system").toBool();
        entry.tv = app.value("tv").toBool() || entry.category == "android.intent.category.LEANBACK_LAUNCHER";
        entry.image = decodeIcon(app.value("icon").toString());
        entries.append(entry);
    }
    result.entries = entries;
    return result;
}

void DeviceManagementPanel::parseCatalogInBackground(const QString &output)
{
    const int userId = m_userId;
    auto result = std::make_shared<CatalogResult>();
    // The worker owns only value data. Closing the panel cancels delivery without
    // waiting on image decoding or accessing GUI objects from the worker thread.
    auto *worker = QThread::create([output, userId, result]() {
        *result = parseCatalog(output, userId);
    });
    connect(worker, &QThread::finished, this, [this, result]() {
        if (!result->error.isEmpty()) {
            finish(tr("Cannot load the app catalog: %1").arg(result->error), true);
            return;
        }
        m_catalog = result->entries;
        completeCatalogLoad();
    }, Qt::QueuedConnection);
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
}

void DeviceManagementPanel::completeCatalogLoad(bool fromCache)
{
    m_loaded = m_deviceAvailable && !m_connectionChangedDuringLoad;
    if (m_loaded && !fromCache) {
        qint64 cost = 1;
        for (const auto &entry : m_catalog) {
            cost += entry.image.sizeInBytes() + 2 * (entry.package.size() + entry.label.size()
                                                  + entry.component.size() + entry.category.size()) + sizeof(AppEntry);
        }
        if (cost <= catalogCache().maxCost()) {
            catalogCache().insert(catalogCacheKey(), new QVector<AppEntry>(m_catalog), static_cast<int>(cost));
        }
    }
    populateApps();
    finish(m_loaded ? (fromCache ? tr("Apps loaded from cache. Refresh to check for package changes.")
                                : tr("Apps loaded and cached. Filters and sorting use the cached list."))
                    : tr("Device connection changed while loading. Refresh the app list before continuing."));
}

void DeviceManagementPanel::handleResult(qsc::AdbProcess::ADB_EXEC_RESULT result)
{
    if (m_operation == Operation::None || result == qsc::AdbProcess::AER_SUCCESS_START) {
        return;
    }
    if (result == qsc::AdbProcess::AER_ERROR_START && m_adb.isRuning()) {
        return;
    }
    m_timeout.stop();
    const Operation operation = m_operation;
    m_operation = Operation::None;
    const QString output = m_adb.getStdOut().trimmed();
    const QString error = m_adb.getErrorOut().trimmed();
    if (m_timedOut) {
        finish(tr("Command timed out. Check the connection and refresh. An interrupted action may have completed on the device."), true);
        return;
    }
    if (result != qsc::AdbProcess::AER_SUCCESS_EXEC) {
        QString detail = error.isEmpty() ? output.left(1000) : error.left(1000);
        if (result == qsc::AdbProcess::AER_ERROR_MISSING_BINARY) {
            detail = tr("ADB could not be started. Check the ADB path.");
        } else if (detail.isEmpty()) {
            detail = tr("Check the device connection and USB debugging authorization.");
        }
        finish(tr("Command failed: %1").arg(detail), true);
        return;
    }
    switch (operation) {
    case Operation::CurrentUser: {
        bool valid = false;
        m_userId = output.toInt(&valid);
        if (!valid || m_userId < 0) {
            finish(tr("Cannot determine the active Android user: %1").arg(output.left(1000)), true);
            return;
        }
        m_deviceLabel->setText(tr("%1  ·  Android user: %2").arg(m_serial).arg(m_userId));
        if (m_useCachedCatalog && m_deviceAvailable && !m_connectionChangedDuringLoad) {
            if (const auto *cached = catalogCache().object(catalogCacheKey())) {
                m_catalog = *cached;
                completeCatalogLoad(true);
                return;
            }
        }
        QTimer::singleShot(0, this, &DeviceManagementPanel::pushCatalogHelper);
        return;
    }
    case Operation::PushCatalog:
        QTimer::singleShot(0, this, [this]() {
            execute(Operation::QueryCatalog, {"shell", "CLASSPATH=" + m_remoteHelper, "app_process", "/",
                                             "com.qtscrcpy.AppCatalog", QString::number(m_userId), "all"});
        });
        return;
    case Operation::QueryCatalog: {
        parseCatalogInBackground(output);
        return;
    }
    case Operation::Launch:
        if (output.contains("Error:", Qt::CaseInsensitive) || output.contains("Exception", Qt::CaseInsensitive)
                || error.contains("Error", Qt::CaseInsensitive) || error.contains("Exception", Qt::CaseInsensitive)
                || !output.contains("Starting: Intent")) {
            finish(tr("Could not open %1: %2 %3").arg(m_actionPackage, output.left(1000), error.left(1000)), true);
        } else {
            finish(tr("Launch requested for %1.").arg(m_actionPackage));
        }
        return;
    case Operation::Clear:
        finish(output == "Success" ? tr("Data cleared for %1 (Android user %2).").arg(m_actionPackage).arg(m_userId)
                                   : tr("Could not clear data for %1: %2 %3").arg(m_actionPackage, output.left(1000), error.left(1000)), output != "Success");
        return;
    case Operation::None:
        return;
    }
}

void DeviceManagementPanel::populateApps()
{
    const QSignalBlocker selectionBlocker(m_apps);
    m_apps->setUpdatesEnabled(false);
    m_apps->setSortingEnabled(false);
    m_apps->setRowCount(m_catalog.size());
    int row = 0;
    const QIcon fallback = fallbackIcon();
    for (const auto &app : m_catalog) {
        const QIcon icon = app.image.isNull() ? fallback : QIcon(QPixmap::fromImage(app.image));
        auto *name = new QTableWidgetItem(icon, app.label);
        name->setData(PackageRole, app.package);
        name->setData(ComponentRole, app.component);
        name->setData(CategoryRole, app.category);
        name->setToolTip(app.label + '\n' + app.package);
        m_apps->setItem(row, 0, name);
        auto *type = new QTableWidgetItem(app.system ? tr("System") : tr("User"));
        type->setData(Qt::UserRole, app.system ? "system" : "user");
        m_apps->setItem(row, 1, type);
        const bool phone = app.category == "android.intent.category.LAUNCHER";
        m_apps->setItem(row, 2, new QTableWidgetItem(app.component.isEmpty() ? tr("None")
                                                  : (phone && app.tv ? tr("Phone · TV") : (phone ? tr("Phone") : tr("TV")))));
        ++row;
    }
    m_apps->setSortingEnabled(true);
    filterApps();
    m_apps->setUpdatesEnabled(true);
}

QString DeviceManagementPanel::selectedPackage() const
{
    const int row = m_apps->currentRow();
    if (row < 0 || m_apps->isRowHidden(row) || !m_apps->item(row, 0)) {
        return QString();
    }
    return m_apps->item(row, 0)->data(PackageRole).toString();
}

void DeviceManagementPanel::filterApps()
{
    const QString search = m_search->text().trimmed();
    const QString type = m_typeFilter->currentData().toString();
    const bool allPackages = m_scopeFilter->currentData().toBool();
    int visible = 0;
    int total = 0;
    for (int row = 0; row < m_apps->rowCount(); ++row) {
        const auto *app = m_apps->item(row, 0);
        const auto *typeItem = m_apps->item(row, 1);
        const bool inScope = app && (allPackages || !app->data(ComponentRole).toString().isEmpty());
        total += inScope ? 1 : 0;
        const bool matches = inScope && typeItem
                && (app->text().contains(search, Qt::CaseInsensitive) || app->data(PackageRole).toString().contains(search, Qt::CaseInsensitive))
                && (type.isEmpty() || typeItem->data(Qt::UserRole).toString() == type);
        m_apps->setRowHidden(row, !matches);
        visible += matches ? 1 : 0;
    }
    m_countLabel->setText((m_scopeFilter->currentData().toBool() ? tr("%1 / %2 packages") : tr("%1 / %2 apps"))
                         .arg(visible).arg(total));
    m_results->setCurrentIndex(visible ? 0 : 1);
    updateActions();
}

void DeviceManagementPanel::updateActions()
{
    const QString package = selectedPackage();
    const bool actionable = !m_busy && m_deviceAvailable && m_loaded && m_userId >= 0 && !package.isEmpty();
    const auto *item = package.isEmpty() ? nullptr : m_apps->item(m_apps->currentRow(), 0);
    const bool launchable = item && !item->data(ComponentRole).toString().isEmpty();
    m_openButton->setEnabled(actionable && launchable);
    m_openButton->setToolTip(item && !launchable ? tr("This package has no enabled phone or TV launcher") : QString());
    m_clearButton->setEnabled(actionable);
    m_refreshButton->setEnabled(!m_busy);
    m_apps->setEnabled(m_deviceAvailable);
    m_progress->setVisible(m_busy);
    m_selectedIcon->setPixmap((item ? item->icon() : fallbackIcon()).pixmap(44, 44));
    m_selectedName->setText(item ? item->text() : tr("Select an app or package"));
    m_selectedPackage->setText(item ? package : tr("Double-click an app to open it"));
    m_selectedName->setToolTip(item ? item->text() : QString());
    m_selectedPackage->setToolTip(package);
    const bool allPackages = m_scopeFilter->currentData().toBool();
    m_emptyTitle->setText(m_busy ? tr("Loading your apps…") : (m_loaded
                         ? (m_apps->rowCount() ? tr("No matching apps or packages") : (allPackages ? tr("No installed packages") : tr("No launchable apps")))
                         : tr("Refresh to load apps")));
    m_emptyHint->setText(m_busy ? tr("Getting app names and icons from your device")
                              : (m_apps->rowCount() || allPackages ? tr("Try another name, change the filters or refresh the list")
                                                                  : tr("Choose All packages to include packages without a launcher")));
}

void DeviceManagementPanel::openApp()
{
    if (m_busy || !m_deviceAvailable || !m_loaded || m_userId < 0 || selectedPackage().isEmpty()) {
        return;
    }
    const auto *item = m_apps->item(m_apps->currentRow(), 0);
    if (item->data(ComponentRole).toString().isEmpty()) {
        return;
    }
    m_actionPackage = selectedPackage();
    m_status->setText(tr("Opening %1…").arg(item->text()));
    execute(Operation::Launch, {"shell", "am", "start", "--user", QString::number(m_userId),
                               "-a", "android.intent.action.MAIN", "-c", item->data(CategoryRole).toString(),
                               "-f", "0x10200000", "-n", shellQuote(item->data(ComponentRole).toString())});
}

void DeviceManagementPanel::clearAppData()
{
    if (m_busy || !m_deviceAvailable || !m_loaded || m_userId < 0 || selectedPackage().isEmpty()) {
        return;
    }
    const QString package = selectedPackage();
    QMessageBox confirmation(QMessageBox::Warning, tr("Clear app data"),
                             tr("Delete all app data and sign-in state?\n\nPackage: %1\nDevice: %2\nAndroid user: %3\n\nThis cannot be undone.")
                             .arg(package, m_serial).arg(m_userId), QMessageBox::Yes | QMessageBox::Cancel, this);
    confirmation.setTextFormat(Qt::PlainText);
    confirmation.setDefaultButton(QMessageBox::Cancel);
    if (confirmation.exec() != QMessageBox::Yes || !m_deviceAvailable || !m_loaded) {
        return;
    }
    m_actionPackage = package;
    m_status->setText(tr("Clearing data for %1…").arg(package));
    execute(Operation::Clear, {"shell", "pm", "clear", "--user", QString::number(m_userId), package});
}

void DeviceManagementPanel::finish(const QString &message, bool error)
{
    emit operationUpdated(message, error ? 2 : 1);
    m_busy = false;
    m_operation = Operation::None;
    m_status->setText(error ? tr("Error: %1").arg(message) : message);
    if (!m_deviceAvailable) {
        m_status->setText(m_status->text() + tr("\nDevice disconnected or unauthorized. Reconnect and refresh the app list."));
    }
    m_status->setProperty("error", error);
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
    updateActions();
}
