// SPDX-License-Identifier: GPL-2.0-or-later
// Diagnostic OpenCPN plugin. Build against the reference application's plugin API.
// OVERLAY_CHARTS runs after S-57 text and before own-ship, compass and GUI.
#define DECL_EXP __declspec(dllimport)
#include "ocpn_plugin.h"
#include "windows_font_smoothing.h"
#include <wx/geometry.h>
#include <wx/dcscreen.h>
#include <windows.h>
#include <GL/gl.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <vector>

namespace fs = std::filesystem;

class ReferenceCapture final : public opencpn_plugin_118 {
public:
    using opencpn_plugin_118::opencpn_plugin_118;
    int Init() override { return WANTS_OPENGL_OVERLAY_CALLBACK | WANTS_PLUGIN_MESSAGING; }
    int GetAPIVersionMajor() override { return 1; }
    int GetAPIVersionMinor() override { return 18; }
    int GetPlugInVersionMajor() override { return 1; }
    int GetPlugInVersionMinor() override { return 0; }
    wxString GetCommonName() override { return "ENC Reference Capture"; }
    wxString GetShortDescription() override { return "Read the live chart framebuffer"; }
    wxString GetLongDescription() override { return GetShortDescription(); }

    // 保存上游广播的有效 S52 设置；安全水深的读数独立于配置文件中的等深线。
    void SetPluginMessage(wxString& id, wxString& body) override {
        const auto path = _wgetenv(L"ENC_CAPTURE_DIR");
        if (path && id == "OpenCPN Config" && body.Contains("OpenCPN S52PLIB Safety Depth")) {
            std::ofstream state(fs::path(path) / "mariner.json");
            state << body.utf8_string();
        }
    }

    bool RenderGLOverlayMultiCanvas(wxGLContext*, PlugIn_ViewPort* vp, int canvas, int priority) override {
        const auto path = _wgetenv(L"ENC_CAPTURE_DIR");
        if (canvas != 0 || priority != OVERLAY_CHARTS || !path) return false;
        const fs::path output(path);
        if (!fs::exists(output / "request")) return false;
        GLint viewport[4], alignment, readBuffer, samples = 0;
        glGetIntegerv(GL_VIEWPORT, viewport);
        glGetIntegerv(GL_PACK_ALIGNMENT, &alignment);
        glGetIntegerv(GL_READ_BUFFER, &readBuffer);
        glGetIntegerv(0x80A9 /* GL_SAMPLES */, &samples);
        // 帧缓冲的通道位数决定文字混合后的量化，PNG 读回的位数单独由 GL_UNSIGNED_BYTE 决定。
        GLint colorBits[4]{};
        glGetIntegerv(GL_RED_BITS, colorBits);
        glGetIntegerv(GL_GREEN_BITS, colorBits + 1);
        glGetIntegerv(GL_BLUE_BITS, colorBits + 2);
        glGetIntegerv(GL_ALPHA_BITS, colorBits + 3);
        const int width = vp->pix_width, height = vp->pix_height;
        if (width < 1 || height < 1 || viewport[2] != width || viewport[3] != height)
            return false;
        const size_t stride = static_cast<size_t>(width) * 3;
        std::vector<unsigned char> rgb(stride * height);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(viewport[0], viewport[1], width, height, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        glPixelStorei(GL_PACK_ALIGNMENT, alignment);
        std::ofstream ppm(output / "frame.ppm", std::ios::binary);
        ppm << "P6\n" << width << " " << height << "\n255\n";
        for (int y = height - 1; y >= 0; --y)
            ppm.write(reinterpret_cast<const char*>(rgb.data() + stride * y), stride);
        ppm.close();

        wxPoint2DDouble center;
        GetDoubleCanvasPixLL(vp, &center, vp->clat, vp->clon);
        const HDC dc = wglGetCurrentDC();
        const HWND window = WindowFromDC(dc);
        RECT client{};
        GetClientRect(window, &client);
        const UINT dpi = GetDpiForWindow(window);
        DEVMODEW monitor{};
        monitor.dmSize = sizeof(monitor);
        if (!EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &monitor)) return false;
        auto* canvasWindow = GetOCPNCanvasWindow();
        const auto contentScale = canvasWindow->GetContentScaleFactor();
        const auto dip = canvasWindow->ToDIP(100) / 100.0;
        wxScreenDC screen;
        int specWidth, specHeight, wkWidth, wkHeight, wkDescent;
        auto* specFont = FindOrCreateFont_PlugIn(10, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL);
        auto* configured = GetOCPNScaledFont_PlugIn("ChartTexts", 9);
        auto* wk = FindOrCreateFont_PlugIn(std::max(1, int(11 / dip / contentScale)), wxFONTFAMILY_SWISS,
                                           wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL, false, configured->GetFaceName());
        screen.GetTextExtent("X", &specWidth, &specHeight, nullptr, nullptr, specFont);
        screen.GetTextExtent("Wk", &wkWidth, &wkHeight, &wkDescent, nullptr, wk);
        std::ofstream meta(output / "frame.json");
        meta << std::setprecision(17)
             << "{\"width\":" << width << ",\"height\":" << height
             << ",\"centerLon\":" << vp->clon << ",\"centerLat\":" << vp->clat
             << ",\"centerX\":" << center.m_x << ",\"centerY\":" << center.m_y
             << ",\"viewScalePpm\":" << vp->view_scale_ppm << ",\"scaleDenominator\":" << vp->chart_scale
             << ",\"projectionType\":" << vp->m_projection_type << ",\"rotation\":" << vp->rotation
             << ",\"skew\":" << vp->skew << ",\"quilt\":" << int(vp->b_quilt)
             << ",\"windowDpi\":" << dpi << ",\"deviceCapsDpiX\":" << GetDeviceCaps(dc, LOGPIXELSX)
             << ",\"deviceCapsDpiY\":" << GetDeviceCaps(dc, LOGPIXELSY)
             << ",\"clientWidth\":" << client.right << ",\"clientHeight\":" << client.bottom
             << ",\"wxContentScaleFactor\":" << contentScale << ",\"wxDpiScaleFactor\":" << dip
             << ",\"wxToDip100\":" << canvasWindow->ToDIP(100)
             << ",\"displayWidthMM\":" << PlugInGetDisplaySizeMM()
             << ",\"monitorWidthPixels\":" << monitor.dmPelsWidth
             << ",\"chartScaleFactor\":" << GetOCPNChartScaleFactor_Plugin()
             << ",\"appColorScheme\":" << int(GetAppColorScheme())
             << ",\"marinerSafetyContour\":" << PI_GetPLIBMarinerSafetyContour()
             << ",\"windowsFontSmoothing\":" << enc::reference::windowsFontSmoothingJson()
             << ",\"chartFont\":\"" << configured->GetFaceName().utf8_string()
             << "\",\"specXWidth\":" << specWidth << ",\"specXHeight\":" << specHeight
             << ",\"probeWkPointSize\":" << wk->GetPointSize() << ",\"probeWkWidth\":" << wkWidth
             << ",\"probeWkHeight\":" << wkHeight << ",\"probeWkDescent\":" << wkDescent
             << ",\"colorBits\":[" << colorBits[0] << ',' << colorBits[1] << ',' << colorBits[2] << ',' << colorBits[3] << ']'
             << ",\"samples\":" << samples << ",\"readBuffer\":" << readBuffer << ",\"renderer\":\"" << glGetString(GL_RENDERER)
             << "\",\"glVersion\":\"" << glGetString(GL_VERSION) << "\",\"controlPoints\":[";
        const wxPoint points[] = {{0, 0}, {width - 1, 0}, {0, height - 1}, {width - 1, height - 1}};
        for (unsigned int i = 0; i < 4; ++i) {
            double lat, lon;
            GetCanvasLLPix(vp, points[i], &lat, &lon);
            if (i) meta << ",";
            meta << "{\"x\":" << points[i].x << ",\"y\":" << points[i].y
                 << ",\"lon\":" << lon << ",\"lat\":" << lat << "}";
        }
        meta << "]}\n";
        meta.close();
        if (ppm && meta) fs::remove(output / "request");
        return false;
    }
};

extern "C" __declspec(dllexport) opencpn_plugin* create_pi(void* manager) {
    return new ReferenceCapture(manager);
}

extern "C" __declspec(dllexport) void destroy_pi(opencpn_plugin* plugin) {
    delete plugin;
}
