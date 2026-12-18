// 本机航线库。每条航线独立落盘，管理操作只改动指定记录，旧窗口不能覆盖新版本。
#include "route_store.h"
#include <enc/navigation.h>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace {
constexpr int formatVersion=2;
constexpr qint64 maxBytes=4*1024*1024; // 对称限制读取与写入，避免损坏的大文件占满内存。

// 用户可见名称永远不进入路径。UUID 仅接受小写标准形式，不允许目录分隔符。
bool validId(const QString& id)
{
    const QUuid uuid(id);
    return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces)==id;
}

// 按原始内容而非低精度文件时间判断冲突，也能识别外部程序修改过的文件。
QString revisionOf(const QByteArray& data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex());
}

// 用编辑器的参数范围和模拟器的坐标规则双向校验。单独保留未填状态和明确的零。
QString validate(const SavedRoute& route)
{
    if (route.name.trimmed().isEmpty() || route.name.size()>64)
        return QStringLiteral("请输入 1 至 64 个字符的航线名称。");
    if (QString::fromUtf8(route.name.toUtf8())!=route.name ||
        std::any_of(route.name.cbegin(),route.name.cend(),[](QChar c){return c.category()==QChar::Other_Control;}))
        return QStringLiteral("航线名称包含无效字符。");
    if (route.points.size()<2 || route.generated.size()!=route.points.size() ||
        route.generated.front() || route.generated.back())
        return QStringLiteral("请检查起点、终点和途经点。");
    if (std::any_of(route.points.cbegin(),route.points.cend(),[](enc::GeoPoint p){return std::abs(p.lat)>85.05112878;}))
        return QStringLiteral("航点超出海图可显示范围。");
    const auto& p=route.options;
    if (!(route.knots>=.1 && route.knots<=100 &&
          (p.draft==0 || (p.draft>=.01 && p.draft<=100)) &&
          (p.allowance==-.01 || (p.allowance>=0 && p.allowance<=100)) &&
          (p.corridor==-.01 || (p.corridor>=0 && p.corridor<=5000)) &&
          (p.beam==0 || (p.beam>=.01 && p.beam<=200)) &&
          (p.airDraft==0 || (p.airDraft>=.01 && p.airDraft<=300)) &&
          (p.overheadMargin==-.01 || (p.overheadMargin>=0 && p.overheadMargin<=100))))
        return QStringLiteral("航速或航线检查参数无效。");
    try {
        enc::nav::simulate(route.points,route.knots,0);
    } catch (const std::invalid_argument& e) {
        return QString::fromUtf8(e.what());
    }
    return {};
}

// 经纬度和自动点标识成组保存，重开后能够区分手工指定点和自动生成的转向点。
QByteArray encode(const SavedRoute& route)
{
    QJsonArray points;
    for (std::size_t i=0;i<route.points.size();++i) {
        const auto& p=route.points[i];
        points.append(QJsonObject{{"lon",p.lon},{"lat",p.lat},{"generated",route.generated[i]}});
    }
    const auto& options=route.options;
    const QJsonObject object{{"version",formatVersion},{"id",route.id},{"name",route.name},
        {"modified",route.modified.toUTC().toString(Qt::ISODateWithMs)},{"knots",route.knots},
        {"draft",options.draft},{"allowance",options.allowance},{"corridor",options.corridor},
        {"beam",options.beam},{"airDraft",options.airDraft},{"overheadMargin",options.overheadMargin},
        {"points",points}};
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

// 遇到未知版本或格式损坏时只报告原因，原文件保持不动。缺失数值不得隐式变为零。
QString readRoute(const QFileInfo& file,SavedRoute& route)
{
    if (file.isSymLink() || !file.isFile() || !validId(file.completeBaseName()))
        return QStringLiteral("文件名或类型异常");
    QFile input(file.absoluteFilePath());
    if (!input.open(QIODevice::ReadOnly)) return input.errorString();
    const auto bytes=input.read(maxBytes+1);
    if (input.error()!=QFile::NoError) return input.errorString();
    if (bytes.size()>maxBytes) return QStringLiteral("文件过大");
    const auto object=QJsonDocument::fromJson(bytes).object();
    if (!object.value("version").isDouble()) return QStringLiteral("不是有效的航线文件");
    const int version=object.value("version").toInt();
    if (version!=1 && version!=formatVersion) return QStringLiteral("不支持此版本");
    route.id=object.value("id").toString();
    route.name=object.value("name").toString().trimmed().normalized(QString::NormalizationForm_C);
    route.modified=QDateTime::fromString(object.value("modified").toString(),Qt::ISODateWithMs);
    if (route.id+".json"!=file.fileName() || !route.modified.isValid() || route.modified.timeSpec()!=Qt::UTC)
        return QStringLiteral("航线编号或修改时间异常");
    constexpr auto invalid=std::numeric_limits<double>::quiet_NaN();
    route.knots=object.value("knots").toDouble(invalid);
    route.options={object.value("draft").toDouble(invalid),object.value("allowance").toDouble(invalid),
                   object.value("corridor").toDouble(invalid)};
    // 第 1 版不含船宽及净空参数，按未填恢复。再次保存时才升级，不能自行填零预留。
    if (version==2) {
        route.options.beam=object.value("beam").toDouble(invalid);
        route.options.airDraft=object.value("airDraft").toDouble(invalid);
        route.options.overheadMargin=object.value("overheadMargin").toDouble(invalid);
    }
    const auto points=object.value("points").toArray();
    for (const auto& value : points) {
        const auto point=value.toObject();
        if (!point.value("generated").isBool()) return QStringLiteral("航点类型异常");
        route.points.push_back({point.value("lon").toDouble(invalid),point.value("lat").toDouble(invalid)});
        route.generated.push_back(point.value("generated").toBool());
    }
    route.revision=revisionOf(bytes);
    return validate(route);
}

// 对整个航线库加短时互斥锁，防止不同窗口同时通过重名校验。
bool beginWrite(QLockFile& lock,QString& error)
{
    error.clear();
    lock.setStaleLockTime(0);
    if (lock.tryLock()) return true;
    error=lock.error()==QLockFile::LockFailedError ? QStringLiteral("另一窗口正在修改航线，请稍后重试。"):
                                                   QStringLiteral("航线库无法写入，请检查目录权限。");
    return false;
}

// 保存和删除必须基于上次实际读取的内容，缺失、损坏或已修改的记录一律不改写。
bool unchanged(const SavedRoute& expected,const SavedRoute* current,QString& error)
{
    if (current && expected.id==current->id && !expected.revision.isEmpty() && expected.revision==current->revision)
        return true;
    error=QStringLiteral("该航线已变更、删除或无法读取，请刷新航线库后重试。");
    return false;
}
} // namespace

// 目录解析不创建任何文件，首次保存前允许航线库为空。
RouteStore::RouteStore(QString directory)
{
    if (directory.isEmpty()) directory=qEnvironmentVariable("ENC_ROUTE_STORE_DIRECTORY");
    if (directory.isEmpty()) {
        const auto base=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (!base.isEmpty()) directory=QDir(base).filePath("routes");
    }
    if (!directory.isEmpty()) directory_=QDir(directory).absolutePath();
}

// 单个文件异常不影响其他航线，按最近修改优先显示，时间相同以稳定编号排序。
std::vector<SavedRoute> RouteStore::list(QString& warning) const
{
    warning.clear();
    std::vector<SavedRoute> result;
    const QDir dir(directory_);
    if (directory_.isEmpty() || (QFileInfo::exists(directory_) && (!dir.exists() || !dir.isReadable()))) {
        warning=QStringLiteral("航线库目录不可读取，请检查本机目录和权限。");
        return result;
    }
    if (!dir.exists()) return result;
    int skipped=0;
    const auto files=dir.entryInfoList({"*.json"},QDir::Files|QDir::Hidden|QDir::System,QDir::NoSort);
    for (const auto& file : files) {
        SavedRoute route;
        const auto reason=readRoute(file,route);
        if (!reason.isEmpty()) {
            if (!skipped++) warning=file.fileName()+" · "+reason;
            continue;
        }
        result.push_back(std::move(route));
    }
    if (skipped) warning=QStringLiteral("有 %1 个航线文件未载入，原文件已保留。%2").arg(skipped).arg(warning);
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b) {
        if (a.modified!=b.modified) return a.modified>b.modified;
        return a.id<b.id;
    });
    return result;
}

// 先准备副本，再锁内核对版本、检查名称并原子替换。写入失败不改变编辑中的输入。
bool RouteStore::save(SavedRoute& route,QString& error) const
{
    SavedRoute next=route;
    next.name=next.name.trimmed().normalized(QString::NormalizationForm_C);
    if (next.generated.empty()) next.generated.resize(next.points.size(),false);
    error=validate(next);
    if (!error.isEmpty()) return false;
    const bool creating=next.id.isEmpty();
    if (creating) next.id=QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!validId(next.id)) {
        error=QStringLiteral("无效的航线编号。");
        return false;
    }
    const QDir dir(directory_);
    if (directory_.isEmpty() || !dir.mkpath(".")) {
        error=QStringLiteral("无法创建本机航线库，请检查目录权限。");
        return false;
    }
    QLockFile lock(dir.filePath(".write.lock"));
    if (!beginWrite(lock,error)) return false;
    QString warning;
    const auto current=list(warning);
    const auto previous=std::find_if(current.begin(),current.end(),[&](const auto& r){return r.id==next.id;});
    if (!creating && !unchanged(next,previous==current.end()?nullptr:&*previous,error)) return false;
    for (const auto& item : current) {
        if (item.id!=next.id && item.name.compare(next.name,Qt::CaseInsensitive)==0) {
            error=QStringLiteral("已存在同名航线，请换一个名称。");
            return false;
        }
    }
    const QFileInfo destination(dir.filePath(next.id+".json"));
    if (destination.isSymLink() || (creating && destination.exists())) {
        error=QStringLiteral("航线文件已被占用，请刷新后重试。");
        return false;
    }
    next.modified=QDateTime::currentDateTimeUtc();
    // 同一毫秒内的连续保存也应产生新版本，并把新记录排到首位。
    if (!current.empty() && next.modified<=current.front().modified)
        next.modified=current.front().modified.addMSecs(1);
    if (next.modified.toString(Qt::ISODateWithMs).isEmpty()) {
        error=QStringLiteral("修改时间超出有效范围，无法保存。");
        return false;
    }
    const auto data=encode(next);
    if (data.size()>maxBytes) {
        error=QStringLiteral("航线文件超过 4 MiB，请分段保存。");
        return false;
    }
    QSaveFile output(destination.absoluteFilePath());
    if (!output.open(QIODevice::WriteOnly) || output.write(data)!=data.size() || !output.commit()) {
        error=QStringLiteral("保存航线失败 · ")+output.errorString();
        return false;
    }
    next.revision=revisionOf(data);
    route=std::move(next);
    return true;
}

// 删除只允许操作通过了内容校验的同一版本，保留并发修改和不可识别的文件。
bool RouteStore::remove(const SavedRoute& route,QString& error) const
{
    if (directory_.isEmpty() || !validId(route.id)) {
        error=QStringLiteral("未找到有效的本机航线。");
        return false;
    }
    const QDir dir(directory_);
    QLockFile lock(dir.filePath(".write.lock"));
    if (!beginWrite(lock,error)) return false;
    const QFileInfo source(dir.filePath(route.id+".json"));
    SavedRoute current;
    const auto reason=readRoute(source,current);
    if (!unchanged(route,reason.isEmpty()?&current:nullptr,error)) return false;
    QFile file(source.absoluteFilePath());
    if (file.remove()) return true;
    error=QStringLiteral("删除航线失败 · ")+file.errorString();
    return false;
}
