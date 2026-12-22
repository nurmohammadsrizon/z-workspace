#pragma once

#include <QString>

// Application-wide arrow and check-mark artwork. Qt Style Sheets remove a widget's
// native arrows as soon as a sub-control is styled, so every control that shows an
// arrow gets its image from here. The PNGs live in resources.qrc (assets/ui, with
// @2x variants for high-DPI screens).
inline QString arrowStyleSheet()
{
    return QStringLiteral(
        "QLineEdit, QComboBox, QAbstractSpinBox { border-radius:6px; }"
        "QToolTip { background:#081426; color:#e8fbff; border:1px solid #286073; padding:5px 8px; }"
        "QScrollBar:vertical { background:#07101e; width:10px; border:0; }"
        "QScrollBar::handle:vertical { background:#245367; min-height:28px; border-radius:5px; }"
        "QScrollBar::handle:vertical:hover { background:#00aebe; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }"
        "QComboBox::down-arrow { image:url(:/ui/arrow-down.png); width:12px; height:12px; }"
        "QComboBox::down-arrow:hover, QComboBox::down-arrow:on { image:url(:/ui/arrow-down-hover.png); }"
        "QComboBox::down-arrow:disabled { image:url(:/ui/arrow-down-disabled.png); }"

        "QAbstractSpinBox::up-arrow { image:url(:/ui/arrow-up.png); width:10px; height:10px; }"
        "QAbstractSpinBox::up-arrow:hover, QAbstractSpinBox::up-arrow:pressed { image:url(:/ui/arrow-up-hover.png); }"
        "QAbstractSpinBox::up-arrow:disabled, QAbstractSpinBox::up-arrow:off { image:url(:/ui/arrow-up-disabled.png); }"
        "QAbstractSpinBox::down-arrow { image:url(:/ui/arrow-down.png); width:10px; height:10px; }"
        "QAbstractSpinBox::down-arrow:hover, QAbstractSpinBox::down-arrow:pressed { image:url(:/ui/arrow-down-hover.png); }"
        "QAbstractSpinBox::down-arrow:disabled, QAbstractSpinBox::down-arrow:off { image:url(:/ui/arrow-down-disabled.png); }"

        "QTreeView::branch:has-children:!has-siblings:closed, QTreeView::branch:closed:has-children:has-siblings"
        " { border-image:none; image:url(:/ui/arrow-right.png); }"
        "QTreeView::branch:open:has-children:!has-siblings, QTreeView::branch:open:has-children:has-siblings"
        " { border-image:none; image:url(:/ui/arrow-down.png); }"

        "QTabBar QToolButton { background:#091426; border:1px solid #112a3e; }"
        "QTabBar QToolButton:hover { background:#13283e; border-color:#00f0ff; }"
        "QTabBar QToolButton::left-arrow { image:url(:/ui/arrow-left.png); width:12px; height:12px; }"
        "QTabBar QToolButton::right-arrow { image:url(:/ui/arrow-right.png); width:12px; height:12px; }"
        "QTabBar QToolButton::left-arrow:hover { image:url(:/ui/arrow-left-hover.png); }"
        "QTabBar QToolButton::right-arrow:hover { image:url(:/ui/arrow-right-hover.png); }"
        "QTabBar QToolButton::left-arrow:disabled { image:url(:/ui/arrow-left-disabled.png); }"
        "QTabBar QToolButton::right-arrow:disabled { image:url(:/ui/arrow-right-disabled.png); }");
}
