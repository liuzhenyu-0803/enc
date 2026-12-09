#include "../sdk/src/senc_edge_priorities.h"
#include <iostream>
#include <stdexcept>
int main(int argc,char** argv) try {
    if (argc!=2) throw std::runtime_error("chartsymbols.xml required");
    enc::LookupRules rules(argv[1]);
    enc::DayChart chart;
    chart.objects={{"RIVERS"},{"COALNE"},{"FERYRT"},{"PONTON"},{"CBLSUB"}};
    // 20 的 EE 共享，反向引用的 CE/EC 接入不同节点。30/31 为端点相同、RCID 不同的 CC。
    chart.sencEdgeUses={{20,0,2,false,false,false,11,12,false},{20,1,2,true,false,false,12,11,false},
                        {30,0,2,false,false,false,15,16,true},{31,1,2,false,false,false,15,16,true},
                        {32,0,2,true,false,false,16,15,true},{40,0,2,false,false,false,17,18,false},
                        {40,2,2,false,false,false,17,18,false},{50,3,2,false,false,false,21,22,false},
                        {50,4,2,false,false,false,21,22,false}};
    enc::senc::EdgePriorityIndex index(chart);
    enc::DepthDisplaySettings settings;
    const auto priority=[&](int obj){return rules.find(chart.objects[obj],enc::LookupTable::Lines)->priority;};
    const auto others=index.get(chart.objects,rules,settings);
    const auto expect=[](bool ok,const char* msg){if (!ok) throw std::runtime_error(msg);};
    expect(others->mask(20,false,priority(0))==(enc::senc::Start|enc::senc::End),"reverse EE ownership");
    expect(others->mask(20,true,priority(1))==enc::senc::Full,"higher priority owns all three parts");
    expect(others->mask(30,false,priority(0))==0 && others->mask(32,true,priority(0))==enc::senc::Full,"directional CC identity");
    expect(others->mask(40,false,priority(0))==0,"same direction shares CE/EE/EC");
    settings.displayCategory=0;
    const auto base=index.get(chart.objects,rules,settings);
    expect(base->owners.at({40,false})[1]==0,"ineligible category does not claim an edge");
    settings.displayCategory=2;
    settings.showAnchorInfo=false;
    const auto anchorOff=index.get(chart.objects,rules,settings);
    expect(anchorOff->mask(50,false,priority(3))==enc::senc::Full,"no-show class does not claim an edge");
    chart.objects[1].attributes={{"SCAMIN","1"},{"DATEND","19000101"}};
    enc::senc::EdgePriorityIndex dated(chart);
    expect(dated.get(chart.objects,rules,settings)->mask(20,false,priority(0))==(enc::senc::Start|enc::senc::End),
           "line ownership ignores date and SCAMIN");
    // 覆盖线和编码新物标的 CS 都可能返回边线。只有文字的 CS 不抢占低优先级源边。
    enc::DayChart conditional;
    conditional.objects={{"M_COVR"},{"RIVERS"},{"NEWOBJ","",0,{{"SYMINS","LC(NAVARE51)"}}},
                         {"NEWOBJ","",1,{{"SYMINS","TX('LS(',3,2,1,'15110',0,0,CHBLK,21)"}}}};
    conditional.sencEdgeUses={{61,0,3,false,false,true,24,25,false},
                             {62,1,2,false,false,false,27,28,false},{62,2,2,false,false,false,27,28,false},
                             {63,1,2,false,false,false,30,31,false},{63,3,2,false,false,false,30,31,false}};
    enc::senc::EdgePriorityIndex conditionalIndex(conditional);
    const auto resolved=conditionalIndex.get(conditional.objects,rules,settings);
    expect(resolved->mask(61,false,1)==enc::senc::Full,"DATCVR01 runs before line priority selection");
    expect(resolved->mask(62,false,6)==enc::senc::Full,"SYMINS01 complex line owns the edge");
    expect(resolved->mask(63,false,2)==enc::senc::Full,"an opcode inside TX is not a line");

    std::vector<std::pair<std::size_t,std::size_t>> runs;
    enc::senc::visibleRuns(0,6,enc::senc::Start|enc::senc::End,[&](auto a,auto b){runs.emplace_back(a,b);});
    expect(runs==decltype(runs){{0,1},{5,6}},"split compound edge at hidden interior");
    return 0;
} catch (const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
