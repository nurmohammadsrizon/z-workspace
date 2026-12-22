#pragma once
#include <QColor>
#include <QRegularExpression>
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

// The interface is drawn in a cyan / navy palette. tint() moves those shades to the
// hue of the chosen theme and leaves other colours (errors, warnings) alone.
inline QColor tint(const QColor& c) {
    const int hue = c.hsvHue(), target = Theme::I().primary.hsvHue();
    if (hue < 165 || hue > 235 || target < 0) return c;
    const int moved = (hue - 184 + target + 360) % 360;
    // Blue-violet hues look much darker than cyan, so soften them to keep text readable.
    const int saturation = moved > 225 && moved < 300 ? c.hsvSaturation() * 6 / 10 : c.hsvSaturation();
    return QColor::fromHsv(moved, saturation, c.value(), c.alpha());
}

// Applies tint() to every #rrggbb and rgb()/rgba() colour in a style sheet.
inline QString tintSheet(const QString& sheet) {
    static const QRegularExpression color(QStringLiteral(
        "#[0-9a-fA-F]{6}(?![0-9a-fA-F])|rgba?\\(\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*(\\d+)\\s*(?:,\\s*(\\d+)\\s*)?\\)"));
    QString out;
    qsizetype last = 0;
    auto it = color.globalMatch(sheet);
    while (it.hasNext()) {
        const auto m = it.next();
        const bool hex = m.captured().startsWith(QLatin1Char('#'));
        const QColor in = hex ? QColor(m.captured())
                              : QColor(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt(),
                                       m.captured(4).isEmpty() ? 255 : m.captured(4).toInt());
        const QColor c = tint(in);
        out += sheet.mid(last, m.capturedStart() - last);
        out += hex ? c.name() : QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha());
        last = m.capturedEnd();
    }
    return out + sheet.mid(last);
}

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
