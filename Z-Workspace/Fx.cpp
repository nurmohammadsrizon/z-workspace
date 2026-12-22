#include "Fx.h"
#include "Theme.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

DashboardBackdrop::DashboardBackdrop(QWidget* parent) : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    connect(&Theme::I(), &Theme::changed, this, [this] { update(); });
}

void DashboardBackdrop::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const Theme& theme = Theme::I();
    const int w = width();
    const int h = height();

    QLinearGradient background(0, 0, 0, h);
    background.setColorAt(0.0, tint(QColor(3, 6, 16)));
    background.setColorAt(0.62, tint(QColor(5, 8, 22)));
    background.setColorAt(1.0, QColor(12, 5, 23));
    painter.fillRect(rect(), background);

    // A quiet, stationary floor grid keeps the cyberpunk look without animation.
    const int horizon = int(h * 0.72);
    QLinearGradient glow(0, horizon - 50, 0, horizon + 90);
    glow.setColorAt(0.0, withAlpha(theme.secondary, 0));
    glow.setColorAt(0.5, withAlpha(theme.secondary, 20));
    glow.setColorAt(1.0, withAlpha(theme.secondary, 0));
    painter.fillRect(0, horizon - 50, w, 140, glow);

    painter.setPen(QPen(withAlpha(theme.secondary, 13), 1));
    for (int i = -7; i <= 7; ++i) {
        const qreal x = w / 2.0 + i * w / 14.0;
        painter.drawLine(QPointF(w / 2.0 + i * 3, horizon), QPointF(x, h));
    }
    for (int i = 1; i <= 5; ++i) {
        const qreal t = qreal(i) / 5.0;
        const qreal y = horizon + (h - horizon) * t * t;
        painter.drawLine(0, int(y), w, int(y));
    }

    QPainterPath border;
    border.addPolygon(chamferPoly(QRectF(rect()).adjusted(1, 1, -1, -1), 0, 22, 0, 22));
    border.closeSubpath();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(withAlpha(theme.primary, 45), 3));
    painter.drawPath(border);
    painter.setPen(QPen(withAlpha(theme.primary, 175), 1.2));
    painter.drawPath(border);
}
