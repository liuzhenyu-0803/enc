// 将同名单元的基础文件和连续更新作为一个版本交给 GDAL，并核对实际应用结果。
#include "s57_reader.h"
#include "catalog_index.h"

#include <cpl_vsi.h>

#include <charconv>
#include <string_view>

namespace enc::s57 {
namespace fs = std::filesystem;

// S-57 文件扩展名恰好由三位十进制数字组成。
int fileNumber(const fs::path& file)
{
    const auto extension = file.extension().u8string();
    if (extension.size() != 4 || extension.find_first_not_of("0123456789", 1) != std::string::npos)
        return -1;
    // ENC 交换目录的索引采用保留文件名 CATALOG.031。
    if (EQUAL(file.filename().u8string().c_str(), "CATALOG.031"))
        return -1;
    return std::stoi(extension.substr(1));
}

// S-57 文件名使用 ASCII，目录仍按文件系统原有的大小写区分。
fs::path cellFileKey(const fs::path& file)
{
    auto stem = file.stem().u8string();
    for (char& c : stem) {
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
    }
    return file.parent_path() / fs::u8path(stem);
}

// 只枚举选中单元的父目录；目录扫描入口在自身的遍历中直接建立同样的分组。
CellFiles findCellFiles(const fs::path& base)
{
    if (fileNumber(base) != 0)
        throw std::runtime_error("请选择 .000 基础文件");
    const auto key = cellFileKey(fs::absolute(base));
    CellFiles files;
    for (const auto& entry : fs::directory_iterator(key.parent_path())) {
        const auto& path = entry.path();
        const int number = fileNumber(path);
        if (number >= 0 && cellFileKey(path) == key && fs::is_regular_file(entry.symlink_status()))
            files.emplace(number, path);
    }
    return files;
}

namespace {

// 返回三位扩展名，既用于提示缺号，也用于隔离 GDAL 的相邻文件查找。
std::string extension(int number)
{
    return "." + std::to_string(1000 + number).substr(1);
}

// 把单个单元的输入冻结在独立的 /vsimem 目录，文件头、内容指纹和 GDAL 解码共用一份字节。
class Snapshot {
public:
    // 每个读取请求有独立的命名空间，避免并行扫描或换版时相互干扰。
    Snapshot() : directory_(VSIMemGenerateHiddenFilename("cell"))
    {
        if (VSIMkdir(directory_.c_str(), 0700) != 0)
            throw std::runtime_error("无法创建单元读取快照");
    }

    // GDAL 已在打开时载入记录。释放私有文件名；已打开的 GDAL 文件句柄自行持有缓冲区。
    ~Snapshot() { VSIRmdirRecursive(directory_.c_str()); }

    // 按连续的虚拟扩展名排列再发行基图之后的更新；文件内部的 DSID 和记录保持原样。
    std::string path(int index) const { return directory_ + "/chart" + extension(index); }

    // 仅读一次源文件，返回私有副本的数据供取指纹和读取文件头。
    std::string_view copy(const fs::path& source, const std::string& target) const
    {
        if (VSICopyFile(source.u8string().c_str(), target.c_str(), nullptr,
                        static_cast<vsi_l_offset>(-1), nullptr, nullptr, nullptr) != 0)
            throw std::runtime_error("无法读取 " + source.filename().u8string());
        vsi_l_offset size = 0;
        const auto* data = VSIGetMemFileBuffer(target.c_str(), &size, FALSE);
        if (!data || !size)
            throw std::runtime_error(source.filename().u8string() + " 为空或不可读");
        return {reinterpret_cast<const char*>(data), static_cast<std::size_t>(size)};
    }

private:
    std::string directory_;
};

// DDR 和紧随其后的数据集标识记录很小，可只给 GDAL 这两条记录核对原始 DSID。
std::size_t headerRecordLength(std::string_view data)
{
    if (data.size() < 24)
        throw std::runtime_error("ISO 8211 文件头不完整");
    std::size_t length = 0;
    const auto end = data.data() + 5;
    const auto parsed = std::from_chars(data.data(), end, length);
    if (parsed.ec != std::errc{} || parsed.ptr != end || length < 24 || length > data.size())
        throw std::runtime_error("ISO 8211 文件头长度无效");
    return length;
}

// 每次从相应输入读取唯一的 DSID，而不是从扩展名推断已应用的版次和更新号。
OGRFeatureUniquePtr readHeader(GDALDataset& dataset)
{
    auto* layer = dataset.GetLayerByName("DSID");
    if (!layer)
        throw std::runtime_error("缺少 DSID 图层");
    layer->ResetReading();
    OGRFeatureUniquePtr header(layer->GetNextFeature());
    if (!header)
        throw readError("无法读取 DSID 元数据");
    return header;
}

// 文件头包含同步的 DDR 及 DSID/DSSI，两条记录之后才开始统计对象和空间记录。
std::size_t headerSize(std::string_view bytes)
{
    const auto ddr = headerRecordLength(bytes);
    return ddr + headerRecordLength(bytes.substr(ddr));
}

// 限定为原始文件头，避免预检一次更新时就误将增删指令当作基础记录读取。
OGRFeatureUniquePtr originalHeader(const std::string& path, std::size_t size)
{
    auto dataset = openDataset("/vsisubfile/0_" + std::to_string(size) + "," + path, false, false);
    return readHeader(*dataset);
}

// 核对公开的 DSID 数据集名及交换目的，防止把其他图幅改名后的更新混入当前单元。
void checkIdentity(const OGRFeature& header, const fs::path& file, int purpose)
{
    const char* name = header.GetFieldAsString("DSID_DSNM");
    if (!EQUAL(name, file.filename().u8string().c_str()))
        throw std::runtime_error("DSID 单元文件名不匹配：" + std::string(name));
    if (numericField(header, "DSID_EXPP") != purpose)
        throw std::runtime_error("DSID 交换目的与基础文件或更新文件不符");
}

// 只在 GDAL 报告无文件名的记录错误时，在同一快照内二分定位第一个出错的更新。
int firstFailedInput(const Snapshot& snapshot, int baseUpdate, int last, bool topology)
{
    int low = 0;
    int high = last;
    while (low < high) {
        const int prefix = low + (high - low) / 2;
        // GDAL 遇到首个不存在的相邻文件即停止应用，源目录本身始终只读。
        const auto next = snapshot.path(prefix + 1);
        const auto hidden = next + ".hold";
        if (VSIRename(next.c_str(), hidden.c_str()) != 0)
            throw std::runtime_error("无法检查更新链的故障位置");
        bool success = false;
        try {
            auto dataset = openDataset(snapshot.path(0), topology, prefix > 0);
            success = numericField(*readHeader(*dataset), "DSID_UPDN") == baseUpdate + prefix;
        } catch (const std::runtime_error&) {
            // 更短的前缀仍失败，继续缩小范围。
        }
        if (VSIRename(hidden.c_str(), next.c_str()) != 0)
            throw std::runtime_error("无法还原内存中的单元快照");
        if (success)
            low = prefix + 1;
        else
            high = prefix;
    }
    return low == 0 ? 0 : baseUpdate + low;
}

} // namespace

// 全链通过校验后才返回可用单元，并对照驱动输出的实际更新号。
OpenedCell openCell(const CellFiles& files, bool topology)
{
    if (files.empty() || files.begin()->first != 0)
        throw std::runtime_error("缺少 .000 基础文件");
    const auto& base = files.begin()->second;
    Snapshot snapshot;
    Cell cell;
    cell.sourcePath = fs::absolute(base);
    int baseUpdate = 0;
    int previous = -1;
    std::string_view baseRecords;
    for (const auto& [number, file] : files) {
        if (number == previous)
            throw std::runtime_error("相同编号存在多个文件：" + file.filename().u8string());
        previous = number;
        // 再发行基图包含截至其 UPDN 的全部更正，历史更新不再重放。
        if (number > 0 && number <= baseUpdate)
            continue;
        if (number > 0 && number != cell.update + 1)
            throw std::runtime_error("更新缺号，缺少 " + base.stem().u8string() + extension(cell.update + 1));
        const std::string target = snapshot.path(number ? number - baseUpdate : 0);
        auto bytes = snapshot.copy(file, target);
        cell.sourceFingerprints.push_back(contentFingerprint(bytes));
        try {
            const auto size = headerSize(bytes);
            bytes.remove_prefix(size);
            if (files.size() == 1) {
                baseRecords = bytes;
                break; // 保留视图，用完整数据集的 DSID 验证，免去第二次解码。
            }
            const auto header = originalHeader(target, size);
            checkIdentity(*header, file, number ? 2 : 1);
            const int edition = numericField(*header, "DSID_EDTN");
            const int update = numericField(*header, "DSID_UPDN");
            if (edition == 0)
                throw std::runtime_error("单元已撤销（版次 0）");
            if (number == 0) {
                baseUpdate = update;
                cell.edition = edition;
            } else {
                if (edition != cell.edition)
                    throw std::runtime_error("更新版次 " + std::to_string(edition) +
                                             " 与基础版次 " + std::to_string(cell.edition) + " 不符");
                if (update != number)
                    throw std::runtime_error("DSID 更新号与文件扩展名不符");
            }
            checkCellRecords(bytes, *header, number == 0);
            cell.update = update;
        } catch (const std::runtime_error& failure) {
            throw std::runtime_error(file.filename().u8string() + "：" + failure.what());
        }
    }
    const int appliedFiles = static_cast<int>(cell.sourceFingerprints.size() - 1);
    Dataset dataset;
    OGRFeatureUniquePtr header;
    try {
        dataset = openDataset(snapshot.path(0), topology, appliedFiles > 0);
        header = readHeader(*dataset);
        if (files.size() > 1 && numericField(*header, "DSID_UPDN") != cell.update)
            throw std::runtime_error("驱动返回的更新号与更新链不符");
    } catch (const std::runtime_error& failure) {
        const auto number = firstFailedInput(snapshot, baseUpdate, appliedFiles, topology);
        throw std::runtime_error(files.find(number)->second.filename().u8string() + "：" + failure.what());
    }
    checkIdentity(*header, base, 1);
    if (files.size() == 1)
        checkCellRecords(baseRecords, *header, true);
    const int edition = numericField(*header, "DSID_EDTN");
    const int update = numericField(*header, "DSID_UPDN");
    if (edition == 0)
        throw std::runtime_error("单元已撤销（版次 0）");
    if (files.size() > 1 && edition != cell.edition)
        throw std::runtime_error("驱动返回的版次与更新链不符");
    cell.id = fs::u8path(header->GetFieldAsString("DSID_DSNM")).stem().u8string();
    cell.edition = edition;
    cell.update = update;
    cell.scale = numericField(*header, "DSPM_CSCL");
    cell.usage = numericField(*header, "DSID_INTU");
    if (cell.usage < 1 || cell.usage > 6)
        throw std::runtime_error("航海用途 DSID_INTU 超出 1 至 6");
    if (cell.id.empty() || cell.scale == 0)
        throw std::runtime_error("单元标识或编图比例尺无效");
    return {std::move(dataset), std::move(cell)};
}

} // namespace enc::s57
