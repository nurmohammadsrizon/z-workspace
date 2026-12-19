#pragma once
#include <QOpenGLWidget>
#include <QPixmap>
#include <QTimer>
#include <QVector>

// GPU-backed animated backdrop: gradient, synthwave grid, digital rain and neon border.
class MatrixRain : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit MatrixRain(QWidget* parent = nullptr);
    void setIntensity(int pct);  // 0..100 — share of columns raining
    int intensity() const { return m_intensity; }
    void burst();                // brief speed-up (used by glitch effects)
    void setFrameInterval(int ms);   // lower frame rate = less CPU
    void setQuietRect(const QRect& r) { m_quiet = r; }  // area hidden behind opaque panels: never repainted

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;

private:
    struct Col { float head; float speed; int len; quint32 seed; bool active; };
    void tick();
    void rebuild();
    void respawn(Col& c, bool initial);

    QVector<Col> m_cols;
    QVector<QChar> m_glyphs;
    QTimer m_timer;
    QFont m_font;
    int m_cw = 15, m_ch = 18;
    int m_intensity = 55;
    int m_frame = 0;
    float m_boost = 1.f;
    int m_interval = 66;
    QRect m_quiet;
};

// GPU-backed transparent post effect: scanlines, vignette, rolling bar and glitches.
class CrtOverlay : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit CrtOverlay(QWidget* parent);
    void setCrtEnabled(bool on);
    bool crtEnabled() const { return m_on; }
    void triggerGlitch(int ms = 600);
    void setFrameInterval(int ms) { m_timer.setInterval(qMax(16, ms)); }

signals:
    void crtChanged(bool on);

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;

private:
    struct Bar { int y, h, x, w, life; bool alt; };
    void tick();
    void rebuild();

    QTimer m_timer;
    QPixmap m_scan, m_vig;
    QVector<Bar> m_bars;
    float m_sweep = 0;
    float m_lastSweep = 0;
    bool m_fullDirty = true;
    int m_flicker = 0;
    int m_glitchLeft = 0;
    int m_flash = 0;
    bool m_on = true;
};
