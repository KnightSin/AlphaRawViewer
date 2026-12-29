#include "fixtures.hpp"
#include "capture.hpp"

using namespace test;
namespace c2 {
struct WorkspaceFixture {
    static void welcomeFolder(Workspace& m,const fs::path& path) {
        m.recentFolders_.clear();
        if(!path.empty())m.recentFolders_.push_back({path});
    }
};
}
namespace {
void exercise(const fs::path& src,const fs::path& out,bool warp){
    Temp temp;
    auto gallery=temp.path/L"gallery",data=temp.path/L"prefs";
    makeGallery(src,gallery);
    Browse source{gallery,Source::Folder,{},false,false};
    Graphics gpu(nullptr,1366,768,96,warp);
    {
        Workspace m(data);
        PhotoView ui(m);
        auto& s=m.state;
        CHECK(s.classic);
        Action fired;
        ui.external=[&](Action a){
            fired=a;
            if(a.id==Command::Fullscreen)ui.fullscreen=!ui.fullscreen;
        };
        auto draw=[&](std::wstring name=L""){
            ui.tick();ui.render(gpu,true);
            if(!out.empty()&&!name.empty())capture(*gpu.readback(),out/(name+L".png"));
        };
        auto wait=[&]{
            draw();CHECK(until([&]{ui.tick();return !m.scanning&&(!m.count()||m.frame)&&!m.images.queued();},20000));
            m.xmp.flush(true);m.toast.clear();draw();
        };
        auto key=[&](unsigned k,bool ctrl=false,bool shift=false,bool alt=false,bool caps=false){
            CHECK(ui.key(k,ctrl,shift,false,alt,caps));draw();
        };
        auto click=[&](Command id,int pos=0,bool twice=false){
            auto h=ui.find({id,pos});CHECK(h&&h->enabled);auto b=h->box;
            auto hit=ui.at(b.cx(),b.cy());CHECK(hit&&hit->action==h->action);
            ui.press(b.cx(),b.cy(),twice);ui.release(b.cx(),b.cy());draw();
        };
        for(auto size:{std::array{800,600,96},std::array{1920,1080,144},std::array{1366,768,96}}){
            gpu.resize(size[0],size[1],float(size[2]));
            WorkspaceFixture::welcomeFolder(m,size[0]==800?fs::path{}:temp.path/L"示例照片");
            draw(L"welcome-"+std::to_wstring(size[0]));
            auto scan=ui.find({Command::Library});CHECK(scan);
            auto row=scan->box;
            auto left=ui.at(row.x+2,row.y-27),right=ui.at(row.x+row.w-2,row.y-27);
            CHECK(left&&right&&left->action.id==Command::OpenFolder&&right->action.id==Command::OpenFile);
            auto a=left->box,b=right->box;
            CHECK(a.w==b.w&&a.h==b.h&&a.y==b.y&&b.x-a.x-a.w==8);
            CHECK(a.cx()+b.cx()==2*row.cx()&&!ui.at(row.cx(),a.cy()));
            for(auto h:{left,right}){
                ui.press(h->box.cx(),h->box.cy());ui.release(h->box.cx(),h->box.cy());
                CHECK(fired.id==h->action.id);
            }
        }
        key('O',true);CHECK(fired.id==Command::OpenFolder);
        m.open(source);wait();CHECK(m.index()==0&&m.count()==5);
        key('R',true);CHECK(fired.id==Command::Reveal);
        key('L');CHECK(s.lights==1&&!s.locked);draw(L"dim");
        key('L');CHECK(s.lights==2);key('L',false,true);CHECK(s.lights==1);
        key('L',true,true);CHECK(!s.lights);key('L',true,true);CHECK(s.lights==1);
        key(VK_ESCAPE);CHECK(!s.lights&&!s.grid);
        key('L',true,false,true);CHECK(s.locked);key('X');CHECK(!m.mark().flag);
        key('L',true,false,true);CHECK(!s.locked);
        key('I');CHECK(s.info==1&&s.panel);key('I');CHECK(s.info==2);draw(L"info");
        key('I',true);CHECK(!s.info);key('I',true);CHECK(s.info==2);key('I');CHECK(!s.info);
        key(VK_F8);CHECK(!ui.layout.sidebar.valid()&&ui.layout.film.valid());
        key(VK_TAB,false,true);CHECK(!ui.layout.film.valid()&&!ui.layout.filters.valid());
        key(VK_TAB,false,true);CHECK(ui.layout.film.valid()&&!s.panel);
        key(VK_TAB);CHECK(s.panel);key(VK_F6);CHECK(!ui.layout.film.valid());key(VK_F6);
        key('T');CHECK(!ui.layout.tools.valid());key('T');CHECK(ui.layout.tools.valid());
        key('G');wait();key('J');CHECK(s.gridStyle==2);draw(L"extended");
        key(VK_F6);wait();CHECK(s.grid&&ui.layout.film.valid());
        auto film=ui.layout.film;
        ui.press(ui.layout.pad+ui.layout.tileW*1.5f+8,film.cy(),false,false,false,true);
        ui.release(ui.layout.pad+ui.layout.tileW*1.5f+8,film.cy());draw();
        CHECK(m.pickedCount()==2&&m.picked(0)&&m.picked(1));
        key('D',true,true);key(VK_F6);CHECK(s.grid&&!ui.layout.film.valid());
        key('J');CHECK(s.gridStyle==0);key('J');CHECK(s.gridStyle==1);
        key(VK_SPACE);wait();CHECK(!s.grid&&!s.zoom);
        key(VK_SPACE);wait();CHECK(s.zoom==1);
        key(VK_NEXT);CHECK(s.cy>.5f);key(VK_PRIOR);CHECK(std::abs(s.cy-.5f)<.01f);
        key(VK_SPACE);CHECK(!s.zoom);
        key(VK_OEM_PLUS,true);CHECK(s.zoom>0);key('0',true,false,true);CHECK(s.zoom==1);
        key('0',true,false,true);CHECK(s.zoom==1);key('Z');CHECK(!s.zoom);
        key(VK_RIGHT,true);wait();CHECK(m.index()==1);
        key(VK_LEFT,true);wait();CHECK(m.index()==0);
        key('P',false,false,false,true);wait();CHECK(m.index()==1&&m.marks.get(*m.item(0)->photo).flag==1);
        key('4',false,true,false,true);wait();CHECK(m.index()==1&&m.mark().stars==4);
        key('X',false,true);wait();CHECK(m.index()==2);
        key('Z',true);wait();CHECK(m.index()==1&&m.mark().stars==4&&!m.mark().flag);
        key(VK_OEM_3);CHECK(m.mark().flag==1);key(VK_OEM_3);CHECK(m.mark().flag==-1);
        key(VK_OEM_3);wait();CHECK(!m.mark().flag);
        key(VK_OEM_5);CHECK(!ui.layout.filters.valid());
        key('F',true);CHECK(s.searching&&ui.layout.filters.valid());
        ui.input(L"DSC02416");key('L');key('B');key('F');CHECK(!s.lights&&!m.filter.quick&&!ui.fullscreen);
        key(VK_RETURN);wait();CHECK(m.count()==1);
        key('L',true);wait();CHECK(m.filtersPaused()&&m.count()==5);
        key('L',true);wait();CHECK(!m.filtersPaused()&&m.count()==1&&ui.query()==L"dsc02416");
        ui.action({Command::ResetFilter});wait();
        key('G');key(VK_HOME);wait();key(VK_RIGHT,false,true);key(VK_RIGHT,false,true);
        CHECK(m.index()==0&&m.pickedCount()==3);
        key('B');CHECK(m.marks.inQuick(*m.primary())&&m.marks.inQuick(*m.item(2)->photo));
        key('B',true);wait();CHECK(m.filter.quick&&m.count()==3);draw(L"quick");
        key('B',true,true);wait();CHECK(m.count()==0);
        key('Z',true);wait();CHECK(m.count()==3);key('B',true);wait();CHECK(m.count()==5&&!m.filter.quick);
        key('F');wait();CHECK(s.immersive&&ui.fullscreen&&!s.grid&&!ui.layout.sidebar.valid()&&!ui.layout.bar.valid());
        key(VK_ESCAPE);wait();CHECK(!s.immersive&&!ui.fullscreen&&s.grid&&s.panel);
        key('F',true,true);CHECK(s.immersive&&s.grid);key('F',true,false,true);CHECK(!s.immersive&&!ui.fullscreen&&s.grid);
        key('A',true);key('N');wait();CHECK(s.survey&&m.surveyIndices().size()==5&&!m.batchMarks());
        draw(L"survey");
        click(Command::Select,2);wait();CHECK(m.index()==2&&s.survey);
        key('5');wait();CHECK(m.mark().stars==5&&m.marks.get(*m.item(1)->photo).stars==4);
        click(Command::StackSelect,1);wait();CHECK(m.pickedCount()==4&&!m.picked(1)&&m.index()==2);
        key(VK_LEFT);wait();CHECK(m.index()==0);
        key('F');wait();CHECK(!s.survey&&s.immersive);key('F');wait();CHECK(s.survey&&!s.immersive);
        key('C');wait();CHECK(m.split()&&!s.survey);
        auto primary=m.primary();bool side=m.activeLeft();
        key(VK_DOWN);CHECK(m.activeLeft()!=side&&m.primary()==primary);
        key(VK_TAB);CHECK(!s.panel&&m.primary()==primary);key(VK_TAB);
        key('F');wait();CHECK(!m.split()&&ui.fullscreen);key(VK_ESCAPE);wait();CHECK(m.split()&&!ui.fullscreen);
        key(VK_ESCAPE);wait();CHECK(s.grid&&!m.split());
        key('N');wait();click(Command::Select,3,true);wait();CHECK(!s.survey&&m.index()==3);
        key(VK_SPACE,false,true);wait();CHECK(m.pairedView());
        key(VK_SPACE,false,true);wait();CHECK(!m.pairedView());
        key('D',true,true);key('R');wait();CHECK(m.quickCrop());
        bool lock=s.selection.locked;
        key('A');CHECK(s.selection.locked!=lock);key('A');
        auto ratio=s.selection.ratio(m.imageSize());
        auto flag=m.mark().flag;
        key('X');CHECK(s.selection.ratio(m.imageSize())==ratio.swapped()&&m.mark().flag==flag);
        key('A');CHECK(!s.selection.locked);
        auto image=ui.layout.image;
        float x=image.x+image.w*.25f,y=image.y+image.h*.35f;
        ui.press(x,y);ui.pointer(x+150,y+72,true);ui.release(x+150,y+72);wait();
        auto freeBox=s.roi;CHECK(freeBox.valid());
        key('X');wait();CHECK(!s.selection.locked&&s.roi.w<freeBox.w&&s.roi.h>freeBox.h);
        key('Z',true);wait();CHECK(s.roi==freeBox&&!s.selection.locked&&m.mark().flag==flag);
        key('R',true,false,true);wait();CHECK(!s.roi.valid()&&m.quickCrop());
        key('O');CHECK(s.guide==Guide::Golden);key(VK_RETURN);wait();CHECK(s.hand&&!ui.fullscreen);
        key('Q');key('X');CHECK(!s.hand&&s.temporary&&m.mark().flag==flag);
        key('G');key(VK_SPACE);wait();CHECK(s.hand&&!s.grid&&!s.roi.valid());
        key('G');key('D');wait();CHECK(!s.grid&&m.developing());
        key('D');CHECK(m.developing());key(VK_OEM_5);CHECK(s.compare);key(VK_OEM_5);CHECK(!s.compare);
        key('E');wait();CHECK(!s.develop&&!s.grid);
        for(auto v:{std::array{800,600,96},std::array{1920,1080,144},std::array{3840,2160,192}}){
            gpu.resize(v[0],v[1],float(v[2]));key('A',true);key('N');wait();
            draw(L"survey-"+std::to_wstring(v[0]));key('E');wait();
            key(VK_OEM_2,true);CHECK(s.help);draw(L"keys-"+std::to_wstring(v[0]));
            click(Command::HelpPage,1);CHECK(s.help);
            draw(L"display-"+std::to_wstring(v[0]));key(VK_LEFT);key(VK_ESCAPE);
            CHECK(!s.help&&!s.grid);
        }
        key(VK_F1);click(Command::KeyLayout);CHECK(!s.classic);key(VK_ESCAPE);
        key('L');CHECK(s.locked&&!s.lights);key('L');
        key('B');CHECK(!s.strip);key('I');CHECK(!s.panel);
    }
    {
        Workspace reopened(data);
        CHECK(!reopened.state.classic);
        reopened.open(source);
        CHECK(until([&]{reopened.tick();return !reopened.scanning&&reopened.count()==5;}));
        CHECK(reopened.marks.inQuick(*reopened.item(0)->photo));
        CHECK(!reopened.marks.inQuick(*reopened.item(4)->photo));
        reopened.run({Command::KeyLayout});CHECK(reopened.state.classic);
        for(int i=0;i<9;++i)
            fs::copy_file(gallery/L"DSC02415.ARW",gallery/std::format(L"more-{}.ARW",i));
        PhotoView ui(reopened);reopened.open(source);
        CHECK(until([&]{ui.tick();return !reopened.scanning&&reopened.count()==14;}));
        ui.render(gpu,true);ui.key(VK_HOME,false,false);ui.key('A',true,false);
        ui.key('N',false,false);ui.render(gpu,true);CHECK(reopened.surveyStart()==0);
        ui.key(VK_NEXT,false,false);ui.render(gpu,true);
        CHECK(reopened.surveyStart()==12&&reopened.index()==12&&reopened.pickedCount()==14);
        ui.key(VK_PRIOR,false,false);ui.render(gpu,true);CHECK(reopened.index()==0);
    }
}
}
int wmain(int argc,wchar_t** argv)try{
    CHECK(argc>1);verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    fs::path out=argc>2?argv[2]:L"";
    if(!out.empty())fs::create_directories(out);
    exercise(argv[1],out,false);
    exercise(argv[1],{},true);
    CoUninitialize();std::cout<<passes<<" Classic keyboard checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
