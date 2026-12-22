#include "MainWindow.h"
#include "UiStyle.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFont>
#include <QFontDatabase>
#include <QIcon>
#include <QSettings>

int main(int argc, char *argv[])
{
    // Qt WebEngine (Web Link) and the OpenGL monitors share GL resources; this must be set before QApplication exists.
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    // Web Link: music and video must keep playing while another tool is on screen,
    // so Chromium must not throttle or pause pages it considers to be in the background.
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS", qgetenv("QTWEBENGINE_CHROMIUM_FLAGS") +
            " --disable-background-timer-throttling --disable-renderer-backgrounding"
            " --disable-backgrounding-occluded-windows --autoplay-policy=no-user-gesture-required");
    QApplication app(argc, argv);
    QApplication::setApplicationName("Z Code");
    QApplication::setApplicationVersion("2.079");
    QApplication::setOrganizationName("Nur Mohammad Srizon");

    // Keep settings from existing Z Workspace installations after the rename.
    QSettings previousSettings("Z Workspace", "Z Workspace");
    QSettings currentSettings("Nur Mohammad Srizon", "Z Code");
    if (currentSettings.allKeys().isEmpty()) {
        for (const QString &key : previousSettings.allKeys())
            currentSettings.setValue(key, previousSettings.value(key));
        currentSettings.sync();
    }
    app.setStyleSheet(arrowStyleSheet());
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/zcode.png")));

    QFont font("Bahnschrift");
    font.setStyleHint(QFont::SansSerif, QFont::PreferAntialias);
    font.setPointSize(10);
    app.setFont(font);

    MainWindow window;
    window.showMaximized();
    return app.exec();
}
