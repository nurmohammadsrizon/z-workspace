#include "Fx.h"
#include "Theme.h"

#include <QLinearGradient>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QRegion>
#include <algorithm>
#include <cmath>

// ───────────────────────────── MatrixRain ─────────────────────────────

MatrixRain::MatrixRain(QWidget* parent) : QOpenGLWidget(parent) {
    // The widget receives partial updates around the opaque foreground panels.
    setUpdateBehavior(QOpenGLWidget::PartialUpdate);
    m_font = QFont("Cascadia Mono");
    m_font.setStyleHint(QFont::Monospace, QFont::PreferAntialias);
    m_font.setPixelSize(15);
    for (ushort c = 0xFF66; c <= 0xFF9D; ++c) m_glyphs.push_back(QChar(c));
    for (QChar c : QString("0123456789ABCDEF<>/\\|=+*:.")) m_glyphs.push_back(c);

    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
    m_timer.start(m_interval);
    connect(&Theme::I(), &Theme::changed, this, [this] { update(); });
}

void MatrixRain::setIntensity(int pct) {
    m_intensity = qBound(0, pct, 100);
    for (auto& c : m_cols) c.active = QRandomGenerator::global()->bounded(100) < m_intensity;
}

void MatrixRain::burst() { m_boost = 4.f; }

void MatrixRain::setFrameInterval(int ms) {
    m_interval = qMax(16, ms);
    m_timer.setInterval(m_interval);
}

void MatrixRain::respawn(Col& c, bool initial) {
    auto* r = QRandomGenerator::global();
    c.len = 8 + r->bounded(24);
    c.speed = 80.f + float(r->bounded(260));
    c.seed = r->generate();
    c.active = r->bounded(100) < m_intensity;
    c.head = initial ? -float(r->bounded(qMax(1, height() + 400)))
                     : -float(r->bounded(300)) - c.len * m_ch;
}

void MatrixRain::rebuild() {
    const int n = width() / m_cw + 1;
    m_cols.resize(n);
    for (auto& c : m_cols) respawn(c, true);
}

void MatrixRain::resizeEvent(QResizeEvent* event) {
    QOpenGLWidget::resizeEvent(event);
    rebuild();
}

void MatrixRain::tick() {
    ++m_frame;
    if (m_boost > 1.f) m_boost = qMax(1.f, m_boost - 0.12f);
    const float dt = m_interval / 1000.f;  // same fall speed at any frame rate
    for (auto& c : m_cols) {
        c.head += c.speed * dt * m_boost;
        if (c.head - c.len * m_ch > height()) respawn(c, false);
    }
    // Skip the area covered by the console panel: repainting it forced the terminal to redraw every frame.
    if (m_quiet.isValid()) update(QRegion(rect()).subtracted(QRegion(m_quiet.adjusted(6, 6, -6, -6))));
    else update();
}

void MatrixRain::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const Theme& th = Theme::I();
    const int w = width(), h = height();

    QLinearGradient bg(0, 0, 0, h);
    bg.setColorAt(0, QColor(3, 4, 12));
    bg.setColorAt(0.65, QColor(8, 5, 22));
    bg.setColorAt(1, QColor(16, 4, 30));
    p.fillRect(rect(), bg);

    // Synthwave grid floor
    const int hz = int(h * 0.66);
    QLinearGradient glow(0, hz - 60, 0, hz + 60);
    glow.setColorAt(0, withAlpha(th.secondary, 0));
    glow.setColorAt(0.5, withAlpha(th.secondary, 40));
    glow.setColorAt(1, withAlpha(th.secondary, 0));
    p.fillRect(0, hz - 60, w, 120, glow);
    for (int i = -24; i <= 24; ++i) {
        p.setPen(withAlpha(th.secondary, 24));
        p.drawLine(QPointF(w / 2.0 + i * w / 120.0, hz), QPointF(w / 2.0 + i * w / 10.0, h));
    }
    const float ph = std::fmod(m_frame * 0.012f, 1.f);
    for (int k = 0; k < 12; ++k) {
        const float t = (k + ph) / 12.f;
        const float y = hz + (h - hz) * t * t;
        p.setPen(withAlpha(th.secondary, int(10 + 40 * t)));
        p.drawLine(0, int(y), w, int(y));
    }

    // Digital rain
    p.setFont(m_font);
    for (int ci = 0; ci < m_cols.size(); ++ci) {
        const Col& c = m_cols[ci];
        if (!c.active) continue;
        const int x = ci * m_cw;
        const int headRow = int(c.head / m_ch);
        for (int i = 0; i < c.len; ++i) {
            const int row = headRow - i;
            const int y = row * m_ch;
            if (y < -m_ch || y > h) continue;
            const float f = 1.f - float(i) / c.len;
            const QColor stream = (c.seed % 7u == 0u) ? th.secondary
                               : (c.seed % 5u == 0u) ? th.accent : th.primary;
            QColor col = (i == 0) ? QColor(235, 255, 255) : stream;
            col.setAlpha(i == 0 ? 190 : int(120 * f * f));
            const quint32 hsh = c.seed * 2654435761u + quint32(row) * 40503u +
                                (((row + ci) % 4 == 0) ? quint32(m_frame / 5) * 97u : 0u);
            p.setPen(col);
            p.drawText(QRect(x, y, m_cw, m_ch), Qt::AlignCenter, QString(m_glyphs[hsh % m_glyphs.size()]));
        }
    }

    // Window border
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    path.addPolygon(chamferPoly(QRectF(rect()).adjusted(1, 1, -1, -1), 0, 22, 0, 22));
    path.closeSubpath();
    for (int i = 3; i >= 1; --i) {
        p.setPen(QPen(withAlpha(th.primary, 26), i * 2.5));
        p.drawPath(path);
    }
    p.setPen(QPen(withAlpha(th.primary, 210), 1.6));
    p.drawPath(path);
}
