// 原生海图层在真实 GL 帧缓冲上重放三幅 NOAA 海图的接缝、覆盖孔洞和往返解码计数。
#include "../tools/native_quilt_host.h"
#include <enc/qt/native_resources.h>
#include <QtTest>
#include <algorithm>
#include <optional>

namespace {
using namespace enc::reference::quilt;
// 没有跨缝图示的控制点只应命中本侧的归属单元。
void owns(const enc::gl::ChartQuiltLayer& quilt,QPointF point,std::string id) {
    const auto hits=quilt.featuresAt(point.x(),point.y());
    QVERIFY2(!hits.empty(),id.c_str());
    for (const auto& hit:hits) {
        const auto label=QString("%1,%2 %3/%4 #%5; expected %6").arg(point.x()).arg(point.y())
            .arg(QString::fromStdString(hit.cellId),QString::fromStdString(hit.feature.objectClass))
            .arg(hit.feature.recordId).arg(QString::fromStdString(id));
        QVERIFY2(hit.cellId==id,qPrintable(label));
    }
}

// 跨缝的墨迹只归锚点图幅，笔迹下的水域仍按点击位置归属，不得带出别幅的面。
void crossingHit(const enc::gl::ChartQuiltLayer& quilt,QPoint p,const char* source,const char* kind,
                 int record,const char* water,std::optional<double> depth={}) {
    const auto hits=quilt.featuresAt(p.x()+.5,p.y()+.5);
    QVERIFY(!hits.empty());
    QCOMPARE(hits.front().cellId,std::string(source));
    QCOMPARE(hits.front().feature.objectClass,std::string(kind));
    QCOMPARE(hits.front().feature.recordId,record);
    QVERIFY(hits.front().soundingDepth==depth);
    int marks=0,areas=0;
    for (const auto& hit:hits) {
        if (hit.feature.objectClass==kind && hit.feature.recordId==record) ++marks;
        if (hit.feature.objectClass=="DEPARE" || hit.feature.objectClass=="DRGARE") {
            QCOMPARE(hit.cellId,std::string(water));
            ++areas;
        }
    }
    QCOMPARE(marks,1);
    QVERIFY(areas>0);
}

// 两个固定字形各留一段透明字间距，消除设备字体差异，同时区分墨迹和避让框。
std::shared_ptr<const enc::gl::WreckLabelImage> seamGlyph(QPointF offset,QRgb color) {
    auto glyph=std::make_shared<enc::gl::WreckLabelImage>();
    glyph->left=offset.x(); glyph->top=offset.y();
    auto& image=glyph->image;
    image.width=64; image.height=12;
    for (int y=0;y<image.height;++y) for (int x=0;x<image.width;++x) {
        image.rgba.push_back(std::uint8_t(qRed(color)));
        image.rgba.push_back(std::uint8_t(qGreen(color)));
        image.rgba.push_back(std::uint8_t(qBlue(color)));
        image.rgba.push_back(x>=8 && x<12 ? 0 : 255);
    }
    return glyph;
}
}

// 在同一测试宿主复验相机、锚点归属、真实帧缓冲和点选。
class NativeQuiltTest final : public QObject {
    Q_OBJECT
private slots:
    // 对同一真实港口帧分别强制预生成和按可见性生成纹理，检查避让、原始墨迹和字形请求数。
    void deferredText() {
        const auto camera=view(seam,20000,{886,430},192);
        Host host({886,430},192);
        host.display={};
        host.display.showSoundings=false;
        enc::gl::ChartQuiltLayer quilt(enc::readCatalog(ENC_QUILT_FIXTURE_DIR));
        host.attach(quilt);
        auto frame=quilt.prepare(camera);
        unsigned eager=0,used=0,asked=0;
        const auto rasterizer=[&](bool defer) {
            return [&,defer](const enc::gl::ChartTextRequest& r,enc::ColorScheme c,double dpi)
                -> std::shared_ptr<const enc::gl::WreckLabelImage> {
                auto base=enc::qt::nativeChartText(r,c,dpi);
                if (!base) return {};
                auto label=std::make_shared<enc::gl::WreckLabelImage>(*base);
                if (defer) {
                    ++asked;
                    label->texture=[&,base] {++used;return base->texture();};
                } else {
                    ++eager;
                    label->texture=[image=base->texture()] {return image;};
                }
                return label;
            };
        };
        quilt.setTextRasterizer(rasterizer(false));
        const auto reference=host.paint(quilt,frame);
        quilt.setTextRasterizer(rasterizer(true));
        QCOMPARE(host.paint(quilt,frame),reference);
        QCOMPARE(asked,eager);
        QVERIFY(used>0 && used<asked);
        const auto cached=enc::qt::nativeGlyphCacheStats();
        QVERIFY(cached.entries>0 && cached.bytes<=cached.budgetBytes);
        quilt.release();
    }
    // 东幅浮标名和西幅立标名的实测框相交。开关避让时，墨迹和点选须同步更新。
    void labelsAcrossSeam() {
        constexpr enc::GeoPoint buoy{-76.5736939,39.2200025},beacon{-76.5762147,39.2212744};
        const QSize size(320,240);
        Host host(size);
        const auto camera=view({seam.lon,39.2206},16000,size);
        host.display.textGroups={21};
        // 同组的 Wk 用单个透明像素，避免宿主字体度量影响两条航标名称的碰撞结果。
        auto blank=std::make_shared<enc::gl::WreckLabelImage>();
        blank->image={1,1,{0,0,0,0}};
        host.label=blank;
        enc::gl::ChartQuiltLayer quilt(enc::readCatalog(ENC_QUILT_FIXTURE_DIR));
        host.attach(quilt);
        const auto frame=quilt.prepare(camera);
        QVERIFY(frame && frame->errors().empty());
        QCOMPARE(frame->cellAt(buoy),std::string("US5BALBB"));
        QCOMPARE(frame->cellAt(beacon),std::string("US5BALBA"));
        // 缝位于 x=160，两行文字只重叠四个像素，分别检查各自完整的笔画。
        const auto pink=qRgb(255,0,255),cyan=qRgb(0,255,255);
        const auto eastName=seamGlyph(QPointF(140,120)-pixel(camera,buoy),pink);
        const auto westName=seamGlyph(QPointF(96,128)-pixel(camera,beacon),cyan);
        quilt.setTextRasterizer([=](const enc::gl::ChartTextRequest& r,enc::ColorScheme,double)
            -> std::shared_ptr<const enc::gl::WreckLabelImage> {
            if (r.text=="Curtis Bay Channel Lighted Buoy 9") return eastName;
            if (r.text=="CSX Ash Pier Light C") return westName;
            return {};
        });
        const auto both=host.paint(quilt,frame);
        for (int i=0;i<64;++i) {
            const bool opaque=i<8 || i>=12;
            QCOMPARE(both.pixel(140+i,124)==pink,opaque);
            QCOMPARE(both.pixel(96+i,136)==cyan,opaque);
        }
        crossingHit(quilt,{144,124},"US5BALBB","BOYLAT",34,"US5BALBA");
        const auto gap=quilt.featuresAt(150.5,124.5);
        QVERIFY(std::none_of(gap.begin(),gap.end(),[](const auto& h) {
            return h.cellId=="US5BALBB" && h.feature.objectClass=="BOYLAT" && h.feature.recordId==34;
        }));
        host.display.declutterText=true;
        const auto single=host.paint(quilt,frame);
        const bool eastFirst=frame->visibleCells().front()=="US5BALBB";
        QCOMPARE(single.pixel(144,124)==pink,eastFirst);
        QCOMPARE(single.pixel(112,136)==cyan,!eastFirst);
        // 交叠处只留下优先图的记录，复用已准备帧时也不能让被避让的字重新出现。
        QCOMPARE(single.pixel(144,130),eastFirst ? pink : cyan);
        QCOMPARE(host.paint(quilt,frame),single);
        const auto hits=quilt.featuresAt(144.5,130.5);
        QVERIFY(!hits.empty());
        QCOMPARE(hits.front().cellId,frame->visibleCells().front());
        QCOMPARE(hits.front().feature.recordId,eastFirst ? 34 : 6);
        QVERIFY(std::none_of(hits.begin(),hits.end(),[&](const auto& h) {
            return eastFirst ? (h.feature.objectClass=="BCNSPP" && h.feature.recordId==6)
                             : (h.feature.objectClass=="BOYLAT" && h.feature.recordId==34);
        }));
        host.display.declutterText=false;
        QCOMPARE(host.paint(quilt,frame),both);

        // 同一层平移到 Maryland 小岛。面名取整面中心为锚点，只有文字能越过接缝。
        const auto island=quilt.prepare(view({seam.lon,39.2109357},16000,size));
        QVERIFY(island && island->errors().empty());
        host.display.textGroups={26};
        quilt.setTextRasterizer([name=seamGlyph({-48,-6},pink)](const enc::gl::ChartTextRequest& r,
                                enc::ColorScheme,double) {return r.text=="Maryland" ? name : nullptr;});
        const auto land=host.paint(quilt,island);
        QCOMPARE(land.pixel(143,120),pink);
        crossingHit(quilt,{143,120},"US5BALBB","LNDARE",1033,"US5BALBA");
        host.display.textGroups.clear();
        QVERIFY(host.paint(quilt,island).pixel(143,120)!=pink);
        owns(quilt,{143.5,120.5},"US5BALBA");
        quilt.release();
    }

    // 贴缝的红色锥形浮标须保留西侧笔画。仅排除锚点时，缝两边都不能残留该符号。
    void buoyAcrossSeam() {
        constexpr enc::GeoPoint buoy{-76.5749868,39.1980177};
        const QSize size(256,192);
        Host host(size,192);
        const auto camera=view(buoy,16000,size,host.dpi);
        const auto red=host.symbols->areas().color("CHRED").value();
        auto catalog=enc::readCatalog(ENC_QUILT_FIXTURE_DIR);
        const auto seamX=pixel(camera,seam).x();
        std::array<QPoint,2> samples{};
        for (bool excluded:{false,true}) {
            if (excluded) for (auto& cell:catalog.cells) if (cell.id=="US5BALBB")
                cell.exclusions.push_back(box(buoy.lon,buoy.lat,.00001,.00001));
            enc::gl::ChartQuiltLayer quilt(catalog);
            host.attach(quilt);
            const auto frame=quilt.prepare(camera);
            QVERIFY(frame && frame->errors().empty());
            QCOMPARE(frame->cellAt(buoy)=="US5BALBB",!excluded);
            const auto image=host.paint(quilt,frame);
            // BOYLAT14 的原始位图含深浅不同的红色，统计两侧接近 CHRED 的实心像素。
            std::array<int,2> counts{};
            for (int y=94;y<=101;++y) for (int x=116;x<=135;++x) {
                const auto c=image.pixelColor(x,y);
                if (std::abs(c.red()-red[0])>25 || std::abs(c.green()-red[1])>25 ||
                    std::abs(c.blue()-red[2])>25) continue;
                const int side=x+.5<seamX ? 0 : 1;
                if (++counts[side]==4 && !excluded) samples[side]={x,y};
            }
            for (int side=0;side<2;++side) {
                const auto message=QString("BOYLAT #49 side=%1 excluded=%2 red pixels=%3")
                    .arg(side).arg(excluded).arg(counts[side]);
                QVERIFY2(excluded ? counts[side]==0 : counts[side]>=4,qPrintable(message));
                const auto p=samples[side];
                if (!excluded) crossingHit(quilt,p,"US5BALBB","BOYLAT",49,side ? "US5BALBB" : "US5BALBA");
                else {
                    const auto hits=quilt.featuresAt(p.x()+.5,p.y()+.5);
                    QVERIFY(std::none_of(hits.begin(),hits.end(),[](const auto& h) {
                        return h.cellId=="US5BALBB" && h.feature.objectClass=="BOYLAT" && h.feature.recordId==49;
                    }));
                }
            }
            quilt.release();
        }
    }

    // 在真实沉船右侧约一像素分图，验证独立的危险物图示和 Wk 注记通路。
    void wreckAcrossSeam() {
        constexpr enc::GeoPoint wreck{-76.5779364,39.2159234};
        const auto source=enc::readCatalog(ENC_QUILT_FIXTURE_DIR);
        const auto found=std::find_if(source.cells.begin(),source.cells.end(),[](const auto& c){return c.id=="US5BALBA";});
        QVERIFY(found!=source.cells.end());
        enc::Catalog catalog;
        catalog.cells={*found,*found};
        constexpr double span=1./512.,edge=wreck.lon+.00002;
        for (int i=0;i<2;++i) {
            auto& cell=catalog.cells[i];
            cell.id=i ? "EAST" : "WEST";
            cell.coverage={box(edge+(i ? span : -span),wreck.lat,span,span)};
        }
        const QSize size(256,192);
        Host host(size,192);
        const auto camera=view(wreck,15000,size,host.dpi);
        enc::gl::ChartQuiltLayer quilt(std::move(catalog));
        host.attach(quilt);
        const auto frame=quilt.prepare(camera);
        QVERIFY(frame && frame->errors().empty());
        QCOMPARE(frame->cellAt(wreck),std::string("WEST"));
        QCOMPARE(frame->cellAt({edge+.0001,wreck.lat}),std::string("EAST"));
        host.paint(quilt,frame);
        bool across=false;
        for (int y=80;y<112 && !across;++y) for (int x=131;x<150;++x) {
            const auto hits=quilt.featuresAt(x+.5,y+.5);
            for (const auto& h:hits) if (h.feature.objectClass=="WRECKS" && h.feature.recordId==352) {
                QCOMPARE(h.cellId,std::string("WEST"));
                across=true;
            }
        }
        QVERIFY(across);
        host.display.textGroups={21};
        host.label=seamGlyph({24,-6},qRgb(255,0,255));
        quilt.setTextRasterizer([](const enc::gl::ChartTextRequest&,enc::ColorScheme,double) {
            return std::shared_ptr<const enc::gl::WreckLabelImage>{};
        });
        const auto annotated=host.paint(quilt,frame);
        QCOMPARE(annotated.pixel(170,96),qRgb(255,0,255));
        crossingHit(quilt,{170,96},"WEST","WRECKS",352,"EAST");
        quilt.release();
    }

    // 将同一份 NOAA 东图拆成两个目录单元，令 #2361 的 3 m 点恰落共边，4.8 m 点位于西侧。
    void splitSoundings() {
        constexpr enc::GeoPoint first{-76.5748921,39.2100741},second{-76.5743144,39.2091163};
        const auto source=enc::readCatalog(ENC_QUILT_FIXTURE_DIR);
        const auto found=std::find_if(source.cells.begin(),source.cells.end(),[](const auto& c){return c.id=="US5BALBB";});
        QVERIFY(found!=source.cells.end());
        enc::Catalog catalog;
        catalog.cells={*found,*found};
        // 半宽取二的负幂，以免边界经度因先加再减改变末位。
        constexpr double span=1./128.;
        for (int i=0;i<2;++i) {
            auto& cell=catalog.cells[i];
            cell.id=i ? "EAST" : "WEST";
            cell.coverage={box(second.lon+(i ? span : -span),first.lat,span,span)};
        }
        const QSize size(256,192);
        Host host(size);
        host.display.showSoundings=true;
        const auto camera=view(first,15000,size);
        enc::gl::ChartQuiltLayer quilt(std::move(catalog));
        host.attach(quilt);
        const auto frame=quilt.prepare(camera);
        QVERIFY(frame && frame->errors().empty());
        QCOMPARE(frame->cellAt(first),std::string("WEST"));
        QCOMPARE(frame->cellAt(second),std::string("EAST"));
        // 每个数字宽 18 像素。4.8 的小数位伸入东幅，3 的整数位则伸入西幅。
        auto atlas=std::make_shared<enc::gl::SymbolAtlas>();
        atlas->width=180; atlas->height=12; atlas->rgba.assign(180*12*4,255);
        auto font=std::make_shared<enc::gl::SoundingFont>();
        font->atlas=atlas;
        for (int i=0;i<10;++i) font->digits[i]={i*18,0,18,12};
        quilt.setSoundingFontProvider([font](double,double){return font;});
        const auto image=host.paint(quilt,frame);
        const QPoint decimal(143,99),integer(132,123);
        QVERIFY(integer.x()+.5<pixel(camera,second).x() && decimal.x()+.5>pixel(camera,second).x());
        crossingHit(quilt,decimal,"WEST","SOUNDG",2361,"EAST",4.8);
        crossingHit(quilt,integer,"EAST","SOUNDG",2361,"WEST",3.);
        host.display.showSoundings=false;
        const auto base=host.paint(quilt,frame);
        for (auto p:{decimal,integer}) {
            QVERIFY(image.pixel(p)!=base.pixel(p));
            const auto hits=quilt.featuresAt(p.x()+.5,p.y()+.5);
            QVERIFY(std::none_of(hits.begin(),hits.end(),[](const auto& h){return h.feature.objectClass=="SOUNDG";}));
        }
        quilt.release();
    }

    // 西图同站五段窄灯弧朝东跨过接缝；按实际色带点选时仍能同时查到东图底下的水域。
    void narrowSectorsAcrossSeam() {
        constexpr enc::GeoPoint lamp{-76.5763294,39.2211747};
        const QSize size(800,600);
        Host host(size,360.);
        const double density=host.dpi/25.4;
        host.display.displayPixelsPerMm=density;
        host.display.displayWidthMm=113.;
        const auto camera=view(lamp,20000,size,host.dpi);
        auto catalog=enc::readCatalog(ENC_QUILT_FIXTURE_DIR);
        enc::gl::ChartQuiltLayer quilt(catalog);
        host.attach(quilt);
        const auto frame=quilt.prepare(camera);
        QVERIFY(frame && frame->errors().empty());
        QCOMPARE(frame->cellAt(lamp),std::string("US5BALBA"));
        const auto image=host.paint(quilt,frame);
        const auto center=pixel(camera,lamp);
        const double seamX=pixel(camera,seam).x();
        // 10 mm 灯弧在 1:20000 下落入相邻海图，留出抗锯齿与取整余量。
        const int x0=int(center.x()+8*density),x1=int(center.x()+12*density);
        QVERIFY(x0>seamX);
        // 两段红、两段绿和中间的白光（图上黄色），均使用原始海图记录号。
        struct Band { const char* color; int first,second; };
        const Band bands[]={{"LITRD",28,33},{"LITYW",34,34},{"LITGN",22,27}};
        std::vector<QPoint> ink;
        for (const auto& band:bands) {
            const auto rgb=host.symbols->areas().color(band.color).value();
            const auto matches=[&](QColor c) {
                return std::abs(c.red()-rgb[0])<=2 && std::abs(c.green()-rgb[1])<=2 &&
                       std::abs(c.blue()-rgb[2])<=2;
            };
            QPoint p;
            for (int y=int(center.y()-density);y<=center.y()+2 && p.isNull();++y)
                for (int x=x0;x<x1;++x)
                    if (matches(image.pixelColor(x,y))) { p={x,y}; break; }
            QVERIFY2(!p.isNull(),band.color);
            ink.push_back(p);
            const auto hits=quilt.featuresAt(p.x()+.5,p.y()+.5);
            const auto sector=[&](const enc::gl::QuiltFeature& h) {
                return h.cellId=="US5BALBA" && h.feature.objectClass=="LIGHTS" &&
                       (h.feature.recordId==band.first || h.feature.recordId==band.second);
            };
            QVERIFY2(!hits.empty() && sector(hits.front()),band.color);
            QVERIFY(std::any_of(hits.begin(),hits.end(),[](const auto& h){return h.cellId=="US5BALBB";}));
            // 同半径西侧不得出现伪全圆，也不能留下透明的点选热区。
            const int opposite=size.width()-1-p.x();
            QVERIFY(!matches(image.pixelColor(opposite,p.y())));
            const auto behind=quilt.featuresAt(opposite+.5,p.y()+.5);
            QVERIFY(std::none_of(behind.begin(),behind.end(),sector));
        }
        quilt.release();
        // 灯位仍有效，但在全部图幅的弧线位置挖孔，底图必须透出且孔中没有灯光命中。
        auto gaps=catalog;
        const double gapLon=lamp.lon+360.*(ink.front().x()+.5-center.x())/camera.worldPixels;
        for (auto& cell:gaps.cells) cell.exclusions.push_back(box(gapLon,lamp.lat,.00015,.0003));
        enc::gl::ChartQuiltLayer hole(std::move(gaps));
        host.attach(hole);
        const auto transparent=hole.prepare(camera);
        QVERIFY(transparent && transparent->errors().empty());
        QCOMPARE(transparent->cellAt(lamp),std::string("US5BALBA"));
        QVERIFY(transparent->cellAt({gapLon,lamp.lat}).empty());
        const auto cut=host.paint(hole,transparent);
        for (const auto& p:ink) {
            QCOMPARE(qAlpha(cut.pixel(p)),0);
            QVERIFY(hole.featuresAt(p.x()+.5,p.y()+.5).empty());
        }
        hole.release();
        // 仅挖掉灯位，弧所在的东图覆盖不变。西图不可借跨缝绘制漏出失去归属的灯弧。
        for (auto& cell:catalog.cells) if (cell.id=="US5BALBA")
            cell.exclusions.push_back(box(lamp.lon,lamp.lat,.0001,.0001));
        enc::gl::ChartQuiltLayer excluded(std::move(catalog));
        host.attach(excluded);
        const auto masked=excluded.prepare(camera);
        QVERIFY(masked && masked->errors().empty() && masked->cellAt(lamp)!="US5BALBA");
        const auto background=host.paint(excluded,masked);
        for (auto p:ink) {
            QVERIFY(image.pixel(p)!=background.pixel(p));
            owns(excluded,QPointF(p)+QPointF(.5,.5),"US5BALBB");
        }
        excluded.release();
    }
    // 同一显示分母下，只要原参考图仍相交，移到相邻图的覆盖区也保留原参考。
    void centerReferenceAcrossSeam()
    {
        enc::gl::ChartQuiltLayer quilt(enc::readCatalog(ENC_QUILT_FIXTURE_DIR));
        auto frame=quilt.prepare(view(west,20000));
        QVERIFY(frame && frame->errors().empty());
        QCOMPARE(frame->referenceScale(),12000);
        QVERIFY(!frame->overzoom());
        frame=quilt.prepare(view(north,20000));
        QVERIFY(frame && frame->errors().empty() && frame->visibleCells().size()>1);
        QCOMPARE(frame->referenceScale(),12000);
        QVERIFY(!frame->overzoom());
        QCOMPARE(frame->cellAt(north),std::string("US3MD1AA"));
        auto empty=quilt.prepare(view({0,0},20000));
        QVERIFY(empty && empty->visibleCells().empty());
        QCOMPARE(empty->referenceScale(),0);
        QVERIFY(!empty->overzoom());
    }

    // 真实宿主中跨比例尺调图，半像素接边、世界副本和绘制结束后的点选必须一致。
    void threeCharts() {
        auto cat=enc::readCatalog(ENC_QUILT_FIXTURE_DIR);
        QCOMPARE(cat.cells.size(),std::size_t(3));
        for (int i=0;i<32;++i) {
            enc::Cell remote;
            remote.id="FAR"+std::to_string(i); remote.scale=12000; remote.usage=5;
            remote.coverage={box(5.+i,30.,.25,.25)}; cat.cells.push_back(std::move(remote));
        }
        Host host;
        enc::gl::ChartQuiltLayer quilt(std::move(cat));
        host.attach(quilt);
        const auto overview=view(seam,120000),detail=view(seam,20000);
        auto frame=quilt.prepare(overview);
        QVERIFY(frame->matchesView(overview));
        QVERIFY(!frame->matchesView(detail));
        QCOMPARE(frame->visibleCells(),std::vector<std::string>{"US3MD1AA"});
        QCOMPARE(frame->referenceScale(),180000);
        QVERIFY(!frame->overzoom());
        host.paint(quilt,frame);
        owns(quilt,pixel(overview,west),"US3MD1AA");
        QVERIFY(qAlpha(host.paint(quilt,{}).pixel(400,300))==0);
        QVERIFY(quilt.featuresAt(400,300).empty());
        QCOMPARE(quilt.cacheStats().decodes,std::size_t(1));
        frame=quilt.prepare(detail);
        QVERIFY(frame->errors().empty());
        auto names=frame->visibleCells(); std::sort(names.begin(),names.end());
        const std::vector<std::string> expected{"US3MD1AA","US5BALBA","US5BALBB"};
        QCOMPARE(names,expected);
        // 宿主开启普通测深却没有提供设备数字时，明确报错并撤下上一帧点选。
        host.display.showSoundings=true;
        std::string missingFont;
        QVERIFY(!quilt.drawGraphics(frame,host.clip,host.display,enc::ColorScheme::Day,host.dpi,
                                    host.symbols,host.label,missingFont));
        QVERIFY(QString::fromStdString(missingFont).contains("digit atlas"));
        QVERIFY(quilt.featuresAt(400,300).empty());
        host.display.showSoundings=false;
        const auto reference=host.paint(quilt,frame);
        const auto middle=pixel(detail,seam);
        owns(quilt,pixel(detail,west),"US5BALBA");
        owns(quilt,pixel(detail,east),"US5BALBB");
        owns(quilt,pixel(detail,north),"US3MD1AA");
        owns(quilt,middle-QPointF(.5,0),"US5BALBA");
        owns(quilt,middle+QPointF(.5,0),"US5BALBB");
        for (double shift:{0.,.25,.5,.75}) {
            auto v=detail; v.centerX-=shift/v.worldPixels;
            frame=quilt.prepare(v);
            const auto image=host.paint(quilt,frame);
            for (int y=292;y<=308;++y)
                for (int x=394;x<=406;++x)
                    QVERIFY2(image.pixelColor(x,y).alpha()==255,qPrintable(QString("shift %1, pixel %2,%3 gap").arg(shift).arg(x).arg(y)));
        }
        for (int copy:{-1,1}) {
            auto v=detail; v.centerX+=copy;
            frame=quilt.prepare(v);
            QCOMPARE(host.paint(quilt,frame).copy(394,292,13,17),reference.copy(394,292,13,17));
            owns(quilt,pixel(v,east),"US5BALBB");
        }
        frame=quilt.prepare(view({-50,10},20000));
        QVERIFY(frame->visibleCells().empty());
        const auto empty=host.paint(quilt,frame);
        QImage clear(empty.size(),empty.format()); clear.fill(Qt::transparent);
        QCOMPARE(empty,clear);
        QVERIFY(quilt.featuresAt(400,300).empty());
        const auto returned=quilt.prepare(overview);
        host.paint(quilt,returned);
        frame=quilt.prepare(detail);
        host.paint(quilt,frame);
        const auto stats=quilt.cacheStats();
        QCOMPARE(stats.decodes,std::size_t(3));
        // 强持有已编译的四种拼图归属，渲染循环可淘汰可重建的源对象以遵守同一 64 MiB 预算。
        QCOMPARE(stats.preparedLayers,std::size_t(4));
        QVERIFY(stats.compiledEntries>0 && stats.entries<=3);
        QVERIFY(stats.bytes<=stats.budgetBytes);
        QVERIFY(!quilt.prepare(detail,[]{return true;}));
        QVERIFY(quilt.featuresAt(400,300).size());
        qInfo()<<"three-chart route decodes / cache hits / bytes / compiled layers"<<stats.decodes<<stats.hits<<stats.bytes<<stats.preparedLayers;
        QCOMPARE(enc::residentDatasetCount(),std::size_t(0));
        quilt.release();
        const auto idle=quilt.cacheStats();
        QVERIFY(idle.bytes<stats.bytes);
        QCOMPARE(idle.compiledEntries,stats.compiledEntries);
    }
    // 细图 CATCOV 孔洞由低优先图补面。相同孔洞贯穿所有单元时应显示底图。
    void holesAndUnavailable() {
        auto catalog=enc::readCatalog(ENC_QUILT_FIXTURE_DIR);
        Host host;
        const auto v=view(seam,20000);
        for (int mode=0;mode<3;++mode) {
            auto data=catalog;
            for (auto& c:data.cells) {
                if (mode==2 && c.id=="US5BALBB") c.sourcePath += ".missing";
                if (mode==1 || (mode==0 && c.id=="US5BALBA"))
                    c.exclusions.push_back(box(west.lon,west.lat,.00015,.00015));
            }
            enc::gl::ChartQuiltLayer quilt(std::move(data));
            host.attach(quilt);
            auto f=quilt.prepare(v);
            const auto image=host.paint(quilt,f);
            if (mode==2) {
                QVERIFY(!f->errors().empty());
                QVERIFY(f->errors()[0].find("US5BALBB")!=std::string::npos);
                owns(quilt,pixel(v,east),"US3MD1AA");
            } else if (mode==1) {
                const auto p=pixel(v,west);
                QVERIFY(quilt.featuresAt(p.x(),p.y()).empty());
                QCOMPARE(image.pixelColor(p.toPoint()).alpha(),0);
            } else owns(quilt,pixel(v,west),"US3MD1AA");
            quilt.release();
        }
    }
    // 东港位于屏外 6% 幅宽，仅在宿主请求稳定视口预读后解码。零预算仍允许当前可见帧。
    void boundedPrefetch() {
        const auto catalog=enc::readCatalog(ENC_QUILT_FIXTURE_DIR);
        const auto harbor=view(seam,20000);
        auto westOnly=harbor;
        westOnly.centerX-=.56*westOnly.width/westOnly.worldPixels;
        enc::gl::ChartQuiltLayer quilt(catalog);
        const auto before=quilt.prepare(westOnly);
        const auto& ids=before->visibleCells();
        QVERIFY(std::find(ids.begin(),ids.end(),"US5BALBB")==ids.end());
        const auto cold=quilt.cacheStats();
        quilt.prefetch(*before);
        const auto warmed=quilt.cacheStats();
        QCOMPARE(warmed.prefetchDecodes,std::size_t(1)); QCOMPARE(warmed.decodes,cold.decodes+1);
        const auto entered=quilt.prepare(harbor);
        QCOMPARE(entered->visibleCells().size(),std::size_t(3));
        QCOMPARE(quilt.cacheStats().decodes,warmed.decodes);
        enc::gl::ChartQuiltLayer limited(catalog,0);
        const auto limitedFrame=limited.prepare(westOnly);
        QVERIFY(!limitedFrame->visibleCells().empty()); limited.prefetch(*limitedFrame);
        QCOMPARE(limited.cacheStats().bytes,std::size_t(0)); QCOMPARE(limited.cacheStats().prefetchDecodes,std::size_t(0));
    }
};
QTEST_MAIN(NativeQuiltTest)
#include "native_quilt_test.moc"
