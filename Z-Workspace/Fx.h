#pragma once
#include <QOpenGLWidget>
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
