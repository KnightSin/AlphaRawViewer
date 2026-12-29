#include "fixtures.hpp"
#include "capture.hpp"

using namespace test;
static void exercise(const fs::path& src,const fs::path& output) {
    Temp temp;
    auto path=temp.path/L"frame.ARW";
    fs::copy_file(src/L"6868.ARW",path);
    auto original=Input(path).version();
    if(!output.empty())fs::create_directories(output);
    Workspace m(temp.path/L"test-data");
    PhotoView ui(m);
    Graphics g(nullptr,1366,768,96);
    auto render=[&](){ui.tick();ui.render(g,true);};
    auto save=[&](std::wstring_view name){
        if(!output.empty())capture(*g.readback(),output/(std::wstring(name)+L".png"));
    };
    auto key=[&](int k,bool ctrl=false,bool shift=false){CHECK(ui.key(k,ctrl,shift));render();};
    auto saveNotice=[&](std::wstring_view name){
        if(output.empty())return;
        CHECK(until([&]{ui.tick();return m.historyNotice && m.toastOpacity()>.99f;},1200));
        render();save(name);
    };
    m.open({path,Source::Folder,{},false,false});
    CHECK(until([&]{ui.tick();return m.frame && m.settled() && !m.scanning && m.images.queued()==0;},12000));
    render();CHECK(m.markable());
    key('4');key('8');
    auto validate=[&](int v){
        CHECK(m.mark()==Mark{4,3,v});
        CHECK(m.primary()->path==path);
        CHECK(Input(path).version()==original);
    };
    validate(0);
    struct Step { int key,value; std::wstring_view tip,action; };
    constexpr Step steps[]{{'P',1,L"留用照片",L"旗标设为留用"},{'U',0,L"清除旗标",L"清除旗标"},
                           {'X',-1,L"标为排除",L"旗标设为排除"},{'U',0,L"清除旗标",L"清除旗标"}};
    for(auto [w,h,dpi]:std::array{std::tuple{1366,768,96},std::tuple{900,580,96},std::tuple{1024,660,96},std::tuple{1280,825,120},
              std::tuple{2049,1152,144},std::tuple{2732,1536,192}}) {
        g.resize(w,h,float(dpi));ui.pointer(-1,-1,false);render();
        float end=0;
        for(auto a:std::array{Action{Command::ResetFilter},Action{Command::FlagFilter,1},Action{Command::FlagFilter,0},
                             Action{Command::FlagFilter,-1},Action{Command::StarsFilter,1},Action{Command::ColorFilter,1},
                             Action{Command::PairFilter},Action{Command::Sort}}) {
            auto hit=ui.find(a);CHECK(hit && hit->enabled);
            auto b=hit->box;
            CHECK(b.x>=end && b.x+b.w<=ui.layout.filters.w);
            auto actual=ui.at(b.cx(),b.cy());CHECK(actual && actual->action==a);
            end=b.x+b.w;
        }
        if(!output.empty() && (w==900 || w==1024 || dpi==144))CHECK(until([&]{ui.tick();return m.toast.empty();},3500));
        if(w==1024) {
            auto visibleModel=[&](){
                for(auto& h:ui.hits())if(h.tip.find(L"ILCE-7CM2")!=std::wstring::npos &&
                       h.box.x>ui.layout.sidebar.x && h.box.h>0)return true;
                return false;
            };
            CHECK(!visibleModel());
            auto side=ui.layout.sidebar;
            ui.wheel(side.cx(),side.cy(),-4,false);render();
            CHECK(visibleModel());save(L"flag-scroll");
            ui.wheel(side.cx(),side.cy(),4,false);render();CHECK(!visibleModel());
        }
        for(int mode:{0,1,2}) {
            for(auto step:steps) {
                auto hit=ui.find({Command::Flag,step.value});
                CHECK(hit && hit->enabled && hit->tip.starts_with(step.tip));
                CHECK(hit->tip.find(wchar_t(step.key))!=std::wstring::npos);
                if(step.key=='X')CHECK(hit->tip.find(L"保留原片")!=std::wstring::npos);
                if(step.key=='U')CHECK(hit->tip.find(L"保留星级和颜色")!=std::wstring::npos);
                auto b=hit->box;
                CHECK(b.w>=68 && b.h>=24);
                auto x=mode==2?b.x+b.w-15:b.cx()-10;
                auto actual=ui.at(x,b.cy());CHECK(actual && actual->action==hit->action);
                if(mode){
                    ui.press(x,b.cy());ui.release(x,b.cy());render();
                }else key(step.key);
                validate(step.value);
                if(!mode && w==1366 && step.value==1)save(L"flag-pick");
                if(!mode && w==1366 && step.value==-1)save(L"flag-reject");
                if(!mode && w==900 && step.value==-1)save(L"flag-minimum");
                if(!mode && w==1024 && step.value==-1)save(L"flag-compact");
                if(!mode && dpi==144 && step.value==1)save(L"flag-150");
            }
        }
        ui.pointer(-1,-1,false);render();
        CHECK(m.historyHint(false).find(steps[2].action)!=std::wstring::npos);
        key('Z',true);validate(-1);
        CHECK(m.toast.find(steps[2].action)!=std::wstring::npos);
        CHECK(m.historyHint(true).find(steps[3].action)!=std::wstring::npos);
        if(w==1366)saveNotice(L"flag-undo");
        key('Z',true,true);validate(0);
        CHECK(m.toast.find(steps[3].action)!=std::wstring::npos);
        if(w==1366)saveNotice(L"flag-redo");
        CHECK(ui.key('L',true,false,false,true));key('P');key('X');validate(0);
        auto disabled=ui.find({Command::Flag,1});
        CHECK(disabled && !disabled->enabled);
        if(w==1366)save(L"flag-locked");
        CHECK(ui.key('L',true,false,false,true));
        std::cout<<w<<"x"<<h<<" @ "<<dpi<<" dpi PASS P / U / X / U keyboard, label and keycap clicks, tooltips, undo, redo, lock\n";
    }
    g.resize(1366,768,96);key('P');key('U');validate(0);
    CHECK(m.historyHint(false).find(steps[0].action)!=std::wstring::npos);
    key('Z',true);validate(1);CHECK(m.toast.find(steps[0].action)!=std::wstring::npos);
    key('Z',true,true);validate(0);
    for(int value:{1,0,-1}){
        auto hit=ui.find({Command::FlagFilter,value});
        CHECK(hit && hit->tip.find(L"可多选")!=std::wstring::npos);
    }
    CHECK(m.marks.flush());
    if(!output.empty()){
        CHECK(until([&]{ui.tick();return m.toast.empty();},3500));
        render();save(L"flag-neutral");
        auto clear=ui.find({Command::Flag,0})->box;
        ui.pointer(clear.cx(),clear.cy(),false);
        std::this_thread::sleep_for(570ms);
        render();save(L"flag-tip");
        ui.pointer(-1,-1,false);key(VK_F1);save(L"flag-help");key(VK_ESCAPE);

        // Record real widget pixels from three consecutive native frames at 150% DPI.
        // No separate mock drawing path is used for the release comparison.
        g.resize(2049,1152,144);
        Frame rows;
        for(int k:{'U','P','X'}) {
            key(k);
            auto first=ui.find({Command::Flag,1})->box;
            auto last=ui.find({Command::Flag,-1})->box;
            auto screen=g.readback();
            int x=int((first.x-9)*g.scale()),y=int((first.y-7)*g.scale());
            int width=int((last.x+last.w-first.x+18)*g.scale()),height=int((first.h+14)*g.scale());
            CHECK(x>=0 && y>=0 && x+width<=screen->w && y+height<=screen->h);
            CHECK(!rows.w || rows.w==width);
            rows.w=width;rows.h+=height;
            for(int j=0;j<height;++j) {
                const auto* p=screen->pixels.data()+4*((y+j)*screen->w+x);
                rows.pixels.insert(rows.pixels.end(),p,p+4*width);
            }
        }
        capture(rows,output/L"flag-states.png");
        key('U');validate(0);
    }
    std::cout<<"PASS stars, color, current photo, file identity, size and modification time preserved\n";
    auto gallery=temp.path/L"筛选";
    makeGallery(src,gallery,3);
    g.resize(1024,660,96);ui.pointer(-1,-1,false);
    m.open({gallery,Source::Folder,{},false,false});
    CHECK(until([&]{ui.tick();return !m.scanning && m.count()==3;},10000));
    for(int i=0;i<3;++i) {
        ui.action({Command::Select,i});
        CHECK(until([&]{ui.tick();return m.index()==i && m.frame && m.settled();},10000));
        render();CHECK(m.markable());key(steps[i].key);CHECK(m.mark().flag==steps[i].value);
    }
    auto click=[&](Action action){
        auto hit=ui.find(action);
        CHECK(hit && hit->enabled);
        auto b=hit->box;
        auto actual=ui.at(b.cx(),b.cy());CHECK(actual && actual->action==action);
        ui.press(b.cx(),b.cy());ui.release(b.cx(),b.cy());render();
    };
    auto toggle=[&](int flag){click({Command::FlagFilter,flag});};
    auto expect=[&](std::initializer_list<int> flags){
        CHECK(m.total()==3 && m.count()==(flags.size()?int(flags.size()):3));
        int n=0;
        for(int flag:{1,0,-1}){
            bool selected=std::find(flags.begin(),flags.end(),flag)!=flags.end();
            CHECK(m.filter.flagSelected(flag)==selected);
            if(!flags.size()||selected)CHECK(m.marks.get(*m.item(n++)->photo).flag==flag);
        }
        CHECK(m.filter.active()==(flags.size()!=0));
        CHECK(m.filter.needsMark()==(flags.size()==1||flags.size()==2));
    };
    auto ready=[&]{
        ui.pointer(-1,-1,false);render();
        CHECK(until([&]{ui.tick();return m.frame && (m.state.grid||m.settled()) && m.images.queued()==0;},10000));
        render();
    };
    auto rejectedPhoto=m.primary();
    m.toast.clear();expect({});
    toggle(0);expect({0});ready();save(L"filter-neutral");
    toggle(1);expect({1,0});ready();save(L"flag-filter");
    // All three stay independently selected. Turning off one yields its complement.
    toggle(-1);expect({1,0,-1});ready();save(L"filter-all-three");
    toggle(0);expect({1,-1});ready();save(L"filter-marked");
    toggle(1);expect({-1});
    toggle(0);expect({0,-1});ready();save(L"filter-neutral-rejected");
    toggle(-1);expect({0});
    toggle(0);expect({});
    toggle(1);expect({1});
    toggle(0);expect({1,0});
    g.resize(1366,768,96);ready();save(L"filter-combined");
    if(!output.empty()){
        for(auto [flag,name]:std::array{std::pair{1,L"filter-tip-pick"},std::pair{0,L"filter-tip"},std::pair{-1,L"filter-tip-reject"}}){
            auto b=ui.find({Command::FlagFilter,flag})->box;
            ui.pointer(b.cx(),b.cy(),false);
            std::this_thread::sleep_for(570ms);
            render();save(name);ui.pointer(-1,-1,false);
        }
    }
    key('G');ready();save(L"filter-grid");
    for(auto [w,h,dpi]:std::array{std::tuple{800,600,96},std::tuple{2049,1152,144}}){
        g.resize(w,h,float(dpi));ready();
        float end=0;
        for(auto a:std::array{Action{Command::ResetFilter},Action{Command::FlagFilter,1},Action{Command::FlagFilter,0},
              Action{Command::FlagFilter,-1},Action{Command::StarsFilter,1},Action{Command::StarsFilter,5},
              Action{Command::ColorFilter,1},Action{Command::ColorFilter,5},Action{Command::PairFilter},
              Action{Command::StackSettings},Action{Command::Sort}}){
            auto hit=ui.find(a);CHECK(hit && hit->enabled);
            auto b=hit->box;
            CHECK(b.x>=end && b.x+b.w<=ui.layout.filters.w);
            auto actual=ui.at(b.cx(),b.cy());CHECK(actual && actual->action==a);
            end=b.x+b.w;
        }
        toggle(0);expect({1});toggle(0);expect({1,0});ready();
        save(w==800?L"filter-small":L"filter-150");
        std::cout<<w<<"x"<<h<<" @ "<<dpi<<" dpi PASS filter row hit targets, toggle U, restore P+U, grouping and sort visible\n";
    }
    g.resize(1366,768,96);key('E');ready();
    auto keep=m.primary();
    m.open({rejectedPhoto->path});render();expect({});CHECK(m.primary()==rejectedPhoto);
    key('Z',true);expect({1,0});CHECK(m.primary()==keep);
    key('Z',true,true);expect({});CHECK(m.primary()==rejectedPhoto);
    key('Z',true);expect({1,0});ready();
    key('X');CHECK(m.count()==1 && m.filter.flagSelected(1) && m.filter.flagSelected(0));
    key('Z',true);expect({1,0});CHECK(m.primary()==keep);
    key('C');ready();CHECK(m.split());
    toggle(-1);expect({1,0,-1});CHECK(m.split());
    toggle(-1);expect({1,0});CHECK(m.split());
    key('E');ready();
    key('F',true);ui.input(L"DSC024");key(VK_RETURN);
    click({Command::StarsFilter,5});CHECK(!m.count());
    toggle(0);CHECK(!m.count() && m.filter.stars==5 && m.filter.query==L"dsc024");
    toggle(1);CHECK(!m.count() && m.filter.stars==5 && m.filter.query==L"dsc024");
    click({Command::StarsFilter,5});CHECK(m.count()==3 && m.filter.active());
    toggle(0);toggle(-1);CHECK(m.count()==2);
    click({Command::ResetFilter});expect({});CHECK(ui.query().empty());
    m.toast.clear();ready();save(L"filter-reset");
    CHECK(ui.key('L',true,false,false,true));toggle(0);expect({0});toggle(-1);expect({0,-1});CHECK(ui.key('L',true,false,false,true));
    click({Command::ResetFilter});expect({});
    CHECK(m.marks.flush());
    std::cout<<"PASS visible compact filter row, scroll to camera metadata and return\n";
    std::cout<<"PASS all 8 flag filter states: independent P/U/X switches, union, deselect, reset, no modifier keys\n";
    std::cout<<"PASS active filters survive grid, compare, marking, history, lock, search and an empty star intersection\n";
    std::cout<<"PASS "<<passes<<" checks\n";
}
int wmain(int argc,wchar_t** argv) try {
    if(argc<2)throw Problem("usage: c2_flag_tests SAMPLES [OUTPUT]");
    verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    exercise(fs::absolute(argv[1]),argc>2?fs::absolute(argv[2]):fs::path{});
    CoUninitialize();return 0;
}catch(const std::exception& ex){std::cerr<<ex.what()<<"\n";return 1;}
