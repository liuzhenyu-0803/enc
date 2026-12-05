// 独立从固定 XML 读取位图矩形和定位点，用 PNG 原像素核对 Qt 实际 SY 绘制。
#include "../sdk/qt/lookup_engine.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QMap>
#include <QPainter>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QtTest>
#include <algorithm>

namespace {
// 图集切片与其地理定位点。定位点可在切片外。
struct Sprite {
    QRect source;
    QPoint origin, pivot;
};

// 读取当前节点的两个整数坐标。
QPoint coordinate(const QXmlStreamReader& xml)
{
    return {xml.attributes().value("x").toInt(), xml.attributes().value("y").toInt()};
}

// 位图宽高和图集地址取自 XML，期望图像直接从三张 PNG 取像素。
Sprite readSprite(QXmlStreamReader& xml)
{
    QSize size(xml.attributes().value("width").toInt(), xml.attributes().value("height").toInt());
    QPoint location;
    Sprite sprite;
    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("pivot")) sprite.pivot = coordinate(xml);
        if (xml.name() == QLatin1String("origin")) sprite.origin = coordinate(xml);
        if (xml.name() == QLatin1String("graphics-location")) location = coordinate(xml);
        xml.skipCurrentElement();
    }
    sprite.source = QRect(location, size);
    return sprite;
}

// 同名定义中有可用矢量时整组交由独立矢量测试。纯位图使用源文件末次定义。
void readDefinition(QXmlStreamReader& xml, QMap<QString,Sprite>& sprites, QSet<QString>& vectorNames)
{
    QString name, definition;
    bool hasHpgl = false;
    Sprite sprite;
    while (xml.readNextStartElement()) {
        const auto tag = xml.name();
        if (tag == QLatin1String("name")) name = xml.readElementText();
        else if (tag == QLatin1String("definition")) definition = xml.readElementText();
        else if (tag == QLatin1String("bitmap")) sprite = readSprite(xml);
        else if (tag == QLatin1String("HPGL")) hasHpgl |= !xml.readElementText().trimmed().isEmpty();
        else if (tag == QLatin1String("vector")) {
            while (xml.readNextStartElement()) {
                if (xml.name() == QLatin1String("HPGL")) hasHpgl |= !xml.readElementText().trimmed().isEmpty();
                else xml.skipCurrentElement();
            }
        } else xml.skipCurrentElement();
    }
    if (hasHpgl && (definition != "R" || sprite.source.isEmpty())) vectorNames.insert(name);
    else if (!sprite.source.isEmpty()) sprites.insert(name,sprite);
}

// 原查找行中直接引用的所有符号，保留大小写，不让运行时名称修正影响原图核查。
void readReferences(QXmlStreamReader& xml, QSet<QString>& names)
{
    static const QRegularExpression sy(QStringLiteral("(?:^|;)\\s*SY\\(\\s*([^,);]+)"));
    while (xml.readNextStartElement()) {
        if (xml.name() != QLatin1String("lookup")) { xml.skipCurrentElement(); continue; }
        while (xml.readNextStartElement()) {
            if (xml.name() != QLatin1String("instruction")) { xml.skipCurrentElement(); continue; }
            auto refs = sy.globalMatch(xml.readElementText());
            while (refs.hasNext()) names.insert(refs.next().captured(1).trimmed());
        }
    }
}

// 按离散像素中心作 90 度顺时针旋转。这里不调用 Qt 的图形变换、采样和贴图。
QPoint relativePixel(QPoint original, bool clockwise)
{
    return clockwise ? QPoint(-original.y()-1,original.x()) : original;
}

// 将裁出的原像素按物理定位点摆放到透明画布，保留边外透明区和全部 alpha。
QImage referenceFrame(const QImage& tile, const Sprite& sprite, bool clockwise, QPoint& anchor)
{
    const QPoint first = sprite.origin - sprite.pivot;
    const QPoint last = first + QPoint(tile.width()-1,tile.height()-1);
    const QRect inkBox = QRect(relativePixel(first,clockwise),relativePixel(last,clockwise)).normalized();
    const QRect canvas = inkBox.united(QRect(0,0,1,1)).adjusted(-4,-4,4,4);
    anchor = -canvas.topLeft();
    QImage expected(canvas.size(), QImage::Format_ARGB32_Premultiplied);
    expected.fill(Qt::transparent);
    for (int y=0; y<tile.height(); ++y) {
        for (int x=0; x<tile.width(); ++x) {
            const QPoint dest = anchor + relativePixel(first+QPoint(x,y),clockwise);
            expected.setPixel(dest,tile.pixel(x,y));
        }
    }
    return expected;
}

// Qt 5 的平滑旋转路径在四通道上有量化误差。坐标及画布不留位置容差。
QString mismatch(const QImage& expected, const QImage& actual, int tolerance)
{
    for (int y=0; y<expected.height(); ++y) {
        const auto* lhs = reinterpret_cast<const QRgb*>(expected.constScanLine(y));
        const auto* rhs = reinterpret_cast<const QRgb*>(actual.constScanLine(y));
        for (int x=0; x<expected.width(); ++x) {
            const auto a=lhs[x], b=rhs[x];
            if (a!=b && (qAbs(qAlpha(a)-qAlpha(b))>tolerance || qAbs(qRed(a)-qRed(b))>tolerance ||
                         qAbs(qGreen(a)-qGreen(b))>tolerance || qAbs(qBlue(a)-qBlue(b))>tolerance))
                return QString("pixel(%1,%2) expected=%3 actual=%4").arg(x).arg(y)
                    .arg(a,8,16,QChar('0')).arg(b,8,16,QChar('0'));
        }
    }
    return {};
}

// 三个缺图矩形的日间原图共使用六种 RGB。按固定版两套色表复原，
// 保留已编码的逐像素 alpha；遇到未经判定的色块时拒绝建立预期。
QImage restoredTile(const QImage& day, int scheme)
{
    QImage result(day.size(),QImage::Format_ARGB32_Premultiplied);
    for (int y=0; y<day.height(); ++y) {
        for (int x=0; x<day.width(); ++x) {
            const QRgb raw=day.pixel(x,y);
            const int alpha=qAlpha(raw);
            if (!alpha) { result.setPixel(x,y,0); continue; }
            const QRgb rgb=raw|0xff000000;
            QRgb target;
            if (rgb==qRgb(7,7,7) || rgb==qRgb(34,31,31)) target=scheme==1 ? qRgb(54,60,61) : qRgb(31,34,35);
            else if (rgb==qRgb(249,56,56)) target=scheme==1 ? qRgb(80,28,35) : qRgb(59,17,10);
            else if (rgb==qRgb(123,227,85)) target=scheme==1 ? qRgb(35,76,29) : qRgb(22,34,7);
            else if (rgb==qRgb(212,234,238) || rgb==qRgb(255,255,255))
                target=scheme==1 ? qRgb(71,78,79) : qRgb(37,41,41);
            else return {};
            result.setPixel(x,y,qPremultiply(qRgba(qRed(target),qGreen(target),qBlue(target),alpha)));
        }
    }
    return result;
}
}

// 覆盖所有直接引用的纯位图。数据项分别记录三套色表及固有图像和旋转结果。
class LookupAtlasTest final : public QObject {
    Q_OBJECT
    QDir directory{qEnvironmentVariable("ENC_S52_DATA_DIR", QStringLiteral(ENC_S52_TEST_DATA_DIR))};
    QMap<QString,Sprite> sprites;
    std::unique_ptr<enc::qt::LookupEngine> engine;

private slots:
    // 验证与审计相同的固定 XML，然后独立取出直接引用且有原始位图的符号。
    void initTestCase()
    {
        QFile file(directory.filePath("chartsymbols.xml"));
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.errorString()));
        const QByteArray xmlBytes = file.readAll().replace("\r\n","\n");
        QCOMPARE(QCryptographicHash::hash(xmlBytes,QCryptographicHash::Sha256).toHex(),
                 QByteArray("98aa40f56ec87706aecf282730bfc90ff197f2117ea3a7f8d21e3ecdeaaa7f81"));
        QXmlStreamReader xml(xmlBytes);
        QVERIFY(xml.readNextStartElement());
        QSet<QString> names, vectors;
        while (xml.readNextStartElement()) {
            if (xml.name() == QLatin1String("lookups")) readReferences(xml,names);
            else if (xml.name() == QLatin1String("symbols")) {
                while (xml.readNextStartElement()) readDefinition(xml,sprites,vectors);
            } else xml.skipCurrentElement();
        }
        QVERIFY(!xml.hasError());
        for (auto it=sprites.begin(); it!=sprites.end();) {
            if (vectors.contains(it.key()) || !names.contains(it.key())) it=sprites.erase(it);
            else ++it;
        }
        QCOMPARE(sprites.size(),450);
        engine = std::make_unique<enc::qt::LookupEngine>(directory.absolutePath());
        QVERIFY2(engine->ready(),qPrintable(engine->error()));
    }

    // 指纹独立锁定实际用来比较的 PNG，避免三次测量共用错误色表。
    void pixels_data()
    {
        QTest::addColumn<QString>("filename");
        QTest::addColumn<QByteArray>("digest");
        QTest::addColumn<int>("scheme");
        QTest::newRow("day") << QString("rastersymbols-day.png")
            << QByteArray("ee1020a8b94b312faba8c146974e49147d280e5ef3cc13f3cd688bbfd54dde0c") << 0;
        QTest::newRow("dusk") << QString("rastersymbols-dusk.png")
            << QByteArray("56d6191b954978d0a85484b490228aab467610bfbf646c814af003428a766c2d") << 1;
        QTest::newRow("night") << QString("rastersymbols-dark.png")
            << QByteArray("179cb516fd1a7795e8ab9ecbb8d4d5d88bf15cf42e5528c2f4e3ea2340320c33") << 2;
    }

    // 固定 79.375 DPI 对应一个本机像素占 0.32 毫米，避免缩放重采样混淆颜色证据。
    void pixels()
    {
        QFETCH(QString,filename);
        QFETCH(QByteArray,digest);
        QFETCH(int,scheme);
        QFile file(directory.filePath(filename));
        QVERIFY2(file.open(QIODevice::ReadOnly),qPrintable(file.errorString()));
        const auto bytes=file.readAll();
        QCOMPARE(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex(),digest);
        const auto atlas=QImage::fromData(bytes,"PNG").convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QVERIFY(!atlas.isNull());
        const auto day=QImage(directory.filePath("rastersymbols-day.png")).convertToFormat(QImage::Format_ARGB32);
        QVERIFY(!day.isNull());
        QSet<QString> blank;
        int frames = 0;
        for (auto it=sprites.cbegin(); it!=sprites.cend(); ++it) {
            const auto& sprite = it.value();
            QVERIFY2(atlas.rect().contains(sprite.source),qPrintable(it.key()));
            auto tile = atlas.copy(sprite.source);
            bool visible = false;
            for (int y=0; y<tile.height() && !visible; ++y) {
                const auto* row = reinterpret_cast<const QRgb*>(tile.constScanLine(y));
                visible = std::any_of(row,row+tile.width(),[](QRgb v){return qAlpha(v)>0;});
            }
            if (!visible) {
                blank.insert(it.key());
                tile=restoredTile(day.copy(sprite.source),scheme);
                QVERIFY2(!tile.isNull(),qPrintable(it.key()));
            }
            for (const bool clockwise : {false,true}) {
                QPoint anchor;
                const auto expected = referenceFrame(tile,sprite,clockwise,anchor);
                QImage actual(expected.size(),QImage::Format_ARGB32_Premultiplied);
                actual.fill(Qt::transparent);
                QPainter painter(&actual);
                const auto instruction = QString("SY(%1%2)").arg(it.key(),clockwise ? ",ORIENT" : "");
                enc::FeatureInfo feature;
                if (clockwise) feature.attributes.emplace_back("ORIENT","90");
                engine->draw(painter,instruction,feature,{},anchor,actual.rect(),79.375,
                             static_cast<enc::ColorScheme>(scheme),{});
                painter.end();
                const auto delta=mismatch(expected,actual,clockwise ? 2 : 1);
                QVERIFY2(delta.isEmpty(),qPrintable(QString("%1 %2 %3 degrees: %4")
                    .arg(filename,it.key()).arg(clockwise ? 90 : 0).arg(delta)));
                ++frames;
            }
        }
        const QSet<QString> knownBlank{"BCNSTK82","BCNSTK83","TOPSHPD5"};
        QCOMPARE(blank,scheme == 0 ? QSet<QString>() : knownBlank);
        QCOMPARE(frames,900);
    }
};

QTEST_APPLESS_MAIN(LookupAtlasTest)
#include "lookup_atlas_test.moc"
