// SPDX-License-Identifier: GPL-2.0-or-later
#include <enc/depth_display.h>
#include <enc/feature_info.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <chrono>
#include <ctime>
#include <tuple>

namespace enc {
namespace {
constexpr int DISPLAYBASE=0, STANDARD=1, OTHER=2, MARINERS_STANDARD=3, PRIO_GROUP1=1, RUL_ARE_CO=1;
using DisCat=int;
using std::pow;
using std::strncmp;
struct Context { double chart_scale; };
struct Object { int m_DisplayCat, iOBJL, Scamin; double SuperScamin; const char* FeatureName; Context* m_chart_context; };
struct Rule { int ruleType; };
struct Lookup { const char* OBCL; int DISC,DPRI; Rule* ruleList; };
struct ObjRazRules { Object* obj; Lookup* LUP; };
struct OBJLElement { bool nViz; OBJLElement* Item(int) { return this; } };
struct CategoryCheck {
    double g_scaminScale=1;
    int m_nDisplayCategory, m_chart_zoom_modifier_vector;
    bool m_bShowMeta, m_qualityOfDataOn, m_bShowSoundg, m_bUseSCAMIN, m_bUseSUPER_SCAMIN;
    Context vp_plib;
    OBJLElement* pOBJLArray;
    void UpdateOBJLArray(Object*) {} // 已为唯一的当前物标建立 OBJL 条目。
    #define wxMin std::min
    #define wxMax std::max
    #include "../../third_party/opencpn/portrayal/visibility.inc"
    #undef wxMin
    #undef wxMax
};

std::tm localParts(std::time_t value) {
    std::tm parts{};
#ifdef _WIN32
    localtime_s(&parts,&value);
#else
    localtime_r(&value,&parts);
#endif
    return parts;
}
int dateNumber(const std::tm& parts) {
    return (parts.tm_year+1900)*10000+(parts.tm_mon+1)*100+parts.tm_mday;
}
std::time_t localDate(int number,int hour) {
    std::tm d{};
    d.tm_year=number/10000-1900; d.tm_mon=number/100%100-1; d.tm_mday=number%100;
    d.tm_hour=hour; d.tm_isdst=-1;
    const auto stamp=std::mktime(&d);
    return stamp!=-1 && dateNumber(d)==number ? stamp : 0;
}
int absoluteDate(std::string_view value) {
    if (value.size()!=8) return 0;
    int date=0;
    const auto parsed=std::from_chars(value.data(),value.data()+value.size(),date);
    if (parsed.ec!=std::errc{} || parsed.ptr!=value.data()+value.size()) return 0;
    const int year=date/10000,month=date/100%100,day=date%100;
    if (year<=0 || month<1 || month>12 || day<1) return 0;
    constexpr int days[]{31,28,31,30,31,30,31,31,30,31,30,31};
    const bool leap=year%4==0 && (year%100!=0 || year%400==0);
    return day<=days[month-1]+(month==2 && leap) ? date : 0;
}
} // namespace

bool FeatureVisibilityOptions::operator==(const FeatureVisibilityOptions& o) const {
    return std::tie(useScamin,useSuperScamin,zoomModifier,showLights,date,marinerClasses)==
           std::tie(o.useScamin,o.useSuperScamin,o.zoomModifier,o.showLights,o.date,o.marinerClasses);
}
int FeatureVisibilityOptions::effectiveDate() const {
    return date ? date : dateNumber(localParts(std::time(nullptr)));
}
std::int64_t FeatureVisibilityOptions::effectiveDateKey() const {
    if (date) return std::int64_t(date)*4+1;
    const auto now=std::chrono::system_clock::now();
    const auto today=localParts(std::chrono::system_clock::to_time_t(now));
    const auto number=dateNumber(today);
    // 缓存本地午夜，避免缩放和平移反复转换两个本地日期。
    struct Boundaries { int day=0; std::time_t yesterdayEnd=0,todayEnd=0; };
    thread_local Boundaries bounds;
    if (bounds.day!=number) {
        auto yesterday=today;
        --yesterday.tm_mday; yesterday.tm_hour=yesterday.tm_min=yesterday.tm_sec=0; yesterday.tm_isdst=-1;
        bounds={number,std::mktime(&yesterday)+86400,localDate(number,0)+86400};
    }
    return std::int64_t(number)*4+(now>std::chrono::system_clock::from_time_t(bounds.yesterdayEnd))+
           (now>std::chrono::system_clock::from_time_t(bounds.todayEnd));
}
FeaturePeriod FeaturePeriod::from(const FeatureInfo& f) {
    FeaturePeriod period;
    period.start=absoluteDate(f.attribute("DATSTA"));
    for (const auto name:{"DATEND","PEREND"}) {
        const auto end=absoluteDate(f.attribute(name));
        if (end && (!period.end || end<period.end)) period.end=end;
    }
    return period;
}
bool FeaturePeriod::allows(const FeatureVisibilityOptions& options) const {
    if (!start && !end) return true;
    const int today=options.effectiveDate();
    if (start && today<start) return false;
    if (!end) return true;
    if (options.date || today<end) return today<=end;
    // 固定版以本地午夜加实际 24 小时，换夏令时的日期末尾可能早/晚一小时。
    const auto midnight=localDate(end,0);
    if (!midnight) return today<=end; // Windows 对 1970 年以前的本地时间没有 time_t 表示。
    return std::chrono::system_clock::now()<=std::chrono::system_clock::from_time_t(midnight+86400);
}

double featureScale(const DepthDisplaySettings& d,std::string_view kind,int tableCategory,int priority,
                    int category,int scamin,double denominator,int compilationScale,bool firstAreaColor) {
    if (!d.showsAnchorClass(kind) || (kind=="M_QUAL" && !d.showQuality) || (kind=="LIGHTS" && !d.visibility.showLights)) return 0;
    // 线状 DEPARE 的行是 Other；不像 DEPCNT，它在 S57Chart 中没有 category_mutable 标记。
    // Base/Standard 的 SetLineFeaturePriority 和初次 ObjectRenderCheckRules 都不会为它运行 DEPCNT02。
    if (kind=="DEPARE" && tableCategory==2 && d.displayCategory<2) return 0;
    if (kind=="SOUNDG" && (!d.showSoundings ||
        (d.visibility.useScamin && denominator>(scamin>0 ? scamin : 100000002)))) return 0;
    std::array<char,7> name{};
    kind.copy(name.data(),6);
    Context chart{double(compilationScale)};
    Object obj{category,0,scamin>0 ? scamin : 100000002,-1,name.data(),&chart};
    Rule first{firstAreaColor ? RUL_ARE_CO : 0};
    Lookup lup{name.data(),tableCategory,priority,&first};
    ObjRazRules rules{&obj,&lup};
    OBJLElement objl{d.displayCategory==3 && ((kind=="M_QUAL" && d.showQuality) ||
                     d.visibility.marinerClasses.find(kind)!=d.visibility.marinerClasses.end())};
    CategoryCheck check{1,d.displayCategory,d.visibility.zoomModifier,d.showMeta,d.showQuality,
                        d.showSoundings,d.visibility.useScamin,d.visibility.useSuperScamin,{denominator},&objl};
    return check.ObjectRenderCheckCat(&rules) ? check.g_scaminScale : 0;
}
} // namespace enc
