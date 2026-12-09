// 重放实际沿岸图到港区接缝的往返与连续拖动，分别记录准备、提交及 GPU 完成时间。
#include "native_quilt_host.h"
#include "route_memory.h"
#include "../sdk/gl/frame_profile.h"
#include <enc/qt/native_resources.h>
#include <enc/qt/native_sounding_font.h>
#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <iostream>

namespace {
using namespace enc::reference::quilt;
// 按最近排名给出单次进程内连续 64 个相机更新的中位数和 P95。
QJsonObject times(std::vector<double> ms) {
    std::sort(ms.begin(),ms.end());
    return {{"p50",ms[std::size_t(std::ceil(ms.size()*.5))-1]},
            {"p95",ms[std::size_t(std::ceil(ms.size()*.95))-1]},{"max",ms.back()}};
}
// 复用 PC 多图幅路径的比例尺、画布和水平拖动距离，直接等待宿主 GL 完成。
QJsonObject replay(const QString& dir) {
    const QSize size(886,430);
    constexpr double dpi=192;
    Host host(size,dpi);
    host.display={}; // 完整路线同时启用宿主文字和普通测深。
    host.label=enc::qt::nativeWreckLabel(dpi,1,enc::ColorScheme::Day);
    const auto glVersion=reinterpret_cast<const char*>(host.ctx.functions()->glGetString(GL_VERSION));
    const auto renderer=reinterpret_cast<const char*>(host.ctx.functions()->glGetString(GL_RENDERER));
    QElapsedTimer timer; timer.start();
    const auto now=[&] {return timer.nsecsElapsed()*1.e-6;};
    auto catalog=enc::readCatalog(std::filesystem::u8path(dir.toUtf8().constData()));
    if (!catalog.errors.empty() || catalog.cells.size()!=3) throw std::runtime_error("Expected three NOAA cells");
    enc::gl::ChartQuiltLayer quilt(std::move(catalog));
    quilt.setTextRasterizer(enc::qt::nativeChartText);
    quilt.setSoundingFontProvider(enc::qt::nativeSoundingFont);
    host.attach(quilt);
    const auto overview=view(seam,120000,size,dpi),harbor=view(seam,20000,size,dpi);
    std::vector<double> prep,send,complete;
    std::shared_ptr<const enc::gl::ChartQuiltFrame> frame;
    const auto draw=[&](const enc::gl::ChartBaseView& v) {
        const auto begin=now();
        frame=quilt.prepare(v);
        if (!frame || !frame->errors().empty()) throw std::runtime_error("Could not prepare quilt camera");
        const auto ready=now();
        host.draw(quilt,frame);
        const auto submitted=now();
        host.ctx.functions()->glFinish();
        prep.push_back(ready-begin); send.push_back(submitted-begin); complete.push_back(now()-begin);
    };
    QJsonArray stops,decodes,stopDetails;
    const bool profiling=qEnvironmentVariableIsSet("ENC_NATIVE_PROFILE");
    enc::gl::profile::Totals stages{};
    for (const auto& v:{overview,harbor,overview,harbor}) {
        stages={};
        if (profiling) enc::gl::profile::active=&stages;
        const double start=stops.isEmpty()?0.:now();
        draw(v);
        stops.append(now()-start);
        enc::gl::profile::active=nullptr;
        // 停靠计时结束后读取快照，保留原有计时边界和每轮一次的缓存刷新。
        const auto cache=quilt.cacheStats();
        decodes.append(qint64(cache.decodes));
        QJsonObject stop{{"prepare_ms",prep.back()},{"submit_ms",send.back()},{"complete_ms",complete.back()},
                         {"decodes",qint64(cache.decodes)},{"compiled_layers",qint64(cache.preparedLayers)},
                         {"cache_hits",qint64(cache.hits)},{"cache_evictions",qint64(cache.evictions)},
                         {"cached_sources",qint64(cache.entries)},{"cached_layers",qint64(cache.compiledEntries)},
                         {"cache_bytes",qint64(cache.bytes)}};
        if (profiling) {
            QJsonObject durations;
            for (std::size_t i=0;i<stages.size();++i) durations[enc::gl::profile::names[i]]=stages[i].ms;
            stop["stage_ms"]=durations;
        }
        stopDetails.append(stop);
    }
    if (decodes!=QJsonArray{1,3,3,3}) throw std::runtime_error("Unexpected chart decodes along the route");
    const auto first=host.target->toImage();
    prep.clear(); send.clear(); complete.clear();
    stages={};
    std::vector<enc::gl::profile::Totals> trace;
    if (profiling) enc::gl::profile::active=&stages;
    for (int step=1;step<=64;++step) {
        const int shift=step<=16?step:step<=48?32-step:step-64;
        auto v=harbor;
        v.centerX+=double(shift)*v.width/(16.*3.*v.worldPixels);
        draw(v);
        if (enc::gl::profile::active) trace.push_back(stages);
    }
    enc::gl::profile::active=nullptr;
    if (first!=host.target->toImage() || quilt.cacheStats().decodes!=3 || enc::residentDatasetCount()!=0)
        throw std::runtime_error("Native quilt round trip changed output or reopened a chart");
    if (auto error=host.ctx.functions()->glGetError())
        throw std::runtime_error("Native quilt route GL error "+std::to_string(error));
    const auto stats=quilt.cacheStats();
    quilt.release();
    QJsonObject result{{"renderer",renderer},{"gl",glVersion},{"window",QJsonArray{size.width(),size.height()}},{"dpi",dpi},
            {"stops_ms",stops},{"stop_details",stopDetails},{"decodes",decodes},{"moving_frames",int(prep.size())},{"prepare_ms",times(prep)},
            {"submit_ms",times(send)},{"complete_ms",times(complete)},{"cache_bytes",qint64(stats.bytes)},
            {"cache_hits",qint64(stats.hits)},{"compiled_layers",qint64(stats.preparedLayers)},
            {"cached_layers",qint64(stats.compiledEntries)},{"cached_sources",qint64(stats.entries)},
            {"cache_evictions",qint64(stats.evictions)},{"source_datasets_at_end",qint64(enc::residentDatasetCount())}};
    recordPeakWorkingSet(result);
    const auto glyphs=enc::qt::nativeGlyphCacheStats();
    result["glyph_cache"]=QJsonObject{{"bytes",qint64(glyphs.bytes)},{"budget_bytes",qint64(glyphs.budgetBytes)},
                                      {"entries",qint64(glyphs.entries)},{"evictions",qint64(glyphs.evictions)}};
    if (profiling) {
        QJsonObject report;
        for (std::size_t stage=0;stage<stages.size();++stage)
            report[enc::gl::profile::names[stage]]=QJsonObject{{"ms_per_frame",stages[stage].ms/complete.size()},
                                                               {"calls",qint64(stages[stage].calls)}};
        result["profile"]=report;
        std::vector<std::size_t> order;
        for (std::size_t i=0;i<complete.size();++i) order.push_back(i);
        std::partial_sort(order.begin(),order.begin()+5,order.end(),[&](auto a,auto b){return complete[a]>complete[b];});
        QJsonArray worst;
        for (std::size_t i=0;i<5;++i) {
            const auto frameIndex=order[i];
            QJsonObject item{{"step",int(frameIndex+1)},{"prepare_ms",prep[frameIndex]},
                             {"submit_ms",send[frameIndex]},{"complete_ms",complete[frameIndex]}};
            for (std::size_t s=0;s<stages.size();++s)
                item[enc::gl::profile::names[s]]=trace[frameIndex][s].ms-(frameIndex?trace[frameIndex-1][s].ms:0.);
            worst.push_back(item);
        }
        result["slowest_frames"]=worst;
    }
    return result;
}
}

int main(int argc,char** argv) {
    const bool es=argc==3 && std::string(argv[2])=="--es";
    if (argc!=2 && !es) { std::cerr<<"Usage: native_quilt_probe three-chart-directory [--es]\n"; return 2; }
    QCoreApplication::setAttribute(es?Qt::AA_UseOpenGLES:Qt::AA_UseDesktopOpenGL);
    QApplication app(argc,argv);
    try {
        const auto result=replay(app.arguments()[1]);
        std::cout<<QJsonDocument(result).toJson(QJsonDocument::Compact).constData()<<'\n';
    } catch(const std::exception& exc) { std::cerr<<exc.what()<<'\n'; return 2; }
    return 0;
}
