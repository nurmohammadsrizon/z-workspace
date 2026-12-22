#include "Polish.h"
#include "Theme.h"

#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QGraphicsDropShadowEffect>
#include <QLineEdit>
#include <QLinearGradient>
#include <QPainter>
#include <QPointer>
#include <QStackedWidget>
#include <QTimer>
#include <QVariantAnimation>

namespace {

// Style sheets are written in the cyan palette. Keep that original and derive the themed one.
template <typename T>
void retint(T* target) {
    const QString current = target->styleSheet();
    if (current.isEmpty()) return;
    if (current != target->property("themedSheet").toString()) target->setProperty("baseSheet", current);
    const QString themed = tintSheet(target->property("baseSheet").toString());
    target->setProperty("themedSheet", themed);
    if (themed != current) target->setStyleSheet(themed);
}

// A soft drop shadow under input boxes that turns into an accent glow while focused.
void addShadow(QWidget* input) {
    if (input->graphicsEffect() || input->property("shadowed").toBool()) return;
    // The editor inside a combo box or spin box already sits in its parent's frame.
    if (input->parentWidget() && (input->parentWidget()->inherits("QComboBox") || input->parentWidget()->inherits("QAbstractSpinBox"))) return;
    input->setProperty("shadowed", true);
    auto* shadow = new QGraphicsDropShadowEffect(input);
    shadow->setOffset(0, 2);
    shadow->setBlurRadius(10);
    shadow->setColor(QColor(0, 0, 0, 140));
    input->setGraphicsEffect(shadow);
}

void glow(QWidget* input, bool focused) {
    auto* shadow = qobject_cast<QGraphicsDropShadowEffect*>(input->graphicsEffect());
    if (!shadow) return;
    auto* animation = new QVariantAnimation(shadow);
    animation->setDuration(220);
    animation->setStartValue(shadow->blurRadius());
    animation->setEndValue(focused ? 18.0 : 10.0);
    QObject::connect(animation, &QVariantAnimation::valueChanged, shadow,
                     [shadow](const QVariant& v) { shadow->setBlurRadius(v.toReal()); });
    shadow->setColor(focused ? withAlpha(Theme::I().primary, 150) : QColor(0, 0, 0, 140));
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

// Fades a tinted veil and an accent line off the newly shown page. It is painted on
// top, so it also works over the web view without touching the page underneath.
class Veil : public QWidget {
public:
    explicit Veil(QWidget* parent) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        m_animation.setDuration(260);
        m_animation.setStartValue(0.0);
        m_animation.setEndValue(1.0);
        m_animation.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_animation, &QVariantAnimation::valueChanged, this, [this] { update(); });
        connect(&m_animation, &QVariantAnimation::finished, this, &QWidget::hide);
        hide();
    }
    void play() {
        setGeometry(parentWidget()->rect());
        show();
        raise();
        m_animation.stop();
        m_animation.start();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const qreal t = m_animation.currentValue().toReal();
        p.fillRect(rect(), withAlpha(tint(QColor(3, 8, 22)), int(215 * (1 - t))));
        const qreal y = height() * t;
        QLinearGradient line(0, 0, width(), 0);
        line.setColorAt(0, withAlpha(Theme::I().primary, 0));
        line.setColorAt(0.5, withAlpha(Theme::I().primary, int(200 * (1 - t))));
        line.setColorAt(1, withAlpha(Theme::I().secondary, 0));
        p.fillRect(QRectF(0, y, width(), 2), line);
    }

private:
    QVariantAnimation m_animation;
};

class Watcher : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* watched, QEvent* event) override {
        auto* widget = qobject_cast<QWidget*>(watched);
        if (!widget) return false;
        switch (event->type()) {
        case QEvent::Show:
        case QEvent::StyleChange:
            if (qobject_cast<QLineEdit*>(widget) || qobject_cast<QComboBox*>(widget)) addShadow(widget);
            // Changing a style sheet from inside its own event is unsafe, so do it next turn.
            if (!widget->styleSheet().isEmpty())
                QTimer::singleShot(0, widget, [widget] { retint(widget); });
            break;
        case QEvent::FocusIn:
        case QEvent::FocusOut:
            if (qobject_cast<QLineEdit*>(widget) || qobject_cast<QComboBox*>(widget))
                glow(widget, event->type() == QEvent::FocusIn);
            break;
        default:
            break;
        }
        return false;
    }
};

}  // namespace

void Polish::install(QWidget* window) {
    qApp->installEventFilter(new Watcher(window));
    auto apply = [] {
        retint(qApp);
        const QWidgetList widgets = QApplication::allWidgets();
        for (QWidget* widget : widgets) {
            retint(widget);
            widget->update();
        }
    };
    QObject::connect(&Theme::I(), &Theme::changed, window, apply);
    apply();

    // Every stacked page, including the pages inside tab widgets, gets the same transition.
    const auto stacks = window->findChildren<QStackedWidget*>();
    for (QStackedWidget* stack : stacks) {
        auto* veil = new Veil(stack->parentWidget());
        QObject::connect(stack, &QStackedWidget::currentChanged, veil, [stack, veil](int) {
            if (!stack->isVisible()) return;
            veil->play();
            veil->setGeometry(stack->geometry());
        });
    }
}
