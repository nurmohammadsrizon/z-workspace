#include "Fx.h"
#include "Theme.h"

#include <QImage>
#include <QLinearGradient>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QRandomGenerator>
#include <QRegion>
#include <QSurfaceFormat>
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

// ───────────────────────────── CrtOverlay ─────────────────────────────

CrtOverlay::CrtOverlay(QWidget* parent) : QOpenGLWidget(parent) {
    QSurfaceFormat glFormat = format();
    glFormat.setAlphaBufferSize(8);
    setFormat(glFormat);
    // This layer is intentionally the topmost transparent overlay in MainWindow.
    setAttribute(Qt::WA_AlwaysStackOnTop);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setUpdateBehavior(QOpenGLWidget::PartialUpdate);
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
    m_timer.start(50);
    rebuild();
}

void CrtOverlay::setCrtEnabled(bool on) {
    if (m_on == on) return;
    m_on = on;
    if (on) m_timer.start();
    else m_timer.stop();
    emit crtChanged(on);
    update();
}

void CrtOverlay::triggerGlitch(int ms) {
    m_fullDirty = true;
    m_glitchLeft = ms;
    m_flash = 90;
}

void CrtOverlay::resizeEvent(QResizeEvent* event) {
    QOpenGLWidget::resizeEvent(event);
    rebuild();
    m_fullDirty = true;
}

void CrtOverlay::rebuild() {
    QImage scan(1, 3, QImage::Format_ARGB32_Premultiplied);
    scan.fill(Qt::transparent);
    scan.setPixelColor(0, 2, QColor(0, 0, 0, 70));
    m_scan = QPixmap::fromImage(scan);

    if (width() < 2 || height() < 2) return;
    QImage vig(size(), QImage::Format_ARGB32_Premultiplied);
    vig.fill(Qt::transparent);
    QPainter p(&vig);
    QRadialGradient g(QPointF(width() / 2.0, height() / 2.0), qMax(width(), height()) * 0.72);
    g.setColorAt(0, QColor(0, 0, 0, 0));
    g.setColorAt(0.62, QColor(0, 0, 0, 0));
    g.setColorAt(1, QColor(0, 0, 0, 175));
    p.fillRect(vig.rect(), g);
    m_vig = QPixmap::fromImage(vig);
}

void CrtOverlay::tick() {
    if (!m_on) return;
    auto* r = QRandomGenerator::global();

    m_sweep += 5.f;
    if (m_sweep > height() + 160) m_sweep = -160;

    m_flicker = (r->bounded(100) < 3) ? 4 + r->bounded(12) : 0;
    if (m_flash > 0) m_flash = qMax(0, m_flash - 12);

    if (m_glitchLeft > 0) {
        m_glitchLeft -= 33;
        const int n = 1 + r->bounded(3);
        for (int i = 0; i < n; ++i)
            m_bars.push_back({r->bounded(qMax(1, height())), 2 + r->bounded(26), r->bounded(qMax(1, width() / 2)),
                              width() / 4 + r->bounded(qMax(1, width() / 2)), 3, r->bounded(2) == 0});
    } else if (r->bounded(1000) < 4) {
        m_bars.push_back({r->bounded(qMax(1, height())), 2 + r->bounded(8), 0, width(), 3, r->bounded(2) == 0});
    }
    QRegion dirty;
    for (const auto& b : m_bars) dirty += QRect(b.x, b.y, b.w, b.h + 2);  // bars that are about to vanish
    for (auto& b : m_bars) --b.life;
    m_bars.erase(std::remove_if(m_bars.begin(), m_bars.end(), [](const Bar& b) { return b.life <= 0; }), m_bars.end());

    // Only repaint what changed (the rolling bar + glitch bars). A full-window repaint 30x a second
    // made every widget underneath, including the terminal text, redraw constantly.
    const bool full = m_fullDirty || m_flicker > 0 || m_flash > 0 || m_glitchLeft > 0;
    m_fullDirty = m_flicker > 0 || m_flash > 0 || m_glitchLeft > 0;  // one more full frame to clear them
    if (full) { update(); }
    else {
        dirty += QRect(0, int(m_lastSweep) - 2, width(), 164);
        dirty += QRect(0, int(m_sweep) - 2, width(), 164);
        update(dirty);
    }
    m_lastSweep = m_sweep;
}

void CrtOverlay::paintEvent(QPaintEvent* event) {
    QPainter p(this);
    // Preserve alpha so the panels and editor beneath this overlay remain visible.
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(event->rect(), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    if (!m_on) return;
    const Theme& th = Theme::I();

    p.drawTiledPixmap(rect(), m_scan);

    // Rolling light bar
    QLinearGradient g(0, m_sweep, 0, m_sweep + 160);
    g.setColorAt(0, withAlpha(th.primary, 0));
    g.setColorAt(0.5, withAlpha(th.primary, 16));
    g.setColorAt(1, withAlpha(th.primary, 0));
    p.fillRect(QRectF(0, m_sweep, width(), 160), g);

    if (!m_vig.isNull()) p.drawPixmap(0, 0, m_vig);

    // Chromatic fringe on the edges
    QLinearGradient l(0, 0, 60, 0);
    l.setColorAt(0, withAlpha(th.secondary, 26));
    l.setColorAt(1, withAlpha(th.secondary, 0));
    p.fillRect(0, 0, 60, height(), l);
    QLinearGradient rr(width() - 60, 0, width(), 0);
    rr.setColorAt(0, withAlpha(th.primary, 0));
    rr.setColorAt(1, withAlpha(th.primary, 26));
    p.fillRect(width() - 60, 0, 60, height(), rr);

    if (m_flicker > 0) p.fillRect(rect(), QColor(255, 255, 255, m_flicker));
    if (m_flash > 0) p.fillRect(rect(), QColor(255, 255, 255, m_flash));

    for (const Bar& b : m_bars) {
        p.fillRect(b.x, b.y, b.w, b.h, withAlpha(b.alt ? th.secondary : th.primary, 70));
        p.fillRect(b.x + 6, b.y + b.h / 2, b.w / 2, qMax(1, b.h / 4), QColor(255, 255, 255, 60));
    }
    if (m_glitchLeft > 0) {
        auto* r = QRandomGenerator::global();
        for (int i = 0; i < 30; ++i)
            p.fillRect(r->bounded(qMax(1, width())), r->bounded(qMax(1, height())), 2 + r->bounded(14), 2,
                       QColor(255, 255, 255, 110));
    }
}
