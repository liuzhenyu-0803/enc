// 固定版 ObjectRenderCheckCat、ObjectRenderCheckDates 与 RenderMPS 的可执行边界。
#include <enc/depth_display.h>
#include <enc/feature_info.h>
#include <cmath>
#include <iostream>
#include <stdexcept>

int main() try {
    enc::DepthDisplaySettings d;
    const auto expect=[](bool ok,const char* branch) { if (!ok) throw std::runtime_error(branch); };
    const auto factor=[&](std::string_view name,int row,int priority,int effective,int min,double scale,bool ac=false) {
        return enc::featureScale(d,name,row,priority,effective,min,scale,10000,ac);
    };
    d.displayCategory=0;
    expect(factor("SOUNDG",2,6,2,1000,1000)==1,"SOUNDG overrides base display category");
    d.visibility.zoomModifier=5;
    expect(factor("SOUNDG",2,6,2,1000,1001)==0,"RenderMPS uses raw SCAMIN");
    d.showSoundings=false;
    expect(factor("SOUNDG",2,6,2,1000,999)==0,"soundings toggle");
    d.visibility.zoomModifier=0;
    expect(factor("COALNE",0,7,0,1000,1001)==1,"display-base LUP exemption");
    expect(factor("WRECKS",2,4,0,1000,1001)==0,"CS promotion retains SCAMIN");
    expect(factor("DEPCNT",2,5,0,100000001,100000002)==0,"selected safety contour override");
    expect(!factor("DEPARE",2,3,0,100000001,1000),"line DEPARE cannot initiate category change in Base");
    d.displayCategory=2;
    expect(factor("DRGARE",1,1,1,1000,1001)==1,"group 1 exemption");
    expect(factor("BOYLAT",1,8,1,0,100000002)==1 && factor("BOYLAT",1,8,1,0,100000003)==0,"unset SCAMIN");
    d.visibility.zoomModifier=5;
    expect(std::abs(factor("BOYLAT",1,8,1,1000,4500)-.75)<1e-10 &&
           factor("BOYLAT",1,8,1,1000,8000)==.5 && !factor("BOYLAT",1,8,1,1000,8001),"zoom modifier");
    d.visibility.showLights=false;
    expect(!factor("LIGHTS",1,8,1,1000,1000),"chart canvas lights switch");
    d.visibility.zoomModifier=-5;
    expect(!factor("BOYLAT",1,8,1,1000,1001),"negative modifier retains raw threshold");
    d.visibility.useSuperScamin=true;
    expect(factor("BOYLAT",1,8,1,0,20000)==1 && !factor("BOYLAT",1,8,1,0,20001),"SUPER_SCAMIN");
    expect(factor("LNDARE",0,1,0,0,50000,true)==1 && !factor("LNDARE",0,4,0,0,50000),"land fill exception");
    d.visibility.useScamin=false;
    expect(factor("BOYLAT",1,8,1,1,50000)==1,"disabled scale test");
    d.displayCategory=3;
    expect(!factor("BOYLAT",1,8,1,1,50000),"unselected mariner class");
    d.visibility.marinerClasses.insert("BOYLAT");
    expect(factor("BOYLAT",1,8,1,1,50000)==1,"selected mariner class");
    d.visibility.useScamin=true;
    expect(factor("WRECKS",2,4,0,1,50000)==1,"mariner promoted base");
    d.showMeta=true; d.showQuality=true;
    expect(factor("M_QUAL",2,4,2,1000,1)==1,"quality hotkey selects mariner class");
    d.showQuality=false;
    expect(!factor("M_QUAL",2,4,2,1000,1),"quality hotkey off");
    d.displayCategory=2; d.showAnchorInfo=false;
    for (auto c:{"ACHBRT","ACHARE","CBLSUB","PIPARE","PIPSOL","TUNNEL","SBDARE"})
        expect(!factor(c,1,4,1,10,1),"anchor class no-show list");
    d.displayCategory=1;
    expect(factor("ACHARE",1,4,1,10,1)==1,"anchor hotkey only other and mariner");
    enc::FeatureInfo object;
    object.attributes={{"DATSTA","20240229"},{"DATEND","20241231"},{"PEREND","20240301"},{"PERSTA","20260101"}};
    const auto period=enc::FeaturePeriod::from(object);
    d.visibility.date=20240228; expect(!period.allows(d.visibility),"early DATSTA");
    d.visibility.date=20240229; expect(period.allows(d.visibility),"leap-day DATSTA");
    d.visibility.date=20240301; expect(period.allows(d.visibility),"inclusive PEREND");
    d.visibility.date=20240302; expect(!period.allows(d.visibility),"earlier PEREND wins");
    object.attributes={{"DATSTA","20230229"},{"DATEND","20241325"},{"PEREND","--0315"}};
    expect(enc::FeaturePeriod::from(object).allows(d.visibility),"invalid and seasonal dates ignored");
    object.attributes={{"DATEND","19500101"}};
    expect(!enc::FeaturePeriod::from(object).allows(d.visibility),"historical dates");
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
