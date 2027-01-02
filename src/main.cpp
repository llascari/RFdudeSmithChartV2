#include "MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    QCoreApplication::setApplicationName("RFdudeSmithChartV2");
    QCoreApplication::setApplicationVersion(
#ifdef RFDUDE_APP_VERSION
        RFDUDE_APP_VERSION
#else
        "0.2.0"
#endif
    );
    QCoreApplication::setOrganizationName("RFdude");
    QGuiApplication::setDesktopFileName("rfdude-smith-chart-v2");
    QApplication::setWindowIcon(QIcon(":/icons/rfdude-smith-chart-v2.png"));
#ifdef Q_OS_WASM
    // A web page has no command line. Full screen fills the page without a window frame.
    MainWindow window;
    window.showResponsePanel();
    window.showFullScreen();
#else
    QCommandLineParser parser;
    parser.setApplicationDescription("Cross-platform RF Smith chart and network tuning");
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("project", "V2 JSON or legacy .lls project to open.", "[project]");
    parser.process(application);

    MainWindow window;
    const auto files = parser.positionalArguments();
    if (files.size() > 1) parser.showHelp(1);
    if (!files.isEmpty() && !window.openDocument(files.front())) return 1;
    window.showResponsePanel();
    window.show();
#endif

    return application.exec();
}
