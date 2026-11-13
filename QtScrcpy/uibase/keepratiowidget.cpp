#include <QResizeEvent>
#include <cmath>

#include "keepratiowidget.h"

KeepRatioWidget::KeepRatioWidget(QWidget *parent) : QWidget(parent) {}

KeepRatioWidget::~KeepRatioWidget() {}

void KeepRatioWidget::setWidget(QWidget *w)
{
    if (!w) {
        return;
    }
    w->setParent(this);
    m_subWidget = w;
}

void KeepRatioWidget::setWidthHeightRatio(float widthHeightRatio)
{
    if (fabs(m_widthHeightRatio - widthHeightRatio) < 0.000001f) {
        return;
    }
    m_widthHeightRatio = widthHeightRatio;
    adjustSubWidget();
}

const QSize KeepRatioWidget::goodSize()
{
    if (!m_subWidget || m_widthHeightRatio < 0.0f) {
        return QSize();
    }
    return m_subWidget->size();
}

void KeepRatioWidget::resizeEvent(QResizeEvent *event)
{
    Q_UNUSED(event)
    adjustSubWidget();
}

void KeepRatioWidget::adjustSubWidget()
{
    if (!m_subWidget) {
        return;
    }

    const QSize curSize = size();
    int width = curSize.width();
    int height = curSize.height();
    if (m_widthHeightRatio > 0.0f) {
        // Fit inside both dimensions without changing the containing window's size.
        if (width > height * m_widthHeightRatio) {
            width = height * m_widthHeightRatio;
        } else {
            height = width / m_widthHeightRatio;
        }
    }
    const QPoint pos((curSize.width() - width) / 2, (curSize.height() - height) / 2);
    m_subWidget->setGeometry(pos.x(), pos.y(), width, height);
}
