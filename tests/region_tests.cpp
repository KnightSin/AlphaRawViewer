#include "fixtures.hpp"
#include "capture.hpp"

using namespace test;
namespace {
bool closeEnough(float x,float y) {return std::abs(x-y)<.000003f;}
struct Viewer {
    Graphics gpu{nullptr,1366,768,96};
    Workspace m;
    PhotoView ui{m};
    ViewState& s=m.state;
    fs::path gallery,output;
    Viewer(const fs::path& root,const fs::path& out):m(root/L"data"),gallery(root/L"影集"),output(out) {}
    void draw(std::wstring_view name=L""){
        ui.tick();ui.render(gpu,true);
        if(!name.empty() && !output.empty())capture(*gpu.readback(),output/(std::wstring(name)+L".png"));
    }
    void ready(){
        draw();
        CHECK(until([&]{ui.tick();return !m.scanning && m.frame && m.settled() &&
            m.frame->quality!=Quality::Fast && !m.images.queued();},14000));
        draw();
    }
    void resize(int w,int h,int dpi=96){gpu.resize(w,h,float(dpi));draw();}
    void press(unsigned code,bool ctrl=false,bool shift=false,bool repeat=false){
        CHECK(ui.key(code,ctrl,shift,repeat));draw();
    }
    void undo(){press('Z',true);}
    void redo(){press('Z',true,true);}
    Box control(Command id,int arg=0,bool enabled=true){
        auto hit=ui.find({id,arg});
        if(!hit || hit->enabled!=enabled)std::cerr<<"unexpected control "<<int(id)<<" "<<arg<<"\n";
        CHECK(hit && hit->enabled==enabled);
        auto b=hit->box;
        CHECK(b.x>=0 && b.y>=0 && b.x+b.w<=ui.layout.all.w+.5f && b.y+b.h<=ui.layout.all.h+.5f);
        auto top=ui.at(b.cx(),b.cy());CHECK(top && top->action==hit->action);
        return b;
    }
    void click(Command id,int arg=0){
        auto b=control(id,arg);
        ui.press(b.cx(),b.cy());ui.release(b.cx(),b.cy());draw();
    }
    Box screen(){return projectRegion(s.roi,ui.layout.image);}
    void drag(float x,float y,float dx,float dy,bool shift=false){
        ui.press(x,y,false,false,shift);CHECK(ui.dragging());
        for(int i=1;i<=30;++i)ui.pointer(x+dx*i/30,y+dy*i/30,true,shift);
        ui.release(x+dx,y+dy,shift);draw();
    }
    void notice(std::wstring_view name,int dir,std::wstring_view message){
        CHECK(m.historyNotice==dir && m.toast.find(message)!=m.toast.npos);
        CHECK(m.toast.starts_with(dir>0?L"前进":L"后退"));
        std::this_thread::sleep_for(150ms);draw(name);
        CHECK(m.toastOpacity()>.95f && ui.timer()>0);
        CHECK(!ui.at(ui.layout.canvas.cx(),ui.layout.canvas.y+ui.layout.canvas.h-36));
    }
    void ratio(Aspect target){
        CHECK(s.selection.locked && s.selection.ratio(m.imageSize())==target);
        CHECK(s.roi.valid() && std::abs(s.roi.w/s.roi.h*m.imageSize().value()/target.value()-1)<.000004);
    }
    void freeForm(){
        m.open({gallery/L"DSC02418.ARW"});ready();
        CHECK(m.index()==3 && m.count()==5 && !m.canUndo() && !m.canRedo());
        CHECK(s.hand && !s.roi.valid() && !s.selection.localHistogram && s.selection.locked);
        CHECK(s.selection.ratio(m.imageSize())==Aspect{3,2});
        CHECK(!ui.find({Command::RatioLock}) && !ui.find({Command::RatioMenu}));
        control(Command::Undo,0,false);control(Command::Redo,0,false);
        draw(L"hand-default-1366");
        press('Z');
        auto canvas=ui.layout.canvas;
        drag(canvas.cx(),canvas.cy(),52,36);
        CHECK(s.cx<.5f && s.cy<.5f && !s.roi.valid() && !m.canUndo());
        press('Z');click(Command::Area);
        CHECK(!s.hand && s.selection.locked && !s.selection.localHistogram);
        control(Command::HistScope,1,false);control(Command::ExitArea,0,false);
        press('H',false,true);CHECK(!s.selection.localHistogram);m.toast.clear();
        auto image=ui.layout.image;
        drag(image.x+image.w*.24f,image.y+image.h*.21f,image.w*.44f,image.h*.28f);
        ratio({3,2});
        ui.pointer(-1,-1,false);
        draw(L"hand-ratio-1366");
        for(auto [w,h,dpi]:std::array{std::tuple{800,580,96},std::tuple{900,580,96},
                std::tuple{1520,960,96},std::tuple{1920,1080,144}}){
            resize(w,h,dpi);
            auto toggle=control(Command::RatioLock),menu=control(Command::RatioMenu);
            auto guides=control(Command::GuideMenu),flip=control(Command::RatioFlip),clear=control(Command::ClearArea);
            auto save=control(Command::ExitArea);
            CHECK(guides.x>flip.x+flip.w&&guides.x+guides.w<clear.x&&clear.x+clear.w<save.x);
            CHECK(toggle.w>=98 && toggle.x+toggle.w<menu.x);
            CHECK(ui.find({Command::RatioLock})->tip.find(L"裁切比例")!=std::wstring::npos);
            if(w==900)draw(L"hand-ratio-900");
            if(w==1520)draw(L"hand-ratio-1520");
        }
        resize(1280,960,192);
        control(Command::RatioLock);control(Command::GuideMenu);control(Command::ClearArea);control(Command::ExitArea);
        auto group=control(Command::StackSettings);
        CHECK(group.x>control(Command::ColorFilter,5).cx()&&group.cx()<control(Command::Sort).x);
        CHECK(control(Command::Search).cy()<control(Command::StarsFilter,1).y);
        draw(L"crop-200");
        resize(1366,768);
        undo();CHECK(!s.roi.valid() && !s.hand && s.selection.locked && !m.canUndo());
        m.toast.clear();press('Q');CHECK(s.temporary && !s.selection.localHistogram);click(Command::HistScope,0);click(Command::RatioLock);
        CHECK(!s.selection.locked && !s.selection.localHistogram);
        control(Command::RatioMenu,0,false);
        std::cout<<"PASS startup Hand pans without selection; Area opens locked 3:2; toggle fits 800..1920 including 150% DPI; unlock leaves full histogram\n";
        auto im=ui.layout.image;
        auto full=*ui.histogram();
        CHECK(!full.sampled && full.count==7008ULL*4672);
        ui.press(im.x+.19f*im.w,im.y+.2f*im.h);
        for(int i=1;i<=24;++i){
            ui.pointer(im.x+(.19f+i*.015f)*im.w,im.y+(.2f+i*.019f)*im.h,true);
            if(i%6==0){
                draw();CHECK(!m.canUndo() && ui.histogram()->revision==full.revision);
                CHECK(ui.histogram()->bins==full.bins && !ui.histogram()->sampled);
            }
        }
        ui.release(im.x+.55f*im.w,im.y+.656f*im.h);
        ui.pointer(-1,-1,false);draw(L"region-free-1366");
        Box first=s.roi,b=screen();
        CHECK(first.valid() && m.canUndo() && ui.histogram()->revision==full.revision);
        for(int dx:{-1,0,1})for(int dy:{-1,0,1}){
            auto cursor=ui.regionCursor(b.cx()+dx*b.w/2,b.cy()+dy*b.h/2);
            auto expected=!dx&&!dy?IDC_SIZEALL:!dx?IDC_SIZENS:!dy?IDC_SIZEWE:dx==dy?IDC_SIZENWSE:IDC_SIZENESW;
            CHECK(cursor==expected);
        }
        undo();CHECK(!s.roi.valid() && !m.canUndo() && m.canRedo());
        redo();CHECK(s.roi==first && !m.canRedo());
        drag(b.cx(),b.cy(),37,17);
        auto moved=s.roi;
        CHECK(first.w==moved.w && first.h==moved.h && closeEnough(moved.x-first.x,37/im.w));
        CHECK(ui.histogram()->revision==full.revision);
        undo();CHECK(s.roi==first);
        drag(b.x+b.w,b.cy(),0,22);CHECK(s.roi==first && m.canRedo());
        press('Y',true);CHECK(s.roi==moved);
        b=screen();drag(b.x+b.w,b.cy(),16,25);
        CHECK(s.roi.x==moved.x && s.roi.y==moved.y && s.roi.h==moved.h && s.roi.w>moved.w);
        auto edge=s.roi;b=screen();drag(b.x,b.y,-24,-21);
        CHECK(s.roi.w>edge.w && s.roi.h>edge.h && closeEnough(s.roi.x+s.roi.w,edge.x+edge.w));
        auto corner=s.roi;b=screen();drag(b.cx(),b.y,15,-9,true);
        CHECK(s.roi.x==corner.x && s.roi.w==corner.w && closeEnough(s.roi.cy(),corner.cy()) && s.roi.h>corner.h);
        auto base=s.roi;b=screen();
        float x=b.x+b.w,y=b.y+b.h;
        ui.press(x,y);ui.pointer(x+24,y+17,true);auto normal=s.roi;
        CHECK(ui.modifier(true));draw(L"region-shift-1366");
        CHECK(closeEnough(base.cx(),s.roi.cx()) && closeEnough(base.cy(),s.roi.cy()));
        CHECK(s.roi.w>normal.w && s.roi.h>normal.h);
        CHECK(ui.modifier(false) && s.roi==normal);
        CHECK(ui.modifier(true));ui.release(x+24,y+17,true);draw();
        auto changed=s.roi;
        click(Command::Undo);CHECK(s.roi==base);
        notice(L"region-undo-1366",-1,L"还原选框大小");
        resize(1024,660);
        click(Command::Redo);CHECK(s.roi==changed);
        notice(L"region-redo-1024",1,L"缩放选框");
        CHECK(until([&]{ui.tick();return m.historyNotice==1 && m.toastOpacity()<.9f && m.toastOpacity()>.1f;},2000));
        CHECK(until([&]{ui.tick();return m.toast.empty();},600) && m.historyNotice==0);
        resize(1019,620);CHECK(control(Command::Undo).w==26 && control(Command::Redo,0,false).w==26);
        resize(1020,620);CHECK(control(Command::Undo).w==56 && control(Command::Redo,0,false).w==56);
        resize(1366,768);
        b=screen();ui.press(b.cx(),b.cy());ui.pointer(b.cx()+28,b.cy(),true);CHECK(s.roi!=changed);
        undo();CHECK(ui.dragging() && s.roi!=changed);
        press(VK_ESCAPE);CHECK(!ui.dragging() && s.roi==changed && !s.hand);
        ui.press(b.cx(),b.cy());ui.pointer(0,0,true);ui.cancelDrag();CHECK(s.roi==changed);
        undo();CHECK(s.roi==base);redo();CHECK(s.roi==changed);
        std::cout<<"PASS persistent selection, 8 cursors + move, Shift edge/corner, modifier transitions, drag cancel, no-op and one step per release\n";
        std::cout<<"PASS Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y, footer clicks and 1019/1020 DIP breakpoint, directional action + filename toast, click-through, plateau, intermediate fade and automatic expiry\n";
        click(Command::HistScope,1);
        CHECK(s.selection.localHistogram && ui.histogram() && !ui.histogram()->sampled);
        auto reference=analyzeCPU(*m.frame,changed);
        CHECK(ui.histogram()->count==reference.count && ui.histogram()->bins==reference.bins);
        b=screen();drag(b.cx(),b.cy(),48,36);
        CHECK(ui.histogram()->count==reference.count && ui.histogram()->bins!=reference.bins);
        CHECK(ui.histogram()->bins==analyzeCPU(*m.frame,s.roi).bins);
        auto local=s.roi;
        // Switch scope while a local GPU result is still in flight.
        ui.press(screen().cx(),screen().cy());
        ui.pointer(screen().cx()-36,screen().cy(),true);ui.render(gpu,false);
        ui.cancelDrag();press('H',false,true);
        CHECK(s.roi==local && !s.selection.localHistogram && ui.histogram()->bins==full.bins);
        press('H',false,true);CHECK(s.selection.localHistogram);
        press(VK_ESCAPE);CHECK(!s.roi.valid() && s.hand && !s.selection.localHistogram);
        CHECK(ui.histogram()->count==full.count);
        resize(1024,660);draw(L"region-wait-1024");
        undo();CHECK(s.roi==local && !s.hand && s.selection.localHistogram);redo();CHECK(!s.roi.valid() && s.hand && !s.selection.localHistogram);
        press('Q');CHECK(!s.hand&&s.temporary&&!s.selection.localHistogram);
        ui.press(ui.layout.image.cx(),ui.layout.image.cy());
        ui.pointer(ui.layout.image.cx()+60,ui.layout.image.cy()-60,true);
        press(VK_ESCAPE);CHECK(!s.roi.valid() && s.hand);
        undo();CHECK(s.roi==local && !s.hand);
        ui.right(screen().cx(),screen().cy());draw();
        CHECK(!s.roi.valid() && !s.hand && !s.selection.localHistogram && ui.histogram()->count==full.count);
        control(Command::HistScope,1,false);
        undo();CHECK(s.roi==local);
        std::cout<<"PASS one Esc while dragging rolls back without a history step; one Esc on a released box clears and switches to hand; undo restores edit mode and the same box\n";
        std::cout<<"PASS full histogram unchanged during drag when off; local all 1026 bins match CPU before/after move, stale GPU result discarded; Esc exits and right click clears\n";
    }
    void ratios(){
        auto initial=s.roi;
        click(Command::RatioLock);ratio({3,2});
        CHECK(closeEnough(initial.cx(),s.roi.cx()) && closeEnough(initial.cy(),s.roi.cy()));
        click(Command::RatioMenu);CHECK(ui.ratioOpen());
        for(int i=0;i<int(commonRatios.size());i++)control(Command::RatioPreset,i);
        click(Command::RatioPreset,0);ratio(m.imageSize());
        click(Command::RatioFlip);ratio(m.imageSize().swapped());
        click(Command::RatioMenu);click(Command::RatioPreset,1);ratio({1,1});
        control(Command::RatioFlip,0,false);
        click(Command::RatioMenu);click(Command::RatioPreset,8);ratio({16,9});
        auto landscape=s.roi;
        click(Command::RatioFlip);ratio({9,16});
        auto portrait=s.roi;
        undo();CHECK(s.roi==landscape);ratio({16,9});
        redo();CHECK(s.roi==portrait);ratio({9,16});
        click(Command::RatioMenu);click(Command::RatioField);
        press('0');ui.input(L"0");draw(L"region-invalid-1024");
        control(Command::RatioApply,0,false);press(VK_RETURN);CHECK(ui.ratioOpen() && m.mark()==Mark{});
        press('A',true);ui.input(L"7");press(VK_TAB);press('5');ui.input(L"5");press(VK_RETURN);
        CHECK(!ui.ratioOpen() && s.selection.preset==-1 && m.mark()==Mark{});
        ratio({7,5});
        click(Command::RatioMenu);click(Command::RatioField);
        ui.input(L"１９２０ × １０８０");draw();click(Command::RatioApply);
        ratio({1920,1080});
        CHECK(m.marks.setting("selection.custom")==L"1920:1080");
        click(Command::RatioMenu);click(Command::RatioField);
        auto prior=s.roi;
        press('Z',true);press(VK_ESCAPE);CHECK(!ui.ratioOpen() && !s.hand && s.roi==prior);ratio({1920,1080});
        std::cout<<"PASS Esc in custom field dismisses the menu only; photo, selection and ratio unchanged\n";
        click(Command::RatioMenu);
        auto outside=ui.find({Command::Undo})->box;
        ui.press(outside.cx(),outside.cy());ui.release(outside.cx(),outside.cy());draw();
        CHECK(!ui.ratioOpen());ratio({1920,1080});
        click(Command::RatioMenu);click(Command::RatioPreset,8);
        resize(1366,768);
        ui.pointer(-1,-1,false);draw(L"region-local-1366");
        click(Command::RatioMenu);draw(L"region-menu-1366");
        resize(900,580);draw(L"region-menu-900");
        click(Command::RatioPreset,7);ratio({4,5});
        auto b=screen();auto center=s.roi;
        drag(b.x,b.cy(),-22,19,true);ratio({4,5});
        CHECK(closeEnough(s.roi.cx(),center.cx()) && closeEnough(s.roi.cy(),center.cy()));
        b=screen();drag(b.x+b.w,b.y+b.h,1400,900);ratio({4,5});
        CHECK(s.roi.x+s.roi.w<=1 && s.roi.y+s.roi.h<=1);
        press('R',false,true);CHECK(!s.selection.locked && s.roi.valid());
        undo();ratio({4,5});redo();CHECK(!s.selection.locked);
        press('R',false,true);click(Command::RatioMenu);click(Command::RatioPreset,8);
        click(Command::ClearArea);
        CHECK(!s.roi.valid() && s.selection.locked && !s.hand);
        auto im=ui.layout.image;
        drag(im.x+.73f*im.w,im.y+.74f*im.h,-.32f*im.w,-.4f*im.h);
        ratio({16,9});resize(3840,2160,144);
        draw(L"region-4k150");
        CHECK(ui.layout.all.w==2560 && ui.layout.tools.h==36);
        press('Z');CHECK(s.zoom==1);
        b=screen();drag(b.cx(),b.cy(),9,-14);ratio({16,9});
        auto edited=s.roi;
        resize(1366,768);
        auto canvas=ui.layout.canvas,oldImage=ui.layout.image;
        ui.press(canvas.cx(),canvas.cy(),false,true);
        ui.pointer(canvas.cx()+890,canvas.cy()+460,true);
        ui.release(canvas.cx()+890,canvas.cy()+460);
        draw(L"region-pan-1366");
        CHECK(!s.hand && s.zoom==1 && s.roi==edited && ui.layout.image.x>oldImage.x && ui.layout.image.y>oldImage.y);
        float x=canvas.cx(),y=canvas.cy();
        ui.press(x,y,false,true);ui.pointer(x+20,y,true);ui.release(x,y);
        CHECK(s.zoom==1); // Returning to the press point is still a drag.
        ui.press(x,y,false,true);ui.cancelDrag();ui.release(x,y);CHECK(s.zoom==1);
        ui.press(x,y,false,true);ui.pointer(x+1,y-1,true);CHECK(s.zoom==1);
        ui.release(x+1,y-1);draw();
        CHECK(!s.zoom && s.cx==.5f && s.cy==.5f && !s.hand && s.roi==edited && !ui.dragging());
        undo();CHECK(s.roi!=edited);redo();CHECK(s.roi==edited);
        std::cout<<"PASS middle click fits and middle drag pans without changing the selection, tool or history\n";
        std::cout<<"PASS 16 choices, original, swap, custom input validation, focus isolation and persistence, Shift+R, ratio undo, constrained drag and 4K 150% / 100% zoom\n";
    }
    void history(){
        auto old=s.roi;
        auto a=m.primary();
        press('4');press('8');press('P');CHECK(m.mark()==Mark{4,3,1});
        click(Command::Select,1);ready();
        CHECK(m.index()==1 && !s.roi.valid() && m.mark()==Mark{});
        auto b=m.primary();
        undo();CHECK(m.primary()==a && s.roi==old && m.mark()==Mark{4,3,1});
        notice(L"region-photo-undo-1366",-1,L"DSC02418.ARW");
        ready();
        CHECK(ui.key('L',true,false,false,true));CHECK(!m.canUndo() && m.canRedo());
        undo();CHECK(m.toast.find(L"防误标")!=m.toast.npos && m.mark()==Mark{4,3,1});
        redo();CHECK(m.primary()==b && !s.roi.valid() && m.canUndo());
        undo();CHECK(m.primary()==a && s.roi==old && !m.canUndo());
        CHECK(ui.key('L',true,false,false,true));ready();
        undo();CHECK(m.mark()==Mark{4,3,0} && s.roi==old);
        undo();CHECK(m.mark()==Mark{4,0,0});undo();CHECK(m.mark()==Mark{});
        redo();redo();redo();CHECK(m.mark()==Mark{4,3,1} && m.canRedo());
        press('P');CHECK(m.canRedo());
        press('5');CHECK(!m.canRedo() && m.mark().stars==5);
        press('G');press(VK_F8);CHECK(s.grid && !s.panel);
        click(Command::Select,0);CHECK(m.index()==0);
        click(Command::Undo);CHECK(m.primary()==a && s.grid && s.roi==old);
        click(Command::Redo);CHECK(m.index()==0 && s.grid);
        notice(L"region-grid-1366",1,L"DSC02415.ARW");
        press(VK_F8);control(Command::HistScope,1,false);
        press('E');ready();
        press(VK_RIGHT);press(VK_RIGHT,false,false,true);press(VK_RIGHT,false,false,true);
        CHECK(m.index()==3);undo();CHECK(m.index()==0);redo();CHECK(m.index()==3);
        press(VK_LEFT);press(VK_LEFT);CHECK(m.index()==1);undo();CHECK(m.index()==2);
        undo();CHECK(m.index()==3);redo();redo();CHECK(m.index()==1);
        m.open({gallery/L"DSC02418.ARW"});ready();
        CHECK(m.primary()==a && m.hasPair() && m.markable());
        press(VK_SPACE,false,true);ready();CHECK(m.pairedView());
        undo();CHECK(!m.pairedView() && m.primary()==a);redo();CHECK(m.pairedView());
        m.open({a->path});ready();CHECK(!m.pairedView());
        undo();CHECK(m.pairedView());redo();CHECK(!m.pairedView());
        click(Command::Preset,2);CHECK(s.preset==2);
        undo();CHECK(!s.hasGrade());redo();CHECK(s.preset==2);
        m.loadCube(cubeFile(gallery.parent_path()));
        CHECK(until([&]{ui.tick();return bool(s.custom);}));
        auto cube=s.custom;undo();CHECK(!s.custom && s.preset==2);
        redo();CHECK(s.custom==cube && s.preset==2);
        click(Command::ResetGrade);CHECK(!s.hasGrade());
        undo();CHECK(s.custom==cube && s.preset==2);redo();CHECK(!s.hasGrade());
        std::cout<<"PASS chronological photo + selection + stars/colors/flags replay, lock, no-op, redo branching, grid with hidden sidebar, filmstrip, key repeats, same-source open, paired JPEG, LUT and preview history\n";
        ready();auto frame=m.frame;
        click(Command::Sort);
        CHECK(m.primary()==a && m.index()==1 && m.frame==frame && m.markable());
        press(VK_RIGHT);auto other=m.primary();
        click(Command::Sort);CHECK(m.primary()==other);
        undo();CHECK(m.primary()==a && m.index()==3);
        press(VK_F5);ready();CHECK(m.primary()->cache==a->cache);
        redo();CHECK(m.primary()->cache==other->cache);
        undo();CHECK(m.primary()->cache==a->cache);
        ready();click(Command::StarsFilter,5);
        CHECK(m.count()==1 && m.primary()->cache==a->cache);
        if(s.hand)press('R'); // E returns to browsing in the Classic layout.
        auto im=ui.layout.image;
        drag(im.cx(),im.cy(),im.w*.25f,im.h*.25f);
        auto saved=s.roi;CHECK(saved.valid());
        m.open({b->path});ready();
        CHECK(!m.filter.active() && m.count()==5 && m.primary()->cache==b->cache && !s.roi.valid());
        undo();CHECK(m.filter.stars==5 && m.count()==1 && m.primary()->cache==a->cache && s.roi==saved);
        redo();CHECK(m.count()==5 && m.primary()->cache==b->cache && !s.roi.valid());
        undo();ready();CHECK(m.filter.stars==5 && m.count()==1 && s.roi==saved && m.markable());
        press('0');CHECK(!m.count() && !m.primary() && m.canUndo());
        click(Command::Undo);CHECK(m.mark().stars==5 && m.count()==1 && s.roi==saved);
        click(Command::Redo);CHECK(m.count()==0);
        undo();CHECK(m.mark().stars==5 && s.roi==saved);
        click(Command::ResetFilter);CHECK(m.count()==5);
        press('F',true);ui.input(L"DSC02416");draw();
        CHECK(m.count()==1 && m.primary()->cache==b->cache);
        undo();CHECK(s.searching && m.count()==1);
        press(VK_ESCAPE);undo();
        CHECK(m.primary()->cache==a->cache && !s.roi.valid() && ui.query()==m.filter.query);
        redo();CHECK(s.roi==saved);
        press('G');undo();CHECK(!s.grid && !s.roi.valid());
        redo();CHECK(s.roi==saved);
        m.open({gallery/L"旁观.jpeg"});ready();
        CHECK(!m.raw() && !m.canUndo() && !m.canRedo());
        int start=m.index();press(start?VK_LEFT:VK_RIGHT);CHECK(m.index()!=start);
        undo();CHECK(m.index()==start);redo();CHECK(m.index()!=start);
        std::cout<<"PASS sort, refresh, external open of a hidden photo restores previous filter and region on undo, zero results, search isolation, grid, standalone JPEG and source reset\n";
        CHECK(m.marks.flush());
    }
    void changesOnDisk(){
        // Only these isolated fixture copies are renamed/replaced.
        const auto arw=gallery/L"DSC02418.ARW",jpeg=gallery/L"DSC02418.JpG";
        m.open({arw,Source::Folder,{},false,false});ready();
        press(VK_SPACE,false,true);ready();CHECK(m.pairedView());undo();ready();
        fs::rename(jpeg,gallery.parent_path()/L"archived.jpg");
        fs::copy_file(gallery/L"旁观.jpeg",jpeg);
        redo();CHECK(!m.pairedView() && !m.canRedo() && m.toast.find(L"跳过")!=m.toast.npos);
        auto first=gallery/L"DSC02415.ARW",renamed=gallery/L"renamed.ARW";
        m.open({first});ready();
        auto identity=m.primary()->file.id;
        press('2');CHECK(m.mark().stars==2);
        press(VK_RIGHT);ready();
        fs::rename(first,renamed);
        press(VK_F5);ready();
        undo();CHECK(m.primary()->path==renamed && m.primary()->file.id==identity && m.mark().stars==2);
        CHECK(m.toast.find(L"renamed.ARW")!=m.toast.npos);
        undo();CHECK(m.mark().stars==0);redo();CHECK(m.mark().stars==2);
        fs::rename(renamed,gallery.parent_path()/L"archived.ARW");
        fs::copy_file(gallery/L"DSC02416.ARW",renamed);
        press(VK_F5);ready();
        CHECK(m.primary()->file.id!=identity && m.mark()==Mark{});
        undo();CHECK(m.toast.find(L"跳过")!=m.toast.npos && m.mark()==Mark{});
        std::cout<<"PASS same-volume rename follows file identity, changed JPEG and same-name ARW replacement safely skipped\n";
    }
    void depth(){
        constexpr int limit=2048,changes=limit+9;
        CHECK(m.count()==5);
        int start=m.index();
        for(int i=1;i<=changes;++i)m.select((start+i)%m.count());
        for(int i=1;i<=limit;++i){
            CHECK(m.canUndo());
            m.run({Command::Undo});
            CHECK(m.index()==(start+changes-i)%m.count());
        }
        CHECK(!m.canUndo() && m.canRedo());
        m.run({Command::Undo});CHECK(m.toast.find(L"没有可后退")!=m.toast.npos);
        for(int i=1;i<=limit;++i){
            CHECK(m.canRedo());
            m.run({Command::Redo});
            CHECK(m.index()==(start+changes-limit+i)%m.count());
        }
        CHECK(!m.canRedo() && m.canUndo());
        m.run({Command::Redo});CHECK(m.toast.find(L"没有可前进")!=m.toast.npos);
        std::cout<<"PASS 2057 separate photo selections, newest 2048 undone and redone in order, directional empty-stack messages\n";
    }
};
}
int wmain(int argc,wchar_t** argv)try{
    if(argc<2)throw Problem("Usage: c2_region_tests SAMPLES [CAPTURES]");
    verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    Temp temp;
    makeGallery(argv[1],temp.path/L"影集");
    {
        Viewer v(temp.path,argc>2?argv[2]:fs::path{});
        std::cout<<"GPU "<<utf8(v.gpu.deviceName())<<"\n";
        v.freeForm();v.ratios();v.history();v.changesOnDisk();v.depth();
    }
    {
        Workspace restored(temp.path/L"data");
        CHECK(restored.state.selection.custom==Aspect{1920,1080});
        CHECK(restored.state.hand && restored.state.selection.locked && !restored.state.selection.localHistogram);
        CHECK(restored.state.selection.ratio({4672,7008})==Aspect{3,2});
        CHECK(!restored.canUndo() && !restored.canRedo());
    }
    CoUninitialize();
    std::cout<<"PASS "<<passes<<" application checks including relaunch defaults\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
