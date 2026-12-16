// 在后台检测当前 S-57 目录的文件变化，把连续的文件写入合并为一次重读。
#include "main_window.h"
#include "simulation_panel.h"
#include <QDirIterator>
#include <QFutureWatcher>
#include <QRegularExpression>
#include <QtConcurrentRun>

// 递归检查基础图和更新号文件，跳过交换目录清单及非海图文件。
MainWindow::CatalogSources MainWindow::readCatalogSources(const QString& path,const std::atomic_bool& cancelled)
{
    CatalogSources sources;
    sources.exists=QDir(path).exists();
    static const QRegularExpression number(QStringLiteral("\\A[0-9]{3}\\z"));
    QDirIterator entries(path,QDir::Files|QDir::Hidden|QDir::System|QDir::NoSymLinks,QDirIterator::Subdirectories);
    while (!cancelled.load() && entries.hasNext()) {
        entries.next();
        const auto info=entries.fileInfo();
        if (!info.isFile() || !number.match(info.suffix()).hasMatch() ||
            info.fileName().compare(QStringLiteral("CATALOG.031"),Qt::CaseInsensitive)==0)
            continue;
        sources.files.insert(info.absoluteFilePath(),
                             {info.size(),info.lastModified(),info.metadataChangeTime(),info.birthTime()});
    }
    return sources;
}

// 连续两次看到同一份变化才读取文件。目录切换后忽略旧目录的检测结果。
void MainWindow::checkCatalogChanges()
{
    if (currentDirectory_.isEmpty() || readingCatalog_ || checkingCatalog_) return;
    checkingCatalog_=true;
    const auto token=cancellation_;
    auto* watcher=new QFutureWatcher<CatalogSources>(this);
    connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,token] {
        watcher->deleteLater();
        checkingCatalog_=false;
        if (token!=cancellation_ || readingCatalog_) return;
        auto sources=watcher->result();
        if (sources==catalogSources_) {
            simulation_->setCatalog(catalog_);
            pendingCatalogSources_.reset();
            return;
        }
        // 目录尚未稳定时先撤回旧结论，等下一轮发布完整的新快照。
        simulation_->setCatalog({});
        if (pendingCatalogSources_ && sources==*pendingCatalogSources_)
            loadDirectory(currentDirectory_,{},true);
        else pendingCatalogSources_=std::move(sources);
    });
    watcher->setFuture(QtConcurrent::run([path=currentDirectory_,token] {
        return readCatalogSources(path,*token);
    }));
}
