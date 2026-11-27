#include <QCoreApplication>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QMessageBox>
#include <QTextStream>
#include <QSurfaceFormat>
#include <QVTKOpenGLNativeWidget.h>
#include <pc/core/ApplicationContext.h>
#include <pc/core/ModuleManager.h>
#include <pc/core/Translation.h>
#include <pc/gui/MainWindow.h>

int main(int argc, char** argv)
{
    // Muss vor QApplication gesetzt werden, sonst bleibt das VTK-Fenster schwarz.
    // Mehrere OpenGL-Fenster (Hauptansicht, 3D-Auswahl) und Andocken/Abdocken: gemeinsame Kontexte, sonst gehen beim Umhängen
    // eines QOpenGLWidget die Grafikressourcen verloren (VTK meldet dann "glDeleteFramebuffers ... Invalid operation").
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QSurfaceFormat::setDefaultFormat(QVTKOpenGLNativeWidget::defaultFormat());
    QApplication app(argc, argv);
    QApplication::setOrganizationName("PointForge");
    QApplication::setApplicationName("PointForge");
    QApplication::setApplicationVersion("0.1.0");

    pc::core::installLanguage(pc::core::savedLanguageCode());      // vor dem Aufbau der Fenster und Befehle

    pc::core::ApplicationContext ctx;
    pc::gui::MainWindow window(ctx);          // implementiert IWindowHost
    ctx.setWindowHost(&window);

    pc::core::ModuleManager modules;          // nach window deklariert, wird davor zerstoert
    modules.loadPlugins(QDir(app.applicationDirPath() + "/plugins"), ctx);

    {   // Protokoll neben die EXE schreiben; bei Ladefehlern zusaetzlich anzeigen.
        QFile log(app.applicationDirPath() + "/plugin-report.txt");
        if (log.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream(&log) << modules.report() << '\n';
        }
    }

    window.buildCommandUi();                  // Menueleiste und Ribbon aus den registrierten Befehlen

    window.resize(1280, 800);
    window.show();
    if (modules.hasProblems())
        QMessageBox::warning(&window, QStringLiteral("Plugins"),
                             QStringLiteral("Nicht alle Plugins konnten geladen werden:\n\n") + modules.report());
    return app.exec();
}
