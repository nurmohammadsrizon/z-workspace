#pragma once

#include <QWidget>

// Static cyberpunk backdrop. Keeping it static avoids a full-window repaint loop.
class DashboardBackdrop : public QWidget {
    Q_OBJECT
public:
    explicit DashboardBackdrop(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent*) override;
};
