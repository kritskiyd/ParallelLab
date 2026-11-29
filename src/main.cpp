#include "app/Application.h"
#include "services/ExperimentService.h"
#include "ui/MainWindow.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QMessageBox>
#include <QTimer>
int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("ParallelLab");
    app.setOrganizationName("ParallelLab");
    app.setApplicationVersion("0.1.0");
    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Учебно-исследовательская среда параллельных вычислений"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({"data-dir", "Isolated application data directory", "directory"});
    parser.addOption({"compiler", "GCC executable path", "path"});
    parser.addOption({"open", "Open experiment metadata", "path"});
    parser.addOption({"capture", "Save a GUI screenshot and exit (verification)", "path"});
    parser.addOption({"capture-size", "Logical window size for a screenshot", "widthxheight"});
    parser.addOption({"page", "Page number for verification, 0-7", "index", "0"});
    parser.process(app);
    pl::Application application;
    QString error;
    if (!application.initialize(parser.value("data-dir"), parser.value("compiler"), &error)) {
        QMessageBox::critical(nullptr, QStringLiteral("Ошибка запуска"), error);
        return 1;
    }
    if (parser.isSet("open") && !application.experiments()->open(parser.value("open"), &error)) {
        QMessageBox::critical(nullptr, QStringLiteral("Открытие эксперимента"), error);
        return 2;
    }
    application.window()->setPage(qBound(0, parser.value("page").toInt(), 7));
    if (parser.isSet("capture") && parser.isSet("capture-size")) {
        const auto dimensions = parser.value("capture-size").split('x');
        bool validWidth = false, validHeight = false;
        const int width = dimensions.value(0).toInt(&validWidth);
        const int height = dimensions.value(1).toInt(&validHeight);
        if (dimensions.size() != 2 || !validWidth || !validHeight || width < 1 || height < 1 ||
            width > 4096 || height > 4096)
            return 4;
        application.window()->resize(width, height);
    }
    application.window()->show();
    if (parser.isSet("capture"))
        QTimer::singleShot(2500, &app, [&] {
            const bool ok = application.window()->grab().save(parser.value("capture"));
            app.exit(ok ? 0 : 3);
        });
    return app.exec();
}
