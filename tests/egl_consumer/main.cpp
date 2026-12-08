// 使用真实的 EGL pbuffer 重放 NOAA 海图，同时检查底图留白、按实际笔迹拾取和上下文重建。
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <enc/gl/chart_quilt_layer.h>
#include <enc/gl/map_camera.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
constexpr int width=768,height=512;
constexpr std::array<double,2> anchorPixel{280.,345.};
using Pixel=std::array<std::uint8_t,4>;
using Image=std::vector<Pixel>;

// 失败时返回给调用进程明确诊断，便于自动化区分资源、上下文和制图失败。
void require(bool value,const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

// 宿主独占 EGL 资源，可在原显示连接上创建全新的上下文和颜色缓冲。
struct EglHost {
    EGLDisplay display=EGL_NO_DISPLAY;
    EGLConfig config{};
    EGLSurface surface=EGL_NO_SURFACE;
    EGLContext context=EGL_NO_CONTEXT;
    // 选择非多采样、含完整 alpha 的颜色缓冲。创建 ES3 上下文后检查真实 API。
    void initialize() {
        display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        require(display!=EGL_NO_DISPLAY && eglInitialize(display,nullptr,nullptr),"eglInitialize failed");
        require(eglBindAPI(EGL_OPENGL_ES_API),"Cannot bind OpenGL ES");
        const EGLint attrs[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,
            EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_SAMPLES,0,EGL_NONE};
        EGLint count=0;
        require(eglChooseConfig(display,attrs,&config,1,&count) && count==1,"Missing EGL RGBA config");
    }
    // 每次重建都配置相同大小及颜色格式，便于比较相同相机的所有像素。
    void create() {
        const EGLint contextAttrs[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
        const EGLint surfaceAttrs[]={EGL_WIDTH,width,EGL_HEIGHT,height,EGL_NONE};
        surface=eglCreatePbufferSurface(display,config,surfaceAttrs);
        require(surface!=EGL_NO_SURFACE,"Cannot create pbuffer");
        context=eglCreateContext(display,config,EGL_NO_CONTEXT,contextAttrs);
        require(context!=EGL_NO_CONTEXT,"Cannot create OpenGL ES 3 context");
        require(eglMakeCurrent(display,surface,surface,context),"Cannot activate EGL context");
        GLint major=0;
        glGetIntegerv(GL_MAJOR_VERSION,&major);
        require(major>=3,"Expected OpenGL ES 3");
        glViewport(0,0,width,height);
    }
    // 彻底销毁当前上下文及 pbuffer，同时保留 EGL 显示连接以模拟恢复。
    void destroy() {
        if (display==EGL_NO_DISPLAY) return;
        eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        if (context!=EGL_NO_CONTEXT) eglDestroyContext(display,context);
        if (surface!=EGL_NO_SURFACE) eglDestroySurface(display,surface);
        context=EGL_NO_CONTEXT;
        surface=EGL_NO_SURFACE;
    }
    ~EglHost() {
        destroy();
        if (display!=EGL_NO_DISPLAY) eglTerminate(display);
    }
};

// Windows ANGLE 的核心入口可能只从已加载的 GLES 库导出；先查询当前 EGL 上下文。
enc::gl::Proc resolve(const char* name) {
    auto proc=reinterpret_cast<enc::gl::Proc>(eglGetProcAddress(name));
#ifdef _WIN32
    if (!proc) proc=reinterpret_cast<enc::gl::Proc>(GetProcAddress(GetModuleHandleW(L"libGLESv2.dll"),name));
#endif
    return proc;
}

// 在宿主颜色上直接绘制，并读取原始 RGBA。文字和普通 SOUNDG 由其他独立对照覆盖。
Image draw(enc::gl::ChartQuiltLayer& layer,const std::shared_ptr<const enc::gl::ChartQuiltFrame>& frame,
           const std::shared_ptr<const enc::gl::HazardSymbols>& symbols,Pixel background) {
    glClearColor(background[0]/255.f,background[1]/255.f,background[2]/255.f,background[3]/255.f);
    glClear(GL_COLOR_BUFFER_BIT);
    enc::DepthDisplaySettings options;
    options.safetyContour=10; options.safetyDepth=10;
    options.showSoundings=false; options.textGroups.clear();
    options.displayPixelsPerMm=96./25.4; options.displayWidthMm=300.;
    constexpr std::array<int,4> clip{0,0,width,height};
    std::string error;
    const bool ok=layer.drawGraphics(frame,clip,options,enc::ColorScheme::Day,96.,symbols,nullptr,error);
    require(ok,error);
    layer.drawText(clip);
    Image image(width*height);
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,image.data());
    require(glGetError()==GL_NO_ERROR,"GLES error after drawing or reading pbuffer");
    return image;
}

// 海图标位来自原始经纬度；查找该标位附近真实画出的沉船笔迹，并核实独立的 S-57 属性。
void checkWreck(const enc::gl::ChartQuiltLayer& layer) {
    for(int radius=0;radius<=15;++radius)
        for(int y=-radius;y<=radius;++y)
            for(int x=-radius;x<=radius;++x) {
                if (std::max(std::abs(x),std::abs(y))!=radius) continue;
                for(const auto& hit:layer.featuresAt(anchorPixel[0]+x,anchorPixel[1]+y)) {
                    if (hit.cellId=="US5BALBA" && hit.feature.objectClass=="WRECKS" && hit.feature.recordId==352) {
                        require(hit.feature.attribute("VALSOU")=="3.1" && hit.feature.attribute("WATLEV")=="3",
                                "Wrong source attributes on WRECKS #352");
                        return;
                    }
                }
            }
    throw std::runtime_error("Did not pick WRECKS #352 at its projected chart location");
}
}

// 参数为仅含 US5BALBA 版次 6 及更新 1–3 的目录，以及固定版显示表与图集目录。
int main(int argc,char** argv) {
    try {
        require(argc==3,"Usage: enc_egl_consumer US5BALBA_DIRECTORY OPENCPN_S57DATA");
        auto catalog=enc::readCatalog(std::filesystem::u8path(argv[1]));
        require(catalog.errors.empty() && catalog.cells.size()==1,"Expected exactly one readable ENC");
        const auto& cell=catalog.cells.front();
        require(cell.id=="US5BALBA" && cell.edition==6 && cell.update==3,"Expected US5BALBA edition 6 update 3");
        enc::gl::ChartQuiltLayer layer(std::move(catalog));
        const auto camera=enc::gl::northUpMercatorView({-76.5779364,39.2159234},anchorPixel,width,height,15.,1.,96.,0.,0.);
        require(camera.has_value(),"Cannot convert Mercator camera");
        const auto frame=layer.prepare(*camera);
        require(frame && frame->matchesView(*camera) && frame->errors().empty() &&
                frame->visibleCells()==std::vector<std::string>{"US5BALBA"},"Unexpected prepared frame");
        auto symbols=std::make_shared<enc::gl::HazardSymbols>(
                enc::gl::HazardSymbols::load(std::filesystem::u8path(argv[2]),enc::ColorScheme::Day));
        EglHost host;
        host.initialize(); host.create();
        std::cout << glGetString(GL_VERSION) << " / " << glGetString(GL_RENDERER) << "\n";
        layer.initialize(resolve,true);
        constexpr Pixel transparent{0,0,0,0},base{21,41,79,255};
        const auto image=draw(layer,frame,symbols,transparent);
        const auto map=draw(layer,frame,symbols,base);
        // 在该相机下右上角位于 CATCOV 边界以东，同一像素在底图及透明目标都应透出。
        constexpr int outsideX=width-3,outsideY=5;
        const auto outside=(height-1-outsideY)*width+outsideX;
        require(image[outside]==transparent && map[outside]==base && layer.featuresAt(outsideX,outsideY).empty(),
                "Expected an untouched, unpickable pixel beyond the east coverage boundary");
        std::size_t empty=0,opaque=0,blended=0;
        for(std::size_t i=0;i<image.size();++i) {
            if(image[i]==transparent) {
                require(map[i]==base,"Chart changed host color outside ENC ink");
                ++empty;
            } else if(image[i][3]==255) {
                require(map[i]==image[i],"Opaque chart color depends on host background");
                ++opaque;
            } else if (image[i]!=map[i]) ++blended;
        }
        require(blended>0,"No translucent mark blended with the host background");
        require(empty>1000 && opaque>1000,"Expected both covered and uncovered parts of the pbuffer");
        checkWreck(layer);
        host.destroy();
        layer.contextLost();
        require(layer.featuresAt(anchorPixel[0],anchorPixel[1]).empty(),"Lost context kept old picking state");
        host.create(); layer.initialize(resolve,true);
        require(image==draw(layer,frame,symbols,transparent),"Recreated context changed RGBA pixels");
        checkWreck(layer);
        layer.release();
        std::cout << "US5BALBA ed6/up3, WRECKS #352 VALSOU=3.1 WATLEV=3; opaque=" << opaque
                  << ", blended=" << blended << ", untouched=" << empty << ", restored=" << image.size() << "\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
