#include "Widgets.h"
#include "Theme.h"

#include <QDateTime>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSizeGrip>
#include <QWindow>
#include <cmath>

static const QString kInterface = "Bahnschrift";

static QFont monoFont(int pt, bool bold = false, qreal spacing = 0) {
    QFont f(kInterface);
    f.setStyleHint(QFont::SansSerif, QFont::PreferAntialias);
    f.setStretch(QFont::SemiCondensed);
    f.setPointSize(pt);
    f.setBold(bold);
    if (spacing > 0) f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    return f;
}

// ───────────────────────────── NeonButton ─────────────────────────────

NeonButton::NeonButton(const QString& text, QWidget* parent, bool danger)
    : QPushButton(text, parent), m_danger(danger) {
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setFont(monoFont(8, true, 1.0));
    m_anim = new QPropertyAnimation(this, "glow", this);
    m_anim->setDuration(180);
    connect(this, &QPushButton::toggled, this, [this](bool selected) { animateSelection(selected); });
    connect(&Theme::I(), &Theme::changed, this, [this] { update(); });
}

void NeonButton::animateSelection(bool selected) {
    m_anim->stop();
    m_anim->setEasingCurve(QEasingCurve::InOutSine);
    if (selected) {
        m_anim->setDuration(150);
        m_anim->setLoopCount(1);
        m_anim->setStartValue(m_glow);
        m_anim->setEndValue(0.72);
    } else {
        m_anim->setDuration(180);
        m_anim->setLoopCount(1);
        m_anim->setStartValue(m_glow);
        m_anim->setKeyValueAt(0.5, m_glow);
        m_anim->setEndValue(underMouse() ? 0.85 : 0.0);
    }
    m_anim->start();
}

QSize NeonButton::sizeHint() const {
    int width = QFontMetrics(font()).horizontalAdvance(text()) + 30;
    // Leave room for an icon (arrows, reset glyph) set with setIcon().
    if (!icon().isNull()) width += kIconSize + (text().isEmpty() ? 0 : kIconGap);
    return QSize(width, 28);
}

bool NeonButton::event(QEvent* e) {
    if (e->type() == QEvent::MouseButtonPress) {
        m_pressPoint = static_cast<QMouseEvent*>(e)->position();
        auto* ripple = new QPropertyAnimation(this, "ripple", this);
        ripple->setDuration(420);
        ripple->setStartValue(0.0);
        ripple->setEndValue(1.0);
        ripple->setEasingCurve(QEasingCurve::OutCubic);
        ripple->start(QAbstractAnimation::DeleteWhenStopped);
    }
    if (e->type() == QEvent::Enter) {
        m_anim->stop();
        m_anim->setLoopCount(1);
        m_anim->setDuration(180);
        m_anim->setStartValue(m_glow);
        m_anim->setKeyValueAt(0.5, 0.9);
        m_anim->setEndValue(1.0);
        m_anim->start();
    } else if (e->type() == QEvent::Leave) {
        animateSelection(isCheckable() && isChecked());
    }
    return QPushButton::event(e);
}

void NeonButton::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Theme& th = Theme::I();
    const QColor base = m_danger ? th.secondary : (isChecked() ? th.accent : th.primary);
    const qreal glow = isChecked() ? qMax<qreal>(0.45, m_glow) : m_glow;

    QPainterPath path;
    path.addPolygon(chamferPoly(QRectF(rect()).adjusted(1, 1, -1, -1), 7, 0, 7, 0));
    path.closeSubpath();

    QLinearGradient fill(0, 0, width(), height());
    fill.setColorAt(0, withAlpha(base, isDown() ? 170 : int(34 + 115 * glow)));
    fill.setColorAt(1, withAlpha(m_danger ? base : th.secondary, isDown() ? 150 : int(18 + 85 * glow)));
    p.fillPath(path, fill);
    p.save();
    p.setClipPath(path);
    if (glow > 0.01 && glow < 0.99) {  // a band of light crosses the button as it lights up
        const qreal x = -30 + (width() + 60) * glow;
        QLinearGradient sheen(x - 24, 0, x + 24, 0);
        sheen.setColorAt(0, QColor(255, 255, 255, 0));
        sheen.setColorAt(0.5, QColor(255, 255, 255, 55));
        sheen.setColorAt(1, QColor(255, 255, 255, 0));
        p.fillRect(rect(), sheen);
    }
    if (m_ripple < 1) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, int(90 * (1 - m_ripple))));
        p.drawEllipse(m_pressPoint, width() * m_ripple, width() * m_ripple);
    }
    p.restore();
    for (int i = 3; i >= 1; --i) {
        p.setPen(QPen(withAlpha(base, int(glow * 30)), i * 2.0));
        p.drawPath(path);
    }
    p.setPen(QPen(m_glow > 0.5 ? base.lighter(130) : base, 1.2));
    p.drawPath(path);

    p.setFont(font());
    p.setPen(glow > 0.5 ? QColor(255, 255, 255) : QColor(215, 245, 255));
    if (icon().isNull()) {
        p.drawText(rect(), Qt::AlignCenter, text());
        return;
    }
    // Icon + label, centred together. The hover glow switches to the icon's Active image.
    const int textWidth = QFontMetrics(font()).horizontalAdvance(text());
    const int gap = text().isEmpty() ? 0 : kIconGap;
    const int total = kIconSize + gap + textWidth;
    const int left = (width() - total) / 2;
    const QIcon::Mode mode = !isEnabled() ? QIcon::Disabled : (glow > 0.5 ? QIcon::Active : QIcon::Normal);
    const QPixmap pixmap = icon().pixmap(QSize(kIconSize, kIconSize), devicePixelRatioF(), mode);
    p.drawPixmap(QRect(left, (height() - kIconSize) / 2, kIconSize, kIconSize), pixmap);
    if (!text().isEmpty())
        p.drawText(QRect(left + kIconSize + gap, 0, textWidth + 2, height()), Qt::AlignVCenter | Qt::AlignLeft, text());
}

// ───────────────────────────── HudPanel ─────────────────────────────

HudPanel::HudPanel(const QString& title, QWidget* parent) : QFrame(parent), m_title(title) {
    m_body = new QVBoxLayout(this);
    m_body->setContentsMargins(12, 34, 12, 12);
    m_body->setSpacing(6);
    connect(&Theme::I(), &Theme::changed, this, [this] { update(); });
}

void HudPanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Theme& th = Theme::I();
    // The panel is inset slightly to leave room for its soft shadow.
    const QRectF r = QRectF(rect()).adjusted(1, 1, -4, -4);

    QPainterPath path;
    path.addPolygon(chamferPoly(r, 16, 0, 16, 0));
    path.closeSubpath();
    for (int i = 4; i >= 1; --i) p.fillPath(path.translated(i * 0.8, i * 0.9), QColor(0, 0, 0, 28));

    QLinearGradient bg(0, 0, 0, height());
    bg.setColorAt(0, tint(QColor(12, 16, 38, 195)));
    bg.setColorAt(1, tint(QColor(6, 6, 20, 205)));
    p.fillPath(path, bg);

    for (int i = 3; i >= 1; --i) {
        p.setPen(QPen(withAlpha(th.primary, 20), i * 2.2));
        p.drawPath(path);
    }
    p.setPen(QPen(withAlpha(th.primary, 150), 1.2));
    p.drawPath(path);

    // Header: title, separator, and static status pips.
    p.setFont(monoFont(8, true, 2.0));
    p.setPen(th.primary);
    p.drawText(QPointF(18, 21), QString::fromUtf8("▍") + m_title.toUpper());
    p.setPen(withAlpha(th.primary, 55));
    p.drawLine(QPointF(14, 28), QPointF(width() - 14, 28));
    for (int i = 0; i < 3; ++i) {
        const QColor pip = i == 0 ? th.secondary : (i == 1 ? th.primary : th.accent);
        p.fillRect(QRectF(width() - 18 - i * 11, 14, 7, 7), withAlpha(pip, 145));
    }

    // Stationary highlight along the top edge.
    QLinearGradient sweep(18, 0, width(), 0);
    sweep.setColorAt(0, withAlpha(th.primary, 0));
    sweep.setColorAt(0.34, withAlpha(th.primary, 150));
    sweep.setColorAt(0.5, QColor(255, 255, 255, 235));
    sweep.setColorAt(0.66, withAlpha(th.secondary, 160));
    sweep.setColorAt(1, withAlpha(th.primary, 0));
    p.setPen(QPen(QBrush(sweep), 2.2));
    p.drawLine(QPointF(18, 1.5), QPointF(width() - 1, 1.5));

    // Corner brackets (the two un-chamfered corners)
    p.setPen(QPen(th.accent, 2));
    p.drawLine(QPointF(width() - 2, 2), QPointF(width() - 16, 2));
    p.drawLine(QPointF(width() - 2, 2), QPointF(width() - 2, 16));
    p.drawLine(QPointF(2, height() - 2), QPointF(16, height() - 2));
    p.drawLine(QPointF(2, height() - 2), QPointF(2, height() - 16));
}

// ───────────────────────────── TitleBar ─────────────────────────────

TitleBar::TitleBar(QWidget* parent) : QWidget(parent) {
    setFixedHeight(46);
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 14, 0);
    lay->setSpacing(6);
    lay->addStretch();
    auto* bMin = new NeonButton(QString::fromUtf8("—"));
    auto* bMax = new NeonButton(QString::fromUtf8("▢"));
    auto* bClose = new NeonButton(QString::fromUtf8("✕"), nullptr, true);
    for (auto* b : {bMin, bMax, bClose}) { b->setFixedSize(38, 26); lay->addWidget(b); }
    connect(bMin, &QPushButton::clicked, this, &TitleBar::minimizeClicked);
    connect(bMax, &QPushButton::clicked, this, &TitleBar::maximizeClicked);
    connect(bClose, &QPushButton::clicked, this, &TitleBar::closeClicked);

    connect(&Theme::I(), &Theme::changed, this, [this] { update(); });
}

void TitleBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Theme& th = Theme::I();
    QPainterPath path;
    path.addPolygon(chamferPoly(QRectF(rect()).adjusted(1, 1, -1, -1), 0, 18, 0, 18));
    path.closeSubpath();
    QLinearGradient g(0, 0, width(), 0);
    g.setColorAt(0, withAlpha(th.primary, 46));
    g.setColorAt(0.6, QColor(8, 10, 26, 205));
    g.setColorAt(1, withAlpha(th.secondary, 46));
    p.fillPath(path, g);
    p.setPen(QPen(withAlpha(th.primary, 200), 1.4));
    p.drawPath(path);

    // Static hex logo.
    p.save();
    p.translate(32, height() / 2.0);
    for (int layer = 0; layer < 2; ++layer) {
        QPolygonF hex;
        const qreal rad = layer == 0 ? 12 : 6;
        for (int i = 0; i < 6; ++i)
            hex << QPointF(rad * std::cos(i * 1.0472), rad * std::sin(i * 1.0472));
        p.setPen(QPen(layer == 0 ? th.accent : th.secondary, 1.7));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(hex);
    }
    p.restore();

    // Title
    QFont f = monoFont(15, true, 1.4);
    p.setFont(f);
    const QFontMetrics fm(f);
    const QPointF tp(60, height() / 2.0 + 6);
    const QString a = "Z ", b = "", c = "Code";
    auto drawTitle = [&](QPointF pos, const QColor& ca, const QColor& cb, const QColor& cc) {
        p.setPen(ca); p.drawText(pos, a);
        pos.rx() += fm.horizontalAdvance(a);
        p.setPen(cb); p.drawText(pos, b);
        pos.rx() += fm.horizontalAdvance(b);
        p.setPen(cc); p.drawText(pos, c);
    };
    drawTitle(tp, QColor(235, 255, 255), th.secondary, th.primary);

    // Subtitle with a little signal meter
    const qreal sx = tp.x() + fm.horizontalAdvance(a + b + c) + 26;
    if (sx + 330 < width() - 150) {
        p.setFont(monoFont(8, false, 0.8));
        p.setPen(withAlpha(th.primary, 150));
        p.drawText(QPointF(sx, height() / 2.0 + 4), "KERNEL LINK ESTABLISHED  //  ENCRYPTED  //  2077");
        for (int i = 0; i < 5; ++i) {
            const qreal lvl = 0.45 + 0.1 * i;
            p.fillRect(QRectF(sx + 330 + i * 7, height() / 2.0 + 6 - 14 * lvl, 4, 14 * lvl), withAlpha(th.accent, 200));
        }
    }
}

void TitleBar::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && window()->windowHandle()) window()->windowHandle()->startSystemMove();
}

void TitleBar::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) emit maximizeClicked();
}

// ───────────────────────────── StatusStrip ─────────────────────────────

StatusStrip::StatusStrip(QWidget* parent) : QWidget(parent) {
    setFixedHeight(28);
    m_grip = new QSizeGrip(this);
    m_grip->setFixedSize(16, 16);
    m_clockTimer.setInterval(1000);
    connect(&m_clockTimer, &QTimer::timeout, this, [this] { update(); });
    m_clockTimer.start();
}

void StatusStrip::resizeEvent(QResizeEvent*) {
    m_grip->move(width() - m_grip->width() - 2, height() - m_grip->height() - 2);
}

void StatusStrip::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Theme& th = Theme::I();

    QPainterPath path;
    path.addPolygon(chamferPoly(QRectF(rect()).adjusted(1, 1, -1, -1), 12, 0, 12, 0));
    path.closeSubpath();
    p.fillPath(path, QColor(6, 8, 22, 205));
    p.setPen(QPen(withAlpha(th.primary, 120), 1));
    p.drawPath(path);

    p.setFont(monoFont(8, false, 1));
    const int base = height() / 2 + 4;
    p.setBrush(withAlpha(QColor(5, 255, 161), 210));
    p.setPen(Qt::NoPen);
    p.drawEllipse(QPointF(22, height() / 2.0), 3.5, 3.5);

    p.setPen(th.primary);
    p.drawText(QPointF(34, base), "LINK STABLE");
    p.setPen(withAlpha(th.primary, 150));
    p.drawText(QPointF(130, base), QString("ANIM:LOW  THEME:%1").arg(th.name.toUpper()));

    p.setPen(th.accent);
    const QString cwd = QString::fromUtf8("⌂ ") + m_cwd;
    p.drawText(QRectF(0, 0, width(), height()), Qt::AlignHCenter | Qt::AlignVCenter, cwd);

    p.setPen(th.secondary);
    p.drawText(QRectF(0, 0, width() - 28, height()), Qt::AlignRight | Qt::AlignVCenter,
               QDateTime::currentDateTime().toString("ddd dd MMM yyyy  HH:mm:ss").toUpper());
}
