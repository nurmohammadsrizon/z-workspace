#include "MainWindow.h"

#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QIcon>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("Z Workspace");
    QApplication::setApplicationVersion("2.079");
    QApplication::setOrganizationName("Z Workspace");
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/zworkspace.png")));

    QFont font("Bahnschrift");
    font.setStyleHint(QFont::SansSerif, QFont::PreferAntialias);
    font.setPointSize(10);
    app.setFont(font);

    MainWindow window;
    window.showMaximized();
    return app.exec();
}
