// Exercise the same hit boxes, command dispatch and player drawing code without
// a desktop window. These checks do not depend on the active mouse position.
#include "rts_player_win.cpp"
#include "game_book.hpp"
#include <iostream>
#include <stdexcept>
namespace {
using namespace sy;
using namespace sy::rts;
void require(bool yes,const char* why){if(!yes)throw std::runtime_error(why);}
void render(Match& m,int w,int h){
    m.board=Match::layout(w,h);
    require(m.surface.resize(w,h),"Could not allocate HUD");
    m.buttons.clear();
    m.draw_hud(m.surface.dc);
    for(std::size_t i=0;i<m.buttons.size();++i){
        const auto& a=m.buttons[i];
        const RECT& r=a.bounds;
        require(r.left>=0&&r.top>=0&&r.right<=w&&r.bottom<=h,"Action outside client");
        require(r.right-r.left>=32&&r.bottom-r.top>=27,"Action too small");
        for(std::size_t j=0;j<i;++j){
            RECT overlap{};
            if(IntersectRect(&overlap,&r,&m.buttons[j].bounds)){
                std::cerr<<w<<"x"<<h<<" overlapping actions "<<int(a.button)<<", "<<int(m.buttons[j].button)<<'\n';
                throw std::runtime_error("Overlapping controls");
            }
        }
    }
}
void press(Match& m,Button button,Id type=0){
    for(auto& b:m.buttons)if(b.button==button&&(!type||b.type==type)){
        const auto r=b.bounds;const POINT pos{(r.left+r.right)/2,(r.top+r.bottom)/2};
        m.left_down(pos,false);return;
    }
    throw std::runtime_error("Missing HUD action "+std::to_string(int(button)));
}
Id ally(const Match& m,Id type,int count=0){
    for(auto& e:m.state().entities)if(e.side==human&&e.type==type&&count--==0)return e.id;
    throw std::runtime_error("Missing test unit");
}
void click_unit(Match& m,Id id,bool shift=false,bool twice=false){
    const auto position=m.anchor_of(*m.unit(id));
    m.left_down(position,twice,shift);
    m.left_up(position,shift);
}
void test_controls(){
    auto sample=book::level(0,2);SpriteBank sprites;
    Match m(nullptr,sample.project,sample.look,sprites,*sample.project.skirmish);
    m.board=Match::layout(1280,720);
    m.reset();
    m.sound.set_enabled(false);
    const auto first=ally(m,6),second=ally(m,6,1);
    m.camera.zoom=160;
    for(int i=0;i<4;i++)m.wheel({360,268},30);
    require(m.camera.zoom==170,"High resolution wheel failed to zoom");
    for(int i=0;i<2;i++)m.wheel({1050,268},-60);
    require(m.first==1,"High resolution wheel failed to scroll");
    m.first=0;
    m.camera.zoom=230;
    m.view.center_cell(m.board,m.map,m.camera,{19,23});
    click_unit(m,first);
    require(m.primary()&&m.primary()->id==first,"Click missed the first vehicle");
    click_unit(m,second,true);
    require(m.selection.size()==2,"Shift did not add");
    render(m,1280,720);
    press(m,Button::member,first);
    require(m.selection.size()==1&&m.primary()->id==first,"Portrait did not select first unit");
    m.choose({second},true,true);
    render(m,1280,720);
    for(auto hit:m.buttons)if(hit.button==Button::member&&hit.type==second)
        m.left_down({hit.bounds.left+4,hit.bounds.top+4},false,true);
    require(m.selection.size()==1&&m.primary()->id==first,"Shift portrait did not narrow group");
    m.view.center_cell(m.board,m.map,m.camera,{19,23});
    click_unit(m,second,true);click_unit(m,second,true,true);
    require(m.selection.size()==1&&m.primary()->id==first,"Shift did not remove");
    render(m,1280,720);
    press(m,Button::walk);
    require(m.target_mode==TargetMode::walk,"Move did not enter targeting");
    m.left_down(m.center({24,24}),false);
    require(!m.paused&&m.primary()->action==Command::move&&m.target_mode==TargetMode::automatic,"Opening order failed to start movement");
    m.activate(Button::pause);
    m.direct(m.center({23,24}));
    require(m.paused,"Issuing an order unpaused a deliberately paused match");
    m.key('D');require(m.target_mode==TargetMode::strike,"Attack targeting failed");
    m.key(VK_ESCAPE);
    require(m.primary()&&m.target_mode==TargetMode::automatic,"Cancel lost selection");
    m.key('S');
    require(m.primary()->action==Command::stop,"Stop did not cancel move");
    m.activate(Button::units);
    render(m,1280,720);
    const auto money=m.cash().credits;
    press(m,Button::recipe,6);
    require(m.primary()->id==first&&m.production_line()&&m.cash().credits<money,"Training changed selection or failed");
    render(m,1280,720);
    press(m,Button::undo_queue);
    require(m.cash().credits==money&&!m.production_line(),"Queue cancellation did not refund");
    m.activate(Button::gatherers);
    m.view.center_cell(m.board,m.map,m.camera,m.def.deposits.front().cell);
    render(m,1280,720);
    press(m,Button::mine);
    m.left_down(m.center(m.def.deposits.front().cell),false);
    require(m.primary()->action==Command::harvest,"Gather did not issue harvest");
    m.activate(Button::pause);
    m.key(VK_F1);
    require(m.guide&&m.paused,"F1 must pause solo play");
    render(m,1280,720);
    press(m,Button::resume);
    require(!m.guide&&!m.paused,"Closing guide did not restore simulation state");
    auto at=m.anchor_of(*m.primary());
    m.left_down(at,false);
    for(int i=0;i<12;i++){m.game->step();m.synchronize();}
    m.left_up(at,false);
    require(m.primary()&&m.primary()->id==ally(m,5),"Moving unit lost between press and release");
    m.target_mode=TargetMode::mine;
    m.selection={first,Id(9999999)};
    m.synchronize();
    require(m.target_mode==TargetMode::automatic&&m.selection.size()==1,"Lost harvester trapped selection");
    auto sample_unit=*m.primary();
    sample_unit.action=Command::move;
    sample_unit.destination={27,23};
    for(int tick=1;tick<=2*ticks_per_second+1;++tick)m.travel.record(m.map,sample_unit,tick);
    require(m.waiting(sample_unit),"Blocked route still reported movement");
    sample_unit.x256+=8;
    m.travel.record(m.map,sample_unit,2*ticks_per_second+2);
    require(!m.waiting(sample_unit),"Waiting status survived renewed movement");
}
void scales(){
    auto sample=book::level(0,0);SpriteBank sprites;
    Match m(nullptr,sample.project,sample.look,sprites,*sample.project.skirmish);
    m.board=Match::layout(1440,900);m.reset();m.sound.set_enabled(false);
    for(int factor:{100,125,150,175,200,250,300,400}){
        m.ui.preferred=factor;
        m.resize_view(2560,1440);
        require(m.ui.width>=850&&m.ui.height>=530,"Scaling broke minimum layout");
        render(m,m.ui.width,m.ui.height);
        for(auto hit:m.buttons){
            const auto& r=hit.bounds;
            POINT pt{MulDiv(r.left+r.right,2560,m.ui.width*2),MulDiv(r.top+r.bottom,1440,m.ui.height*2)};
            require(PtInRect(&r,m.ui.logical(pt)),"Physical pointer missed logical button");
        }
    }
    m.ui.preferred=100;
    require(m.ui.adjust(VK_ADD)&&m.ui.preferred==125&&m.ui.adjust(VK_SUBTRACT)&&m.ui.preferred==100,"Scale shortcuts failed");
    require(m.ui.adjust('0')&&m.ui.preferred==m.ui.system_percent,"Scale reset failed");
}
void layouts(){
    auto sample=book::level(0,0);SpriteBank sprites;
    Match m(nullptr,sample.project,sample.look,sprites,*sample.project.skirmish);
    m.board=Match::layout(1440,900);m.reset();m.sound.set_enabled(false);
    for(auto [width,height]:std::initializer_list<std::pair<int,int>>{
        {810,510},{850,530},{880,555},{960,600},{1024,576},{1152,648},{1280,680},{1280,720},{1366,768},{1440,900},{1920,1080},{2560,1440}}){
        m.choose({},false,false);m.train_tab=false;render(m,width,height);
        press(m,Button::units);
        render(m,width,height);
        m.choose({ally(m,5),ally(m,6)},false,true);
        render(m,width,height);press(m,Button::mine);
        render(m,width,height);press(m,Button::abort);
        m.choose({ally(m,4)},false,false);
        render(m,width,height);press(m,Button::controls);
        render(m,width,height);press(m,Button::resume);
    }
}
}
int main()try{
    test_controls();layouts();scales();
    std::cout<<"RTS selection, targeting, queues, pause and HUD hit testing passed across 12 client sizes.\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
