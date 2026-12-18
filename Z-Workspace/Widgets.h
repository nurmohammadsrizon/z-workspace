#pragma once
#include <QFrame>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QTimer>
#include <QVariantAnimation>
#include <QVBoxLayout>

class QSizeGrip;

// Chamfered, glowing button with hover animation.
class NeonButton : public QPushButton {
    Q_OBJECT
    Q_PROPERTY(qreal glow READ glow WRITE setGlow)
public:
    explicit NeonButton(const QString& text, QWidget* parent = nullptr, bool danger = false);
    qreal glow() const { return m_glow; }
    void setGlow(qreal g) { m_glow = g; update(); }
    QSize sizeHint() const override;

protected:
    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent*) override;

private:
    void animateSelection(bool selected);
    qreal m_glow = 0;
    bool m_danger;
    QPropertyAnimation* m_anim;
};

// Panel with chamfered border, header strip, corner brackets and a light sweep running along the top edge.
class HudPanel : public QFrame {
    Q_OBJECT
public:
    explicit HudPanel(const QString& title, QWidget* parent = nullptr);
    QVBoxLayout* body() const { return m_body; }

protected:
    void paintEvent(QPaintEvent*) override;
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;

private:
    QString m_title;
    QVBoxLayout* m_body;
    QVariantAnimation* m_anim;
    qreal m_phase = 0;
    qreal m_offset = 0;
};

// Custom frameless-window title bar with a glitching logo.
class TitleBar : public QWidget {
    Q_OBJECT
public:
    explicit TitleBar(QWidget* parent = nullptr);
    void glitch(int ms = 350);

signals:
    void minimizeClicked();
    void maximizeClicked();
    void closeClicked();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;

private:
    QTimer m_timer;
    int m_glitchLeft = 0;
    qreal m_t = 0;
};

class StatusStrip : public QWidget {
    Q_OBJECT
public:
    explicit StatusStrip(QWidget* parent = nullptr);
    void setCwd(const QString& cwd) { m_cwd = cwd; update(); }
    void setCrt(bool on) { m_crt = on; update(); }

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;

private:
    QString m_cwd;
    bool m_crt = true;
    QTimer m_timer;
    QSizeGrip* m_grip;
    qreal m_t = 0;
};
