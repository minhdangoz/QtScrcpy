#ifndef NOTIFICATIONPANEL_H
#define NOTIFICATIONPANEL_H

#include <QFrame>
#include <QVector>

class QVBoxLayout;

// Shared, bounded activity state. IDs let asynchronous work update its own row.
class NotificationCenter : public QObject
{
    Q_OBJECT
public:
    enum State { Running, Success, Error, Info };
    struct Entry { QString id; QString text; int state; };
    static NotificationCenter &instance();
    const QVector<Entry> &entries() const { return m_entries; }
    void post(const QString &id, const QString &text, int state = Info);
    void dismiss(const QString &id);
signals:
    void changed();
private:
    QVector<Entry> m_entries;
};

class NotificationPanel : public QFrame
{
    Q_OBJECT
public:
    explicit NotificationPanel(QWidget *parent, bool overlay = false);
protected:
    bool eventFilter(QObject *object, QEvent *event) override;
private:
    void refresh();
    void positionOverlay();
    QVBoxLayout *m_rows;
    bool m_overlay;
};

#endif
