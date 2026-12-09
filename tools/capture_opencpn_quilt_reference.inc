// SPDX-License-Identifier: GPL-2.0-or-later
// 只编入临时的固定版 OpenCPN。Render 完成后从原版 Quilt 读取可见区域及点位置，输出纯数值。
#include <filesystem>
#include <fstream>
#include <iomanip>

static void CaptureEncQuilt(ChartCanvas *canvas) {
    const auto *env = _wgetenv(L"ENC_QUILT_OBSERVER");
    if (!env || !canvas || !ChartData || !ChartData->IsValid() || !canvas->m_pQuilt) return;
    const std::filesystem::path path(env);
    if (!std::filesystem::exists(path / "request")) return;
    std::ifstream input(path / "request");
    std::string mode;
    double lat, lon, scale;
    if (!(input >> mode >> lat >> lon >> scale)) return;
    if (mode == "pan" || mode == "zoom") {
        input.close();
        std::filesystem::remove(path / "request");
        canvas->CallAfter([canvas, mode, lat, lon, scale] {
            if (mode == "pan") canvas->SetViewPoint(lat,lon);
            else if (canvas->GetVP().chart_scale>0) canvas->ZoomCanvasSimple(canvas->GetVP().chart_scale/scale);
            canvas->Refresh(false);
        });
        return;
    }
    auto& vp=canvas->GetVP();
    auto* quilt=canvas->m_pQuilt;
    const int ref=canvas->GetQuiltReferenceChartIndex();
    if (!vp.IsValid() || !vp.b_quilt || ref<0 || ref>=ChartData->GetChartTableEntries()) return;
    const auto cell=[](int index) {
        return std::string(wxFileName(ChartData->GetChartTableEntry(index).GetFullPath()).GetName().utf8_str());
    };
    const auto p=vp.GetDoublePixFromLL(vp.clat,vp.clon);
    const auto q=vp.GetDoublePixFromLL(vp.clat,vp.clon+1.);
    std::ofstream out(path / "frame.tmp");
    out<<std::setprecision(17)<<"viewport "<<vp.clat<<" "<<vp.clon<<" "<<vp.pix_width<<" "<<vp.pix_height
       <<" "<<vp.view_scale_ppm<<" "<<vp.chart_scale<<" "<<canvas->GetCanvasScaleFactor()/1000.
       <<" "<<std::hypot(q.m_x-p.m_x,q.m_y-p.m_y)*360.<<" "<<cell(ref)<<"\n";
    const auto screen=vp.GetLLRegion(OCPNRegion(0,0,vp.pix_width,vp.pix_height));
    for (auto* chart=quilt->GetFirstChart(); chart; chart=quilt->GetNextChart()) {
        auto* patch=quilt->GetCurrentPatch();
        if (!patch || !patch->b_Valid || patch->b_overlay) continue;
        auto visible=patch->ActiveRegion;
        visible.Intersect(screen);
        if (!visible.Empty()) out<<"visible "<<cell(patch->dbIndex)<<"\n";
    }
    std::string id;
    while (input>>id>>lat>>lon) {
        const auto pixel=vp.GetPixFromLL(lat,lon);
        double actualLat,actualLon;
        vp.GetLLFromPix(pixel,&actualLat,&actualLon);
        const bool on=pixel.x>=0 && pixel.y>=0 && pixel.x<vp.pix_width && pixel.y<vp.pix_height;
        auto* owner=on ? quilt->GetChartAtPix(vp,pixel) : nullptr;
        out<<"control "<<id<<" "<<lat<<" "<<lon<<" "<<pixel.x<<" "<<pixel.y<<" "<<actualLat<<" "<<actualLon<<" "
           <<(owner ? std::string(wxFileName(owner->GetFullPath()).GetName().utf8_str()) : on ? "none" : "outside")<<"\n";
    }
    input.close();out.close();
    std::filesystem::remove(path/"request");
    std::filesystem::rename(path/"frame.tmp",path/"frame");
}
