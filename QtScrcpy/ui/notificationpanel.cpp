#include "notificationpanel.h"

#include <QEvent>
#include <QLabel>
#include <QPushButton>
#include <QTime>
#include <QUuid>
#include <QVBoxLayout>

NotificationCenter &NotificationCenter::instance()
{
    static NotificationCenter center;
    return center;
}

void NotificationCenter::post(const QString &id, const QString &text, int state)
{
    const QString key = id.isEmpty() ? QUuid::createUuid().toString() : id;
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].id == key) {
            m_entries.remove(i);
            break;
        }
    }
    m_entries.prepend({key, QTime::currentTime().toString("HH:mm:ss") + "  " + text, state});
    while (m_entries.size() > 3) m_entries.removeLast();
    emit changed();
}

void NotificationCenter::dismiss(const QString &id)
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].id == id) {
            m_entries.remove(i);
            emit changed();
            return;
        }
    }
}

NotificationPanel::NotificationPanel(QWidget *parent, bool overlay)
    : QFrame(parent), m_rows(new QVBoxLayout(this)), m_overlay(overlay)
{
    setObjectName("notificationPanel");
    setStyleSheet("QFrame#notificationPanel { background: #182a38; border: 1px solid #365063; border-radius: 8px; }"
                  "QLabel { background: transparent; border: none; color: #e6f0f7; font-size: 12px; }"
                  "QPushButton { color: #b3c7d7; background: transparent; border: none; padding: 2px; }");
    m_rows->setContentsMargins(12, 8, 12, 8);
    m_rows->setSpacing(6);
    if (overlay) parent->installEventFilter(this);
    connect(&NotificationCenter::instance(), &NotificationCenter::changed, this, &NotificationPanel::refresh);
    refresh();
}

void NotificationPanel::refresh()
{
    while (auto *item = m_rows->takeAt(0)) {
        item->widget()->hide();
        item->widget()->deleteLater();
        delete item;
    }
    for (const auto &entry : NotificationCenter::instance().entries()) {
        auto *row = new QWidget(this);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *status = new QLabel(entry.state == NotificationCenter::Running ? tr("Working…")
                                  : entry.state == NotificationCenter::Success ? tr("Done")
                                  : entry.state == NotificationCenter::Error ? tr("Failed") : tr("Info"), row);
        status->setStyleSheet(QString("color: %1; font-weight: bold;")
                             .arg(entry.state == NotificationCenter::Error ? "#ffb1b1"
                                  : entry.state == NotificationCenter::Success ? "#8ee9bd" : "#a9c5d7"));
        auto *message = new QLabel(entry.text, row);
        message->setObjectName("notificationMessage");
        message->setTextFormat(Qt::PlainText);
        message->setWordWrap(true);
        message->setTextInteractionFlags(Qt::TextSelectableByMouse);
        // Keep raw diagnostics in the tooltip without letting a large ADB response grow the panel.
        message->setToolTip(entry.text);
        message->setMaximumHeight(48);
        auto *close = new QPushButton(QString::fromUtf8("×"), row);
        close->setFixedSize(24, 24);
        close->setToolTip(tr("Dismiss notification"));
        const QString id = entry.id;
        connect(close, &QPushButton::clicked, this, [id]() { NotificationCenter::instance().dismiss(id); });
        layout->addWidget(status);
        layout->addWidget(message, 1);
        layout->addWidget(close);
        m_rows->addWidget(row);
    }
    setVisible(!NotificationCenter::instance().entries().isEmpty());
    if (m_overlay) positionOverlay();
}

void NotificationPanel::positionOverlay()
{
    setFixedWidth(qMax(1, qMin(460, parentWidget()->width() - 24)));
    adjustSize();
    move(qMax(0, parentWidget()->width() - width() - 12), 12);
    raise();
}

bool NotificationPanel::eventFilter(QObject *object, QEvent *event)
{
    if (object == parentWidget() && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) positionOverlay();
    return QFrame::eventFilter(object, event);
}
