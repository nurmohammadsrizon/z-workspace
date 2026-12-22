#pragma once
#include <QFrame>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

class QSizeGrip;

// Chamfered, glowing button with hover animation.
class NeonButton : public QPushButton {
    Q_OBJECT
    Q_PROPERTY(qreal glow READ glow WRITE setGlow)
    Q_PROPERTY(qreal ripple READ ripple WRITE setRipple)
public:
    explicit NeonButton(const QString& text, QWidget* parent = nullptr, bool danger = false);
    qreal glow() const { return m_glow; }
    void setGlow(qreal g) { m_glow = g; update(); }
    qreal ripple() const { return m_ripple; }
    void setRipple(qreal r) { m_ripple = r; update(); }
    QSize sizeHint() const override;

protected:
    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent*) override;

private:
    static constexpr int kIconSize = 14;
    static constexpr int kIconGap = 8;
    void animateSelection(bool selected);
    qreal m_glow = 0;
    qreal m_ripple = 1;
    QPointF m_pressPoint;
    bool m_danger;
    QPropertyAnimation* m_anim;
};

// Static panel with a chamfered border, header strip, and corner brackets.
class HudPanel : public QFrame {
    Q_OBJECT
public:
    explicit HudPanel(const QString& title, QWidget* parent = nullptr);
    QVBoxLayout* body() const { return m_body; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString m_title;
    QVBoxLayout* m_body;
};

// Custom frameless-window title bar with a static logo.
class TitleBar : public QWidget {
    Q_OBJECT
public:
    explicit TitleBar(QWidget* parent = nullptr);

signals:
    void minimizeClicked();
    void maximizeClicked();
    void closeClicked();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
};

class StatusStrip : public QWidget {
    Q_OBJECT
public:
    explicit StatusStrip(QWidget* parent = nullptr);
    void setCwd(const QString& cwd) { m_cwd = cwd; update(); }

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;

private:
    QString m_cwd;
    QTimer m_clockTimer;
    QSizeGrip* m_grip;
};
