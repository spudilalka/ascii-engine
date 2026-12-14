#include "window.hpp"

#include <QApplication>
#include <QCommandLineParser>

int main(int argc, char** argv)
{
    QApplication application(argc, argv);
    application.setApplicationName("ascii-studio");
    application.setDesktopFileName("ascii-studio");
    QCommandLineParser parser;
    parser.setApplicationDescription(QObject::tr("Control a running ASCII engine preview."));
    parser.addHelpOption();
    QCommandLineOption instance("instance", QObject::tr("Engine instance to connect to."), "name", "default");
    parser.addOption(instance);
    parser.process(application);
    studio::Window window(parser.value(instance));
    window.show();
    return application.exec();
}
