// 在固定测试相机中执行原版 SetPointGeometry、ResetPointBBoxes、ObjectRenderCheckPos 及 BBObj 写回。
struct ViewPort { double view_scale_ppm; };
struct Point { double m_x,m_y; };
struct Rect { double x,y,width,height; };
struct s57chart {
    ObjRazRules* razRules[PRIO_NUM][2]{};
    void ResetPointBBoxes(const ViewPort&,const ViewPort&);
};
// 只提供零旋转球面墨卡托相机的逆变换，传入像素和度数取自每行原版测试输入。
struct s52plib {
    double center=0,width=0,pixels=0;
    static constexpr double degrees=180./3.14159265358979323846;
    LLBBox viewport;
    const LLBBox& GetBBox(){return viewport;}
    bool ObjectRenderCheckPos(ObjRazRules*);
    void arc(ObjRazRules*,Point,float);
    void text(ObjRazRules*,Rect);
    void bitmap(ObjRazRules*,Point,int,int,int,int);
    void GetPixPointSingle(int x,int y,double* lat,double* lon) {
        *lon=center+(x-width*.5)*360./pixels;
        if (*lon>180.) *lon-=360.; else if (*lon< -180.) *lon+=360.;
        *lat=std::atan(std::sinh((100.-y)*360./(pixels*degrees)))*degrees;
    }
    void GetPixPointSingleNoRotate(int x,int y,double* lat,double* lon){GetPixPointSingle(x,y,lat,lon);}
};
#define wxMin(a,b) ((a)<(b)?(a):(b))
#define wxMax(a,b) ((a)>(b)?(a):(b))
#include "upstream_light_bounds.inc"
#undef wxMin
#undef wxMax

// 实际执行绘制指令。字体输入是确定性的 90×14 像素碰撞框，另由 Qt 实体字体的边缘测试覆盖。
int boundsTrace(const std::string& shape) {
    S57Obj obj;
    const double longitude=shape=="dateline" ? 179.7 : 10.;
    obj.m_lon=longitude;
    obj.attributes={{"COLOUR","3"},{"LITCHR","2"}};
    if (shape=="sector" || shape=="dateline"){obj.attributes["SECTR1"]="0";obj.attributes["SECTR2"]="90";}
    if (shape=="raster") obj.attributes["CATLIT"]="9";
    if (shape=="vector") obj.attributes["CATLIT"]="8";
    obj.initial();
    ObjRazRules record{&obj};
    s57chart chart; chart.razRules[0][0]=&record;
    s52plib graphics;
    struct Frame {double center,width,pixels;int style;};
    const Frame frames[]={{10.00265,200,36000,0},{10.92265,10,36000,1},{10.92265,10,72000,1},
                          {10.92265,10,144000,0},{10.00265,201,144000,0},{10.00265,200,72000,1}};
    double previous=0;
    int style=0;
    std::string commands;
    std::cout<<std::setprecision(14);
    for (auto f:frames) {
        if (previous && (style!=f.style || previous!=f.pixels))
            chart.ResetPointBBoxes({previous},{f.pixels});
        if (style!=f.style) commands.clear();
        previous=f.pixels;style=f.style;
        f.center+=longitude-10.;
        graphics.center=f.center; graphics.width=f.width; graphics.pixels=f.pixels;
        double south,west,north,east;
        graphics.GetPixPointSingle(0,200,&south,&west);
        graphics.GetPixPointSingle(int(f.width),0,&north,&east);
        if (west>east) east+=360.;
        graphics.viewport.Set(south,west,north,east);
        const bool eligible=graphics.ObjectRenderCheckPos(&record);
        if (eligible) {
            if (commands.empty()) {
                char* result=static_cast<char*>(LIGHTS05(&record));
                commands=result;std::free(result);
                commands.erase(commands.find_last_not_of(char(31))+1);
            }
            Point anchor{(longitude-f.center)*f.pixels/360.+int(f.width)/2,100};
            if (commands.find(";CA(")==0) graphics.arc(&record,anchor,40);
            if (commands.find(";SY(LIGHTS81)")==0) graphics.bitmap(&record,anchor,6,4,12,9);
            if (shape!="flare" && commands.find(";TX(")!=std::string::npos)
                graphics.text(&record,{anchor.m_x+8,anchor.m_y-14,90,14});
        }
        const auto& b=obj.BBObj;
        std::cout<<shape<<'\t'<<f.center<<'\t'<<f.width<<'\t'<<f.pixels<<'\t'<<style<<'\t'<<eligible<<'\t'<<b.GetValid()
            <<'\t'<<b.GetMinLon()-longitude<<'\t'<<b.GetMinLat()<<'\t'<<b.GetMaxLon()-longitude<<'\t'<<b.GetMaxLat()<<'\t'<<commands<<'\n';
    }
    return 0;
}
