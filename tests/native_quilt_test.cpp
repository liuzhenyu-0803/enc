// 原生海图层在真实 GL 帧缓冲上重放三幅 NOAA 海图的接缝、覆盖孔洞和往返解码计数。
#include "../tools/native_quilt_host.h"
#include <enc/qt/native_resources.h>
#include <QtTest>
#include <algorithm>

namespace {
using namespace enc::reference::quilt;
// 每条实际命中的记录均须来自接缝该侧的归属单元。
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
}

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
