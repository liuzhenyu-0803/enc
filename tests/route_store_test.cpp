// 利用独立临时目录验证本机航线文件、跨窗口冲突和损坏文件隔离，无需 Qt 窗口。
#include "../demo/route_store.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QTemporaryDir>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
// Release 构建仍需执行所有断言和有副作用的读写操作。
void require(bool ok,const char* message)
{
    if (!ok) throw std::runtime_error(message);
}

// 样例同时包含自动转向点、指定途经点、跨日期线航段和非整数设置。
SavedRoute sample()
{
    SavedRoute route;
    route.name=QStringLiteral("  北港 A  ");
    route.points={{179.99998765,21.50231},{-179.97,21.5003},{-179.9,21.47},{-179.84,21.633}};
    route.generated={false,true,false,false};
    route.knots=6.7;
    route.options={2.35,.5,16.75,3.65,6.72,.45};
    return route;
}

// 只对测试目录下的文件进行原始字节检查。
QByteArray bytesOf(const QString& path)
{
    QFile file(path);
    require(file.open(QIODevice::ReadOnly),"测试文件无法读取");
    return file.readAll();
}

// 模拟外部程序写坏文件、升级文件格式或修改航线内容。
void overwrite(const QString& path,const QByteArray& bytes)
{
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size(),"测试文件写入失败");
}

// 读取空目录不写盘。关闭并重开后，用户输入和航点来源均应完整恢复。
void reopen(const QString& directory)
{
    require(qputenv("ENC_ROUTE_STORE_DIRECTORY",directory.toLocal8Bit()),"无法注入测试目录");
    require(qEnvironmentVariable("ENC_ROUTE_STORE_DIRECTORY")==directory,"测试目录编码不一致");
    QString error;
    SavedRoute first=sample();
    {
        RouteStore store;
        require(store.list(error).empty() && error.isEmpty() && !QDir(directory).exists(),"空库读取创建了目录");
        require(store.save(first,error) && error.isEmpty(),"首次保存失败");
    }
    // 在独立进程中验证重新启动后的读取，不共享任何进程内对象。
    QProcess reader;
    reader.start(QCoreApplication::applicationFilePath(),{"--read-back",directory,first.revision});
    require(reader.waitForFinished(10000) && reader.exitStatus()==QProcess::NormalExit && !reader.exitCode(),
            "独立进程未能恢复已保存的航线");
    const auto bytes=bytesOf(QDir(directory).filePath(first.id+".json"));
    require(!bytes.startsWith("\xef\xbb\xbf") && bytes.contains("北港"),"航线文件不是 UTF-8 无 BOM");
    RouteStore second(directory);
    const auto routes=second.list(error);
    require(routes.size()==1 && error.isEmpty(),"重新打开未找到航线");
    const auto& saved=routes.front();
    require(!saved.id.isEmpty() && saved.id==first.id && saved.name=="北港 A" &&
            saved.modified==first.modified && !saved.revision.isEmpty() && saved.revision==first.revision,
            "航线名称、身份或版本丢失");
    require(saved.knots==first.knots && saved.options.draft==first.options.draft &&
            saved.options.allowance==first.options.allowance && saved.options.corridor==first.options.corridor &&
            saved.options.beam==first.options.beam && saved.options.airDraft==first.options.airDraft &&
            saved.options.overheadMargin==first.options.overheadMargin,
            "船况或速度被改变");
    require(saved.generated==first.generated && saved.points.size()==first.points.size(),"途经点来源丢失");
    for (std::size_t i=0;i<saved.points.size();++i)
        require(first.points[i].lon==saved.points[i].lon && first.points[i].lat==saved.points[i].lat,
                "经纬度精度丢失");
    auto copy=saved;
    copy.id.clear();
    copy.name="北港 a";
    require(!second.save(copy,error) && !error.isEmpty() && copy.id.isEmpty(),"大小写重名被接受");
    copy.name="北港 B";
    copy.options={0,-.01,0};
    copy.generated.clear();
    require(second.save(copy,error) && copy.id!=first.id,"副本未生成独立编号");
    const auto result=second.list(error);
    require(result.size()==2 && result.front().id==copy.id && result.back().id==first.id,"航线顺序不符");
    const auto& b=result.front();
    require(b.options.draft==0 && b.options.allowance==-.01 && b.options.corridor==0 &&
            b.options.beam==0 && b.options.airDraft==0 && b.options.overheadMargin==-.01 &&
            b.generated==std::vector<bool>(b.points.size(),false),"未填写状态、明确零或手工点未恢复");
    copy.name=first.name;
    require(!second.save(copy,error) && second.list(error).front().name=="北港 B","重命名覆盖其他航线");
}

// 老记录只读时保持字节不变。显式保存后才补上新参数，用户输入的零预留须保留。
void migrateV1(const QString& directory)
{
    RouteStore store(directory);
    QString error;
    auto route=sample();
    require(store.save(route,error),"迁移用例初始化失败");
    const auto path=QDir(directory).filePath(route.id+".json");
    auto legacy=QJsonDocument::fromJson(bytesOf(path)).object();
    legacy["version"]=1;
    legacy.remove("beam");
    legacy.remove("airDraft");
    legacy.remove("overheadMargin");
    const auto bytes=QJsonDocument(legacy).toJson();
    overwrite(path,bytes);
    auto records=store.list(error);
    require(records.size()==1 && error.isEmpty() && bytesOf(path)==bytes,"旧版航线未读取或被改写");
    auto& old=records.front();
    require(old.options.beam==0 && old.options.airDraft==0 && old.options.overheadMargin==-.01 &&
            old.options.halfWidth()==route.options.corridor,"旧版航线没有保留原检查范围和未填写状态");
    old.options.beam=4.;
    old.options.airDraft=7.;
    old.options.overheadMargin=0.;
    require(store.save(old,error),"升级保存失败");
    require(QJsonDocument::fromJson(bytesOf(path)).object().value("version").toInt()==2,"升级未写入新版格式");
    const auto next=store.list(error);
    require(next.size()==1 && next.front().id==route.id && next.front().options.overheadMargin==0. &&
            next.front().options.halfWidth()==route.options.corridor+2.,"升级后身份、净空或检查范围错误");
}

// 同一条记录在多个窗口先后修改，旧窗口不能覆盖、删除或恢复最新版本。
void competingWindows(const QString& directory)
{
    RouteStore first(directory),other(directory);
    auto route=sample();
    QString error;
    require(first.save(route,error),"冲突用例初始化失败");
    const auto rows=other.list(error);
    require(rows.size()==1,"另一窗口未读到初始航线");
    auto stale=rows.front();
    route.name="返航";
    require(first.save(route,error) && stale.id==route.id && stale.revision!=route.revision,"重命名未更新版本");
    require(!other.save(stale,error) && !error.isEmpty(),"过期记录覆盖了新版本");
    require(!other.remove(stale,error) && !error.isEmpty(),"过期记录删除了新版本");
    {
        QLockFile lock(QDir(directory).filePath(".write.lock"));
        require(lock.tryLock(),"测试无法加锁");
        require(!other.save(route,error) && !error.isEmpty(),"加锁时仍允许改写");
        require(!other.remove(route,error) && !error.isEmpty(),"加锁时仍允许删除");
    }
    const auto kept=first.list(error);
    require(kept.size()==1 && kept.front().name==route.name && kept.front().revision==route.revision,
            "冲突后原记录被改动");
    require(first.remove(route,error) && error.isEmpty() && other.list(error).empty(),"删除未持久化");
    require(!other.save(route,error) && !error.isEmpty(),"已删除的航线被旧窗口复活");
}

// 未知格式、损坏内容和缺失属性均不可显示、改写或删除，其他航线仍可正常使用。
void corruptFiles(const QString& directory)
{
    RouteStore store(directory);
    QString error;
    auto damaged=sample(),good=sample();
    good.name="完整航线";
    require(store.save(damaged,error) && store.save(good,error),"损坏用例初始化失败");
    const auto path=QDir(directory).filePath(damaged.id+".json");
    const auto original=QJsonDocument::fromJson(bytesOf(path)).object();
    const auto verify=[&](const QByteArray& bad) {
        overwrite(path,bad);
        const auto available=store.list(error);
        require(available.size()==1 && available.front().id==good.id && !error.isEmpty(),"错误文件未被隔离或提示");
        require(!store.save(damaged,error) && !store.remove(damaged,error) && bytesOf(path)==bad,
                "损坏数据被错误覆盖或删除");
    };
    verify("{broken");
    auto edited=original;
    edited["version"]=3;
    verify(QJsonDocument(edited).toJson());
    for (const auto* key:{"beam","airDraft","overheadMargin"}) {
        edited=original;
        edited.remove(key);
        verify(QJsonDocument(edited).toJson());
    }
    edited=original;
    edited.remove("corridor");
    verify(QJsonDocument(edited).toJson());
    edited=original;
    edited["id"]=good.id;
    verify(QJsonDocument(edited).toJson());
    edited=original;
    auto points=edited["points"].toArray();
    points[1]=QJsonObject{{"lon",0},{"generated",true}};
    edited["points"]=points;
    verify(QJsonDocument(edited).toJson());
    overwrite(path,QJsonDocument(original).toJson());
    require(!store.save(damaged,error) && !store.remove(damaged,error),"未识别外部改写");
    require(store.list(error).size()==2 && error.isEmpty(),"恢复后仍提示错误");
}

// 非法输入和非法编号不能产生文件或改变调用者草稿。写入失败同样不能伪造成功结果。
void invalidInputs(const QString& directory)
{
    RouteStore store(directory);
    QString error;
    const auto reject=[&](SavedRoute route) {
        const auto id=route.id;
        require(!store.save(route,error) && !error.isEmpty() && route.id==id &&
                !route.modified.isValid() && route.revision.isEmpty(),"接受无效航线或污染草稿");
    };
    auto route=sample(); route.name="  "; reject(route);
    route=sample(); route.name=QString(65,QChar('A')); reject(route);
    route=sample(); route.id="../other"; reject(route);
    require(!store.remove(route,error),"允许通过目录跳转删除文件");
    route=sample(); route.knots=std::numeric_limits<double>::infinity(); reject(route);
    route=sample(); route.options.draft=-.01; reject(route);
    route=sample(); route.options.allowance=-2; reject(route);
    route=sample(); route.options.corridor=5001; reject(route);
    route=sample(); route.options.beam=200.01; reject(route);
    route=sample(); route.options.airDraft=300.01; reject(route);
    route=sample(); route.options.overheadMargin=100.01; reject(route);
    route=sample(); route.options.beam=-1; reject(route);
    route=sample(); route.options.airDraft=.001; reject(route);
    route=sample(); route.options.overheadMargin=-.02; reject(route);
    route=sample(); route.points[0].lat=89.; reject(route);
    route=sample(); route.points[0].lon=std::numeric_limits<double>::quiet_NaN(); reject(route);
    route=sample(); route.points[1]=route.points[0]; reject(route);
    route=sample(); route.generated.front()=true; reject(route);
    route=sample(); route.generated.pop_back(); reject(route);
    require(store.list(error).empty(),"错误记录仍写入库中");
    overwrite(directory,"保留");
    reject(sample());
    require(bytesOf(directory)=="保留","写入失败破坏了同名文件");
}
} // namespace

// 使用自动清理的测试根目录，不访问实际用户的本机航线。
int main(int argc,char** argv)
{
    QCoreApplication app(argc,argv);
    try {
        const auto args=app.arguments();
        if (args.size()==4 && args[1]=="--read-back") {
            QString error;
            const auto records=RouteStore(args[2]).list(error);
            require(error.isEmpty() && records.size()==1 && records.front().revision==args[3] &&
                    records.front().name=="北港 A" && records.front().generated==sample().generated,
                    "重启后航线版本或航点来源丢失");
            return 0;
        }
        QTemporaryDir root;
        require(root.isValid(),"无法创建临时目录");
        reopen(root.filePath("library"));
        migrateV1(root.filePath("legacy"));
        competingWindows(root.filePath("windows"));
        corruptFiles(root.filePath("corrupt"));
        invalidInputs(root.filePath("invalid"));
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<std::endl;
        return 1;
    }
    return 0;
}
