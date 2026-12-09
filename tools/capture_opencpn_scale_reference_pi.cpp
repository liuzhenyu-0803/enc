// SPDX-License-Identifier: GPL-2.0-or-later
// 仅供独立验收的原版进程插件。同一帧中只读三个 GL 阶段，不提交绘制命令。
#define DECL_EXP __declspec(dllimport)
#include "ocpn_plugin.h"
#include <wx/dcclient.h>
#include <wx/geometry.h>
#include <windows.h>
#include <GL/gl.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <vector>

namespace fs = std::filesystem;

class ScaleProbe final : public opencpn_plugin_118 {
public:
    using opencpn_plugin_118::opencpn_plugin_118;
    int Init() override { return WANTS_OPENGL_OVERLAY_CALLBACK | WANTS_PLUGIN_MESSAGING; }
    int GetAPIVersionMajor() override { return 1; }
    int GetAPIVersionMinor() override { return 18; }
    int GetPlugInVersionMajor() override { return 1; }
    int GetPlugInVersionMinor() override { return 0; }
    wxString GetCommonName() override { return "ENC scale reference"; }
    wxString GetShortDescription() override { return "Read chart and emboss framebuffers"; }
    wxString GetLongDescription() override { return GetShortDescription(); }

    void SetPluginMessage(wxString& id, wxString& body) override {
        const auto path = _wgetenv(L"ENC_CAPTURE_DIR");
        if (path && id == "OpenCPN Config" && body.Contains("OpenCPN S52PLIB MetaDisplay"))
            std::ofstream(fs::path(path) / "config.json") << body.utf8_string();
    }

    bool RenderGLOverlayMultiCanvas(wxGLContext*, PlugIn_ViewPort* vp, int canvas, int stage) override {
        const auto path = _wgetenv(L"ENC_CAPTURE_DIR");
        if (!path || canvas != 0) return false;
        const fs::path out(path);
        if (!fs::exists(out / "request")) return false;
        if (stage != OVERLAY_CHARTS && stage != OVERLAY_OVER_SHIPS && stage != OVERLAY_OVER_EMBOSS)
            return false;
        GLint viewport[4], alignment;
        glGetIntegerv(GL_VIEWPORT, viewport);
        if (viewport[2] != vp->pix_width || viewport[3] != vp->pix_height) return false;
        const int w = viewport[2];
        const int h = stage == OVERLAY_CHARTS ? viewport[3] : std::min(128, viewport[3]);
        const int stride = w * 3;
        std::vector<unsigned char> rgb(stride * h);
        glGetIntegerv(GL_PACK_ALIGNMENT, &alignment);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(viewport[0], viewport[1] + viewport[3] - h, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        glPixelStorei(GL_PACK_ALIGNMENT, alignment);
        const auto file = stage == OVERLAY_CHARTS ? "chart.ppm" :
                          stage == OVERLAY_OVER_SHIPS ? "before.ppm" : "after.ppm";
        std::ofstream image(out / file, std::ios::binary);
        image << "P6\n" << w << " " << h << "\n255\n";
        for (int y = h - 1; y >= 0; --y)
            image.write(reinterpret_cast<const char*>(rgb.data() + stride * y), stride);
        image.close();
        if (stage == OVERLAY_OVER_EMBOSS && image) {
            const auto font = OCPNGetFont("Dialog", 0);
            const wxRect toolbar = GetMasterToolbarRect();
            wxPoint2DDouble center;
            GetDoubleCanvasPixLL(vp, &center, vp->clat, vp->clon);
            const auto canvasWindow = GetOCPNCanvasWindow();
            DEVMODEW monitor{};
            monitor.dmSize = sizeof(monitor);
            if (!EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &monitor)) return false;
            GLint bits[4]{};
            glGetIntegerv(GL_RED_BITS, &bits[0]);
            glGetIntegerv(GL_GREEN_BITS, &bits[1]);
            glGetIntegerv(GL_BLUE_BITS, &bits[2]);
            glGetIntegerv(GL_ALPHA_BITS, &bits[3]);
            wxClientDC dc(GetOCPNCanvasWindow());
            wxFont embossed = *font;
            embossed.SetPointSize(40);
            embossed.SetWeight(wxFONTWEIGHT_BOLD);
            dc.SetFont(embossed);
            int width, height;
            dc.GetTextExtent("OverZoom", &width, &height);
            while (embossed.GetPointSize() > 10 && (width > 500 || height > 100)) {
                embossed.SetPointSize(embossed.GetPointSize() - 1);
                dc.SetFont(embossed);
                dc.GetTextExtent("OverZoom", &width, &height);
            }
            std::ofstream meta(out / "camera.json");
            meta << std::setprecision(17) << "{\"scaleDenominator\":" << vp->chart_scale
                 << ",\"viewScalePpm\":" << vp->view_scale_ppm << ",\"centerLat\":" << vp->clat
                 << ",\"centerLon\":" << vp->clon << ",\"quilt\":" << int(vp->b_quilt)
                 << ",\"centerX\":" << center.m_x << ",\"centerY\":" << center.m_y
                 << ",\"projectionType\":" << vp->m_projection_type << ",\"rotation\":" << vp->rotation << ",\"skew\":" << vp->skew
                 << ",\"displayWidthMM\":" << PlugInGetDisplaySizeMM() << ",\"monitorWidthPixels\":" << monitor.dmPelsWidth
                 << ",\"windowDpi\":" << GetDpiForWindow(WindowFromDC(wglGetCurrentDC()))
                 << ",\"deviceCapsDpiX\":" << GetDeviceCaps(wglGetCurrentDC(), LOGPIXELSX)
                 << ",\"deviceCapsDpiY\":" << GetDeviceCaps(wglGetCurrentDC(), LOGPIXELSY)
                 << ",\"wxContentScaleFactor\":" << canvasWindow->GetContentScaleFactor()
                 << ",\"wxDpiScaleFactor\":" << canvasWindow->ToDIP(100) / 100.
                 << ",\"colorBits\":[" << bits[0] << "," << bits[1] << "," << bits[2] << "," << bits[3] << "]"
                 << ",\"width\":" << vp->pix_width << ",\"height\":" << vp->pix_height
                 << ",\"toolbarRect\":[" << toolbar.x << "," << toolbar.y << "," << toolbar.width << "," << toolbar.height << "]"
                 << ",\"style\":" << std::quoted(std::string(GetActiveStyleName().utf8_string()))
                 << ",\"dialogFont\":" << std::quoted(std::string(font->GetFaceName().utf8_string()))
                 << ",\"dialogPointSize\":" << font->GetPointSize()
                 << ",\"dialogBasedEmbossPointSize\":" << embossed.GetPointSize()
                 << ",\"dialogBasedExtent\":[" << width << "," << height << "],\"controlPoints\":[";
            const wxPoint corners[] = {{0, 0}, {w - 1, 0}, {0, vp->pix_height - 1}, {w - 1, vp->pix_height - 1}};
            for (size_t i = 0; i < 4; ++i) {
                double lat, lon;
                GetCanvasLLPix(vp, corners[i], &lat, &lon);
                if (i) meta << ",";
                meta << "{\"x\":" << corners[i].x << ",\"y\":" << corners[i].y << ",\"lon\":" << lon << ",\"lat\":" << lat << "}";
            }
            meta << "]}\n";
            meta.close();
            if (meta && fs::exists(out / "chart.ppm") && fs::exists(out / "before.ppm"))
                fs::remove(out / "request");
        }
        return false;
    }
};

extern "C" __declspec(dllexport) opencpn_plugin* create_pi(void* manager) { return new ScaleProbe(manager); }
extern "C" __declspec(dllexport) void destroy_pi(opencpn_plugin* plugin) { delete plugin; }
