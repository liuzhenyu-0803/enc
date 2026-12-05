// 海图单元浏览器入口。可选的位置参数用于直接打开指定目录。
#include "main_window.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>

// 启动 Qt 窗口；命令行打开目录与工具栏使用同一条读取路径。
int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("EncDemo");
    QCommandLineParser parser;
    parser.setApplicationDescription(QObject::tr("按视口自动选图和接边的 S-57 海图浏览器"));
    parser.addHelpOption();
    parser.addPositionalArgument("directory", QObject::tr("海图目录"), "[directory]");
    parser.process(app);
    MainWindow window;
    window.show();
    if (!parser.positionalArguments().isEmpty())
        window.openDirectory(QDir(parser.positionalArguments().first()).absolutePath());
    return app.exec();
}
