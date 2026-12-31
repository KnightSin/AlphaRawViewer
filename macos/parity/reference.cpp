// Only this driver is new. c2ui, c2graphics, c2core and WIC capture are
// compiled from the original Windows release in a separate checkout.
#include "fixtures.hpp"
#include "capture.hpp"
#include "geometry.hpp"

using namespace test;
namespace {
void run(const fs::path& src,const fs::path& out){
    fs::create_directories(out);
    Temp temp;
    auto gallery=temp.path/L"gallery";
    fs::create_directories(gallery);
    for(int i=1;i<=3;i++){
        fs::copy_file(src/L"iss030e122639.NEF",gallery/std::format(L"Nikon-{:02}.NEF",i));
        fs::copy_file(src/L"IMG_0483_craw.CR3",gallery/std::format(L"Canon-{:02}.CR3",i));
    }
    Graphics gpu(nullptr,1366,768,96,true); // D3D11 WARP, offscreen on hosted runners
    Workspace m(temp.path/L"prefs");
    PhotoView ui(m);
    std::ofstream geometry(out/L"geometry.csv");
    std::ofstream states(out/L"states.csv");
    auto settle=[&]{
        ui.tick();ui.render(gpu,true);
        CHECK(until([&]{
            ui.tick();
            return !m.scanning&&m.frame&&(!m.split()||m.otherFrame)&&!m.images.queued();
        },30000));
        m.xmp.flush(true);
        m.toast.clear();ui.render(gpu,true);
    };
    auto captureScene=[&](const char* name,int w=1366,int h=768){
        gpu.resize(w,h,96);
        settle();settle();
        CHECK(m.primary()&&m.frame);
        CHECK(m.warning.empty()&&m.issue.empty()&&!m.problemCount());
        auto mark=m.mark();
        states<<name<<','<<utf8(m.primary()->path.filename().native())<<','
              <<(m.split()?utf8(m.otherPhoto()->path.filename().native()):"-")<<','
              <<m.count()<<','<<m.index()<<','<<m.state.grid<<','<<m.pickedCount()<<','
              <<mark.flag<<','<<mark.stars<<','<<mark.color<<'\n';
        CHECK(states);
        capture(*gpu.readback(),out/(std::string(name)+".png"));
        parity::record(geometry,name,ui.layout,ui.hits());
        std::cout<<"Windows 3.2.0 "<<name<<" "<<w<<"x"<<h<<" "<<ui.hits().size()<<" hits"<<std::endl;
    };
    m.open({gallery,Source::Folder,{},false,false});settle();
    CHECK(m.count()==6 && m.state.classic);
    // The first file to be scanned can differ by filesystem. Reproduce
    // the same visit and back/forward stack before checking availability.
    m.select(3);m.select(0);
    ui.action({Command::Undo});CHECK(m.index()==3);
    ui.action({Command::Redo});CHECK(m.index()==0 && !m.canRedo());
    settle();
    CHECK(m.primary()->path.filename()==L"Nikon-01.NEF");
    captureScene("single");
    captureScene("compact",900,650);
    captureScene("wide",1920,1080);
    ui.action({Command::Flag,1});ui.action({Command::Stars,4});ui.action({Command::Color,3});
    CHECK(m.mark()==Mark{4,3,1});
    captureScene("marked");
    ui.action({Command::Grid});ui.action({Command::GridDetails});
    CHECK(m.state.grid&&m.state.gridStyle==2);
    captureScene("grid");
    ui.action({Command::PairWith,3});
    CHECK(m.split()&&m.index()==3&&!m.activeLeft());
    captureScene("compare");
    ui.action({Command::Single});ui.action({Command::FlagFilter,1});
    CHECK(m.count()==1);
    captureScene("filtered");
}
}
int wmain(int argc,wchar_t** argv)try{
    CHECK(argc==3);
    verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    run(argv[1],argv[2]);CoUninitialize();
    std::cout<<"PASS Windows 3.2.0 reference, "<<passes<<" checks\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
