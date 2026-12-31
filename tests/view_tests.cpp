#include "fixtures.hpp"
#include "capture.hpp"

using namespace test;
namespace {
void delayedDetail(const fs::path& gallery,const fs::path& data){
    Workspace m(data,{},512*MiB);
    m.open({gallery});
    CHECK(until([&]{m.tick();return !m.scanning && m.frame && m.count()==5;},10000));
    int target=-1;
    for(int i=0;i<m.count();++i)
        if(i!=m.index() && m.item(i)->photo->meta.fullPreview)target=i;
    CHECK(target>=0);
    auto p=m.item(target)->photo;
    auto previous=m.frame;
    bool ready=false;
    m.prepareDetails=[&](const FramePtr& f,const FramePtr&){return std::array{!f || ready,true};};
    m.select(target);m.askFull();
    CHECK(until([&]{
        m.tick();
        return m.images.get(p,Quality::Full).frame && m.images.get(p,Quality::Fast).frame;
    },10000));
    m.tick();
    CHECK(m.frame!=previous && m.frame==m.images.get(p,Quality::Fast).frame);
    ready=true;m.tick();
    CHECK(m.frame==m.images.get(p,Quality::Full).frame);
    auto full=m.frame;
    FramePtr requested;
    m.prepareDetails=[&](const FramePtr& f,const FramePtr&){
        requested=f;
        return std::array{!f || f->quality!=Quality::Develop,true};
    };
    m.run({Command::Develop});
    CHECK(until([&]{m.tick();return requested && requested->quality==Quality::Develop;},15000));
    CHECK(m.frame==full);
    m.run({Command::Embedded});
    CHECK(m.frame==full && requested==full);
    m.prepareDetails={};
}
void exercise(const fs::path& src,const fs::path& out,bool software) {
    Temp temp;
    auto gallery=temp.path/L"gallery";
    makeGallery(src,gallery);
    if(!software)delayedDetail(gallery,temp.path/L"delayed");
    if(!out.empty())fs::create_directories(out);
    Graphics gpu(nullptr,1366,768,96,software);
    std::cout<<"Device "<<utf8(gpu.deviceName())<<std::endl;
    Workspace m(temp.path/L"data");
    m.state.classic=false; // Keep checking original comparison shortcuts including Tab.
    PhotoView ui(m);
    auto& s=m.state;
    auto& l=ui.layout;
    auto draw=[&](const wchar_t* name=nullptr){
        ui.tick();ui.render(gpu,true);
        if(name&&!out.empty())capture(*gpu.readback(),out/(std::wstring(name)+L".png"));
    };
    auto key=[&](unsigned k,bool ctrl=false,bool shift=false){CHECK(ui.key(k,ctrl,shift));};
    auto click=[&](Command id,int n=0,bool twice=false,bool shift=false,bool ctrl=false){
        auto h=ui.find({id,n});
        CHECK(h && h->enabled && ui.at(h->box.cx(),h->box.cy())->action==h->action);
        auto b=h->box;
        ui.press(b.cx(),b.cy(),twice,false,shift,ctrl);ui.release(b.cx(),b.cy(),shift);
    };
    auto settle=[&]{
        draw();
        CHECK(until([&]{ui.tick();return !m.scanning && m.frame && (!m.split()||m.otherFrame) &&
            m.settled() && !m.images.queued();},20000));
        draw();
        CHECK(m.issue.empty() && m.otherIssue.empty());
    };
    draw();
    CHECK(!ui.find({Command::SideBySide})->enabled);
    m.open({gallery});
    CHECK(until([&]{ui.tick();return !m.scanning && m.count()==5;}));
    settle();
    key('G');settle();
    CHECK(s.grid && m.frame->quality==Quality::Thumb && !m.split());
    auto first=m.primary();
    auto serial=m.thumb(0)->serial;
    for(int i=0;i<m.count();++i){
        auto t=m.thumb(i);
        CHECK(t && !t->reducedRaw && t->quality==Quality::Thumb && t->w==404 && t->h==270);
    }
    key('P');key('5');key('8');key(VK_RIGHT);draw();key('3');key('7');key('X');
    key(VK_HOME);draw(L"grid-1366");
    click(Command::Select,3,false,true);draw();
    CHECK(m.pickedCount()==4 && m.primary()==first && !m.split());
    key('D',true,true);
    click(Command::Select,3,false,false,true);draw();
    CHECK(m.pickedCount()==2 && m.picked(0) && m.picked(3));
    key('C');settle();
    CHECK(m.split() && !s.grid && m.index()==3 && m.otherPhoto()==first && !m.activeLeft());
    CHECK(m.frame->serial!=m.otherFrame->serial && m.thumb(0)->serial==serial);
    CHECK(!ui.find({Command::Jpeg})->enabled && !ui.find({Command::Area})->enabled);
    CHECK(!ui.find({Command::HistScope,1})->enabled);
    CHECK(l.viewport.x>l.otherViewport.x && l.viewport.w>400 && l.image.valid() && l.otherImage.valid());
    key('4');key('6');draw(L"compare-1366");
    CHECK(m.mark()==Mark{4,1,0} && m.marks.get(*first)==Mark{5,3,1});
    key('L');key('X');CHECK(m.mark().flag==0);key('L');m.toast.clear();
    key(VK_RIGHT);CHECK(m.index()==4 && m.otherPhoto()==first);
    key('P');CHECK(m.mark().flag==0);
    draw();key('P');CHECK(m.mark().flag==1);
    key('Z',true);CHECK(m.mark().flag==0);
    key('Z',true);CHECK(m.index()==3 && m.otherPhoto()==first);
    key('Z',true,true);CHECK(m.index()==4 && m.otherPhoto()==first);
    key('Z',true,true);CHECK(m.mark().flag==1);
    key(VK_HOME);CHECK(m.index()==1 && m.otherIndex()==0);
    key(VK_LEFT);CHECK(m.index()==1 && m.otherIndex()==0);
    settle();
    auto clickPane=[&](Box b){
        ui.press(b.cx(),b.cy());ui.release(b.cx(),b.cy());draw();
    };
    clickPane(l.otherViewport);
    CHECK(m.index()==0 && m.activeLeft() && m.otherIndex()==1);
    CHECK(m.mark()==Mark{5,3,1} && m.markable());
    m.toast.clear();settle();draw(L"current-x-1366");
    key(VK_TAB);draw();CHECK(m.index()==1 && !m.activeLeft());
    click(Command::SwapSides);draw();CHECK(m.index()==1 && m.activeLeft());
    click(Command::SwapSides);draw();
    click(Command::Promote);settle();CHECK(m.index()==2 && m.otherIndex()==1 && !m.activeLeft());
    key('Z',true);settle();CHECK(m.index()==1 && m.otherIndex()==0);
    key('Z',true,true);settle();CHECK(m.index()==2 && m.otherIndex()==1);
    key('Z');settle();
    CHECK(s.zoom==1 && l.image.w==m.imageSize().w && l.otherImage.w==m.imageSize(true).w);
    auto r=l.viewport;
    ui.press(r.cx(),r.cy());ui.pointer(r.cx()+55,r.cy()-47,true);ui.release(r.cx()+55,r.cy()-47);
    draw(L"zoom-1366");
    CHECK(s.cx<.5f && s.cy>.5f);
    for(bool other:{false,true}){
        auto v=other?l.otherViewport:l.viewport,im=other?l.otherImage:l.image;
        CHECK(std::abs(im.x+im.w*s.cx-v.cx())<1 && std::abs(im.y+im.h*s.cy-v.cy())<1);
    }
    ui.wheel(l.otherViewport.cx(),l.otherViewport.cy(),1,false);
    draw();CHECK(s.zoom>1 && m.index()==2);
    auto z=s.zoom,cx=s.cx;
    key(VK_RIGHT);settle();CHECK(m.index()==3 && m.otherIndex()==1 && s.zoom==z && s.cx==cx);
    auto other=l.otherViewport;
    ui.press(other.cx(),other.cy(),false,true);ui.release(other.cx()+18,other.cy());draw();
    CHECK(s.zoom==z && s.cx<cx && m.index()==3 && m.otherIndex()==1);
    ui.press(other.cx(),other.cy(),false,true);ui.release(other.cx(),other.cy());draw();
    CHECK(!s.zoom && s.cx==.5f && s.cy==.5f && m.index()==3 && m.otherIndex()==1);
    CHECK(l.image.w<=l.viewport.w && l.otherImage.w<=other.w);
    key('Z');draw();CHECK(s.zoom==1);
    key('0',true);draw();CHECK(s.zoom==0);
    click(Command::Preset,4);draw();CHECK(m.applied() && m.applied(true)==m.applied());
    auto hold=ui.find({Command::Compare})->box;
    ui.press(hold.cx(),hold.cy());draw();
    CHECK(s.compare && m.split() && !m.applied() && !m.applied(true));
    draw(L"hold-1366");
    ui.release(0,0);draw();CHECK(!s.compare && m.split() && m.applied());
    key('D');settle();
    CHECK(m.frame->quality==Quality::Develop && m.otherFrame->quality==Quality::Develop);
    CHECK(m.thumb(0)->serial==serial);
    draw(L"raw-1366");
    auto counts=m.images.starts();
    key('G');settle();
    CHECK(s.grid && !m.split() && s.develop && !m.applied() && !m.otherFrame);
    for(int i=0;i<10;++i){key(i%2?VK_HOME:VK_END);draw();CHECK(m.frame->quality==Quality::Thumb);}
    auto now=m.images.starts();
    for(auto q:{Quality::Develop,Quality::Fast,Quality::Full})CHECK(counts[int(q)]==now[int(q)]);
    std::cout<<"PASS embedded grid and film, Shift range, Ctrl selection, C comparison, active marks and lock, skipping fixed, undo/redo, linked zoom and drag, both RAW, hold original, zero new grid fast/full/develop jobs"<<std::endl;
    click(Command::Embedded);settle();CHECK(!s.grid && !s.develop);
    draw(L"single-1366");
    click(Command::ResetGrade);draw();click(Command::SideBySide);settle();
    CHECK(m.index()==1 && m.otherIndex()==0);
    for(int width:{800,900,954,955,999,1000,1024,1139,1140,1200,1269,1270,1366,1399,1400,1600,1920,3840}){
        int height=width<1024?580:width<1600?768:width<3840?1080:2160;
        gpu.resize(width,height,96);
        draw(width==900?L"compare-900":width==1920?L"compare-1920":nullptr);
        CHECK(l.viewport.w>=260 && l.viewport.h>=360);
        std::vector<Box> seen;
        for(auto& h:ui.hits()) {
            auto b=h.box;
            if(!b.valid() || b.y>=l.canvas.y || (b.y>=l.bar.h && b.x>=l.sidebar.x))continue;
            CHECK(b.x>=0 && b.y>=0 && b.x+b.w<=width+.1f && b.y+b.h<=l.canvas.y+.1f);
            for(auto t:seen)CHECK(t.x>=b.x+b.w||t.x+t.w<=b.x||t.y>=b.y+b.h||t.y+t.h<=b.y);
            CHECK(ui.at(b.cx(),b.cy())->action==h.action);seen.push_back(b);
        }
        for(auto cmd:{Command::Single,Command::SideBySide,Command::Grid}){
            auto button=ui.find({cmd});CHECK(button && button->enabled && button->box.w==31 && !button->tip.empty());
        }
    }
    gpu.resize(1920,1080,144);draw(L"compare-150pct");
    CHECK(l.viewport.w>450);
    gpu.resize(1366,768,96);draw();
    auto active=m.primary(),fixed=m.otherPhoto();
    ui.action({Command::Sort});draw();CHECK(m.primary()==active && m.otherPhoto()==fixed);
    ui.action({Command::Refresh});settle();
    CHECK(m.primary()->cache==active->cache && m.otherPhoto()->cache==fixed->cache);
    m.filterText(m.primary()->path.stem().native());draw();
    CHECK(!m.split() && m.count()==1 && !ui.find({Command::SideBySide})->enabled && !m.otherFrame);
    key('C');CHECK(!m.split());ui.action({Command::ResetFilter});draw();
    key(VK_END);key('C');settle();CHECK(m.index()==3 && m.otherIndex()==4);
    key(VK_ESCAPE);draw();CHECK(!m.split() && !s.grid);
    key('G');settle();click(Command::Single);settle();CHECK(!s.grid);
    key('C');draw();key('E');draw();CHECK(!m.split());
    m.open({gallery/L"旁观.jpeg"});
    CHECK(until([&]{ui.tick();return !m.scanning && !m.raw() && m.count()==2;}));
    key('C');settle();CHECK(m.split() && !m.raw() && !m.markable());
    key('G');settle();CHECK(!m.split() && m.frame->quality==Quality::Thumb);
    std::cout<<"PASS 800..3840 DIP toolbar and 150% scaling, sort, refresh, filter invalidation, final pair, mode shortcuts and standalone JPEG"<<std::endl;
    auto dense=temp.path/L"more";
    fs::create_directory(dense);
    for(int i=0;i<42;++i)
        fs::copy_file(src/std::format(L"{}.ARW",6865+i%5),dense/std::format(L"DSC{:05}.ARW",i));
    m.open({dense,Source::Folder,{},false,false});key('G');
    CHECK(until([&]{ui.tick();return !m.scanning && m.count()==42;}));
    key(VK_HOME);
    settle();
    CHECK(l.gridBar.valid() && m.markable());
    draw(L"grid-rows-1366");
    ui.press(l.gridBar.cx(),l.gridBar.cy());
    ui.pointer(l.gridBar.cx(),l.canvas.y+l.canvas.h,true);ui.release(l.gridBar.cx(),l.canvas.y+l.canvas.h);
    settle();
    CHECK(l.last==41 && l.first>0 && !m.markable());
    key('P');CHECK(m.mark().flag==0);m.toast.clear();
    int anchor=l.first+2*l.columns;
    auto cell=ui.find({Command::Select,anchor})->box;
    ui.wheel(cell.cx(),cell.cy(),1,true);settle();
    CHECK(l.first>0 && ui.find({Command::Select,anchor}));
    click(Command::Select,anchor);draw();CHECK(m.index()==anchor && m.markable());
    key('C');settle();CHECK(m.otherIndex()==anchor && m.index()==anchor+1);
    std::cout<<"PASS multi-row grid, drag scrollbar, offscreen mark protection, Ctrl-wheel anchor and pair selection"<<std::endl;
    m.shutdown();
}
}
int wmain(int argc,wchar_t** argv)try{
    if(argc<2)throw Problem("Usage: c2_view_tests SAMPLES [CAPTURES] [--software]");
    verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    exercise(argv[1],argc>2?argv[2]:fs::path{},argc>3 && std::wstring_view(argv[3])==L"--software");
    CoUninitialize();std::cout<<"PASS "<<passes<<" view checks\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
