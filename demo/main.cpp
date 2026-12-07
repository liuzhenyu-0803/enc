// 海图单元浏览器入口。可直接打开指定目录，按需重放其中的一个参考场景。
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
    const auto scenes = MainWindow::referenceSceneIds();
    const QCommandLineOption sceneOption("scene", QObject::tr("打开目录后重放参考场景（%1）").arg(scenes.join(", ")), "id");
    parser.addOption(sceneOption);
    parser.addPositionalArgument("directory", QObject::tr("海图目录"), "[directory]");
    parser.process(app);
    const auto directory = parser.positionalArguments();
    const auto scene = parser.value(sceneOption);
    if (parser.isSet(sceneOption) && !scenes.contains(scene))
        parser.showHelp(2);
    MainWindow window;
    window.show();
    if (!directory.isEmpty())
        window.openDirectory(QDir(directory.first()).absolutePath(), scene);
    else if (!scene.isEmpty())
        window.replayReferenceScene(scene, true);
    return app.exec();
}
