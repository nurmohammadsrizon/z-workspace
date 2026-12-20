#pragma once
#include <QColor>
#include <QObject>
#include <QPolygonF>
#include <QRectF>
#include <QStringList>

// Global neon palette. Widgets read colors at paint time and repaint on changed().
class Theme : public QObject {
    Q_OBJECT
public:
    static Theme& I() { static Theme t; return t; }

    QColor primary{0x00, 0xf0, 0xff};
    QColor secondary{0xff, 0x2a, 0x6d};
    QColor accent{0xf9, 0xf8, 0x71};
    QString name{"cyan"};

    static QStringList names() { return {"cyan", "magenta", "green", "amber", "violet"}; }

    bool set(const QString& n) {
        if (n == "cyan")         { primary = QColor("#00f0ff"); secondary = QColor("#ff2a6d"); accent = QColor("#f9f871"); }
        else if (n == "magenta") { primary = QColor("#ff2bd6"); secondary = QColor("#00f0ff"); accent = QColor("#f9f871"); }
        else if (n == "green")   { primary = QColor("#39ff14"); secondary = QColor("#ff2a6d"); accent = QColor("#00f0ff"); }
        else if (n == "amber")   { primary = QColor("#ffb000"); secondary = QColor("#ff3b30"); accent = QColor("#00f0ff"); }
        else if (n == "violet")  { primary = QColor("#b388ff"); secondary = QColor("#00f0ff"); accent = QColor("#ff2a6d"); }
        else return false;
        name = n;
        emit changed();
        return true;
    }

    bool setPrimary(const QColor& color) {
        if (!color.isValid()) return false;
        primary = color;
        name = QStringLiteral("custom");
        emit changed();
        return true;
    }

signals:
    void changed();

private:
    Theme() = default;
};

inline QColor withAlpha(QColor c, int a) { c.setAlpha(a); return c; }

// Rectangle with individually cut corners (tl, tr, br, bl sizes) — the cyberpunk "chamfer".
inline QPolygonF chamferPoly(const QRectF& r, qreal tl, qreal tr, qreal br, qreal bl) {
    QPolygonF p;
    p << QPointF(r.left() + tl, r.top())
      << QPointF(r.right() - tr, r.top())
      << QPointF(r.right(), r.top() + tr)
      << QPointF(r.right(), r.bottom() - br)
      << QPointF(r.right() - br, r.bottom())
      << QPointF(r.left() + bl, r.bottom())
      << QPointF(r.left(), r.bottom() - bl)
      << QPointF(r.left(), r.top() + tl);
    return p;
}
