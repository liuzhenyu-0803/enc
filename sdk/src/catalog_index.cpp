// 本地二进制目录索引。按实际输入内容判断命中，坏索引或写入失败均回退到源海图。
#include "catalog_index.h"

#include <cpl_multiproc.h>

#include <array>
#include <atomic>
#include <cstring>
#include <fstream>
#include <type_traits>

namespace enc::s57 {
namespace fs = std::filesystem;

// 固定算法使旧进程写入的源指纹可直接与新进程流式读取的结果比较。
std::uint64_t contentFingerprint(std::string_view bytes, std::uint64_t state)
{
    for (unsigned char byte : bytes)
        state = (state ^ byte) * 1099511628211ULL;
    return state;
}

namespace {

// 本机索引采用原生字节序；版本标识同时能检测不兼容的编码和字节序。
constexpr std::uint32_t format = 0x454e4301;
constexpr std::size_t maxIndexBytes = 256U * 1024 * 1024;
static_assert(sizeof(GeoPoint) == 2 * sizeof(double) && std::is_trivially_copyable_v<GeoPoint>);

// 将原生数值无损加入二进制索引，坐标不经过文本舍入。
template<typename T>
void appendValue(std::string& data, T value)
{
    static_assert(std::is_trivially_copyable_v<T>);
    data.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

// 路径使用 UTF-8，并显式保留字符串长度。
void appendText(std::string& data, const std::string& value)
{
    appendValue<std::uint64_t>(data, value.size());
    data.append(value);
}

// 成段写入坐标或内容指纹，避免逐顶点产生额外对象。
template<typename T>
void appendArray(std::string& data, const std::vector<T>& values)
{
    static_assert(std::is_trivially_copyable_v<T>);
    appendValue<std::uint64_t>(data, values.size());
    if (!values.empty())
        data.append(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(T));
}

// 外环和内环逐个保存，覆盖面与无数据面共用这一表示。
void appendPolygons(std::string& data, const std::vector<Polygon>& polygons)
{
    appendValue<std::uint64_t>(data, polygons.size());
    for (const auto& polygon : polygons) {
        appendArray(data, polygon.outer);
        appendValue<std::uint64_t>(data, polygon.holes.size());
        for (const auto& hole : polygon.holes)
            appendArray(data, hole);
    }
}

// 读取前检查剩余字节和容器长度，任意截断均使本次索引失效。
class Reader {
public:
    explicit Reader(std::string_view bytes) : bytes_(bytes) {}
    // 取一个定长字段，并前移游标。
    template<typename T> T value()
    {
        T result;
        copy(&result, sizeof(result));
        return result;
    }
    // 限制元素个数，防止异常长度导致超额分配。
    std::size_t count(std::size_t minBytes)
    {
        const auto n = value<std::uint64_t>();
        if (n > bytes_.size() / minBytes)
            throw std::runtime_error("目录索引长度无效");
        return static_cast<std::size_t>(n);
    }
    // 恢复一段 UTF-8 字符串。
    std::string text()
    {
        const auto n = count(1);
        std::string text(bytes_.substr(0, n));
        bytes_.remove_prefix(n);
        return text;
    }
    // 恢复连续的指纹或地理坐标。
    template<typename T> std::vector<T> array()
    {
        std::vector<T> values(count(sizeof(T)));
        if (!values.empty())
            copy(values.data(), values.size() * sizeof(T));
        return values;
    }
    // 恢复多边形，每个内环仍属于其原来的外环。
    std::vector<Polygon> polygons()
    {
        std::vector<Polygon> result(count(2 * sizeof(std::uint64_t)));
        for (auto& polygon : result) {
            polygon.outer = array<GeoPoint>();
            polygon.holes.resize(count(sizeof(std::uint64_t)));
            for (auto& hole : polygon.holes)
                hole = array<GeoPoint>();
        }
        return result;
    }
    // 完整索引应准确消耗所有字节。
    bool empty() const { return bytes_.empty(); }
private:
    // 以 memcpy 避免未对齐访问。
    void copy(void* target, std::size_t n)
    {
        if (n > bytes_.size())
            throw std::runtime_error("目录索引截断");
        std::memcpy(target, bytes_.data(), n);
        bytes_.remove_prefix(n);
    }
    std::string_view bytes_;
};

// 只读取文件内容计算指纹，不调用 GDAL 解析未变化的单元。
std::optional<std::uint64_t> sourceFingerprint(const fs::path& path,
                                               const std::function<bool()>& cancelled)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return {};
    std::array<char, 65536> buffer;
    auto hash = contentFingerprint({});
    while (input) {
        if (cancelled && cancelled())
            return {};
        input.read(buffer.data(), buffer.size());
        hash = contentFingerprint({buffer.data(), static_cast<std::size_t>(input.gcount())}, hash);
    }
    if (input.bad() || !input.eof())
        return {};
    return hash;
}

} // namespace

// 文件名从规范化目录生成，索引内另存完整目录和解码器版本以校验归属。
CatalogIndex::CatalogIndex(const fs::path& directory, const fs::path& cacheDirectory)
{
    std::error_code error;
    const auto root = fs::weakly_canonical(directory, error);
    if (error)
        return;
    directory_ = root.generic_u8string();
    file_ = cacheDirectory / ("enc-" + std::to_string(contentFingerprint(directory_)) + ".idx");
    std::ifstream input(file_, std::ios::binary | std::ios::ate);
    const auto length = input.tellg();
    if (!input || length <= static_cast<std::streamoff>(sizeof(std::uint64_t)) ||
        length > static_cast<std::streamoff>(maxIndexBytes))
        return;
    input.seekg(0);
    std::uint64_t checksum = 0;
    input.read(reinterpret_cast<char*>(&checksum), sizeof(checksum));
    std::string data(static_cast<std::size_t>(length) - sizeof(checksum), '\0');
    if (!input.read(data.data(), data.size()) || contentFingerprint(data) != checksum)
        return;
    try {
        Reader in(data);
        if (in.value<std::uint32_t>() != format || in.text() != GDALVersionInfo("RELEASE_NAME") ||
            in.text() != directory_)
            return;
        const auto count = in.count(7 * sizeof(std::uint64_t));
        for (std::size_t i = 0; i < count; ++i) {
            Cell cell;
            cell.sourcePath = fs::u8path(in.text());
            cell.id = in.text();
            cell.scale = in.value<std::int32_t>();
            cell.edition = in.value<std::int32_t>();
            cell.update = in.value<std::int32_t>();
            cell.usage = in.value<std::int32_t>();
            cell.sourceFingerprints = in.array<std::uint64_t>();
            cell.coverage = in.polygons();
            cell.exclusions = in.polygons();
            if (cell.sourceFingerprints.empty() || cell.update < 0 || cell.update > 999 ||
                cell.sourceFingerprints.size() > static_cast<std::size_t>(cell.update + 1) ||
                cell.edition < 1 || cell.scale <= 0 || cell.usage < 1 || cell.usage > 6 ||
                cell.coverage.empty() || cell.id.empty() || !cell.sourcePath.is_absolute())
                throw std::runtime_error("目录索引单元无效");
            const auto path = cell.sourcePath;
            if (!cells_.emplace(path, std::move(cell)).second)
                throw std::runtime_error("目录索引单元重复");
        }
        if (!in.empty())
            cells_.clear();
    } catch (const std::runtime_error&) {
        cells_.clear();
    }
}

// 跳过已经并入再发行基础图的历史更新，继续检查当前实际应用的每个成员。
std::optional<Cell> CatalogIndex::take(const CellFiles& files, const std::function<bool()>& cancelled)
{
    if (files.empty() || files.begin()->first != 0)
        return {};
    const auto found = cells_.find(fs::absolute(files.begin()->second));
    if (found == cells_.end())
        return {};
    const auto& cell = found->second;
    const int baseUpdate = cell.update + 1 - static_cast<int>(cell.sourceFingerprints.size());
    int previous = -1;
    std::size_t part = 0;
    for (const auto& [number, path] : files) {
        if (number == previous)
            return {};
        previous = number;
        if (number > 0 && number <= baseUpdate)
            continue;
        if (part >= cell.sourceFingerprints.size() || (part > 0 && number != baseUpdate + int(part)) ||
            sourceFingerprint(path, cancelled) != cell.sourceFingerprints[part])
            return {};
        ++part;
    }
    if (part != cell.sourceFingerprints.size())
        return {};
    Cell result = std::move(found->second);
    cells_.erase(found);
    return result;
}

// 同目录写入私有暂存文件，完整关闭后再原子替换，读者只会取得一份完整索引。
void CatalogIndex::save(const Catalog& catalog, const std::function<bool()>& cancelled) const
{
    if (file_.empty() || (cells_.empty() && catalog.rebuiltCells == 0))
        return;
    std::string data;
    appendValue(data, format);
    appendText(data, GDALVersionInfo("RELEASE_NAME"));
    appendText(data, directory_);
    appendValue<std::uint64_t>(data, catalog.cells.size());
    for (const auto& cell : catalog.cells) {
        if (cancelled && cancelled())
            return;
        appendText(data, cell.sourcePath.generic_u8string());
        appendText(data, cell.id);
        appendValue<std::int32_t>(data, cell.scale);
        appendValue<std::int32_t>(data, cell.edition);
        appendValue<std::int32_t>(data, cell.update);
        appendValue<std::int32_t>(data, cell.usage);
        appendArray(data, cell.sourceFingerprints);
        appendPolygons(data, cell.coverage);
        appendPolygons(data, cell.exclusions);
        if (data.size() > maxIndexBytes - sizeof(std::uint64_t))
            return;
    }
    std::error_code error;
    fs::create_directories(file_.parent_path(), error);
    if (error)
        return;
    static std::atomic<unsigned long long> serial{0};
    auto scratch = file_;
    scratch += "." + std::to_string(CPLGetPID()) + "." + std::to_string(++serial) + ".tmp";
    // 创建目录是独占操作，即使上一次进程异常退出也不会覆盖其临时文件。
    if (!fs::create_directory(scratch, error))
        return;
    const auto pending = scratch / "index";
    std::ofstream output(pending, std::ios::binary);
    const auto checksum = contentFingerprint(data);
    output.write(reinterpret_cast<const char*>(&checksum), sizeof(checksum));
    output.write(data.data(), data.size());
    output.close();
    if (output && !(cancelled && cancelled()))
        fs::rename(pending, file_, error);
    fs::remove(pending, error);
    fs::remove(scratch, error);
}

} // namespace enc::s57
