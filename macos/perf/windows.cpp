// Build against c2host from the exact Windows v3.2.0 tree.
#include "host.hpp"
#include "driver.hpp"
using namespace c2;

int wmain(int argc,wchar_t** argv)try{
    perf::require(argc==4,"expected mode, gallery and per-run data directory");
    const std::wstring_view mode=argv[1];
    fs::path path=argv[2];
    if(mode==L"raw" || mode==L"jpeg"){
        Browse request{path,mode==L"raw"?Source::Folder:Source::Jpeg};
        request.live=false;
        Message last;
        auto start=Clock::now();
        double first=0;
        scan(request,1,argv[3],{},[&](Message&& update){
            if(!first && !update.items.empty())first=perf::ms(start);
            if(update.type==Update::Complete)last=std::move(update);
        });
        auto total=perf::ms(start);
        perf::require(last.type==Update::Complete && last.info.warning.empty() && !last.info.unreadable,"scan failed");
        std::vector<PhotoPtr> photos;
        for(auto& item:last.items)photos.push_back(item.photo);
        perf::verifyScan(photos,mode==L"raw",int(last.info.rejected),first,total);
        return 0;
    }
    perf::Navigation trial(path);
    if(mode==L"decode"){trial.decodeOnly();return 0;}
    verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    Launch launch;
    launch.instance=GetModuleHandleW(nullptr);
    launch.request.location=trial.expected.front()->path;
    launch.request.live=false;
    launch.data=argv[3];
    launch.test=true;launch.show=SW_HIDE;
    bool done=false;
    launch.presented=[&](HWND hwnd,Workspace& m,PhotoView&,Graphics& gpu){
        if(m.scanning || !m.frame || done)return;
        if(!trial.started()){
            perf::require(m.count()==perf::count && m.index()==0,"initial selection");
            std::cout<<"Adapter "<<utf8(gpu.deviceName())<<" "<<utf8(gpu.diagnostics())<<std::endl;
            trial.start([hwnd](bool forward){
                auto key=forward?VK_RIGHT:VK_LEFT;
                PostMessageW(hwnd,WM_KEYDOWN,key,1);
                PostMessageW(hwnd,WM_KEYUP,key,0xC0000001);
            });
        }else if(trial.presented(m.index(),m.primary(),m.frame,m.images)){
            done=true;
            PostMessageW(hwnd,WM_CLOSE,0,0);
        }
    };
    perf::require(runWindow(std::move(launch))==0 && done,"incomplete Windows navigation");
    CoUninitialize();
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
