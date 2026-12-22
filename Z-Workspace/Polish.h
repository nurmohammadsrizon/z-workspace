#pragma once

class QWidget;

// Window-wide look and feel: theme-coloured style sheets, input shadows and page transitions.
namespace Polish {
// Call once after the main window has built its widgets.
void install(QWidget* window);
}
