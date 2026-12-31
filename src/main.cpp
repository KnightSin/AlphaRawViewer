#include "host.hpp"
#include <shellapi.h>

extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement=1;
__declspec(dllexport) DWORD AmdPowerXpressRequestHighPerformance=1;
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
    HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    int rc=1;
    bool verifyPackage=false;
    c2::fs::path scratch;
    try{
        c2::Launch options;options.instance=instance;options.show=show;
        int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
        if(argv && argc==4 && std::wstring_view(argv[1])==L"--apply-portable"){
            DWORD parent=wcstoul(argv[2],nullptr,10);
            c2::fs::path target=argv[3];
            LocalFree(argv);
            c2::update::applyPortable(parent,target);
            if(SUCCEEDED(com))CoUninitialize();
            return 0;
        }
        if(argv) {
            for(int i=1;i<argc;i++) {
                std::wstring_view arg=argv[i];
                if(arg==L"--check")verifyPackage=true;
                else if(arg==L"--software")options.software=true;
                else if(arg==L"--library")options.request.source=c2::Source::Library;
                else if(!arg.empty()&&options.request.location.empty())options.request.location=arg;
            }
            LocalFree(argv);
        }
        if(verifyPackage) {
            // An isolated, noninteractive installation check. No personal
            // catalog is opened. Exercise the actual shipped DLLs and HWND.
            if(!c2::isRaw(options.request.location)||options.request.source==c2::Source::Library)
                throw c2::Problem("需要一张支持的 RAW 样片");
            auto temp=c2::fs::temp_directory_path()/
                std::format(L"AlphaRawViewer-check-{}-{}",GetCurrentProcessId(),GetTickCount64());
            if(!c2::fs::create_directory(temp))throw c2::Problem("无法创建临时目录");
            scratch=temp;options.test=true;options.show=SW_HIDE;options.data=temp;
            options.request.live=false;
            bool requested=false,passed=false;
            c2::Box region;
            options.presented=[&](HWND hwnd,c2::Workspace& m,c2::PhotoView& view,c2::Graphics&){
                if(!m.issue.empty()||!m.warning.empty()||(!m.scanning&&!m.selected())) {
                    PostMessageW(hwnd,WM_CLOSE,0,0);return;
                }
                if(!m.frame||!m.raw())return;
                if(!requested) {requested=true;PostMessageW(hwnd,WM_KEYDOWN,'D',1);return;}
                if(m.frame->quality!=c2::Quality::Develop || m.frame->reducedRaw || !view.histogram() || view.histogram()->sampled)return;
                if(!region.valid()){
                    auto im=view.layout.image;
                    if(view.histogram()->count==uint64_t(m.frame->w)*m.frame->h && !m.state.selection.localHistogram){
                        if(!m.state.hand || m.state.selection.ratio(m.imageSize())!=c2::Aspect{3,2}){
                            PostMessageW(hwnd,WM_CLOSE,0,0);return;
                        }
                        view.key('Q',false,false); // Read-only diagnostic, even with a caller-supplied RAW.
                        view.press(im.cx(),im.cy());
                        view.release(im.cx()+im.w*.21f,im.cy()+im.h*.2f);
                        region=m.state.roi;
                    }
                    if(!region.valid() || !m.state.selection.localHistogram || !m.state.selection.locked){
                        PostMessageW(hwnd,WM_CLOSE,0,0);
                        return;
                    }
                    PostMessageW(hwnd,WM_APP+9,0,0);
                    return;
                }
                if(!m.state.selection.localHistogram)return;
                auto pixels=c2::toPixels(region,m.frame->w,m.frame->h);
                auto toggle=view.find({c2::Command::HistScope,1});
                bool local=toggle&&toggle->enabled&&view.histogram()->count==uint64_t(pixels.width())*pixels.height();
                view.key(VK_ESCAPE,false,false);
                bool exited=m.state.hand && !m.state.roi.valid() && !m.state.selection.localHistogram;
                view.key('Z',true,false);
                bool restored=!m.state.hand && m.state.selection.localHistogram && m.state.roi==region && m.historyNotice==-1;
                view.key('Z',true,true);
                passed=local && exited && restored && !m.state.roi.valid() && !m.state.selection.localHistogram && m.historyNotice==1;
                PostMessageW(hwnd,WM_CLOSE,0,0);
            };
            c2::runWindow(std::move(options));
            rc=passed?0:2;
        }else if(options.request.source!=c2::Source::Library && c2::passFile(options.request.location))rc=0;
        else{
            options.data=c2::appData();rc=c2::runWindow(std::move(options));
        }
    }catch(const std::exception& e){if(!verifyPackage)MessageBoxW(nullptr,c2::wide(e.what()).c_str(),L"Alpha RAW Viewer",MB_ICONERROR|MB_OK);}
    if(!scratch.empty()){
        std::error_code ec;
        auto parent=c2::fs::temp_directory_path(ec);
        if(!ec && scratch.filename().native().starts_with(L"AlphaRawViewer-check-") &&
            c2::fs::equivalent(scratch.parent_path(),parent,ec))c2::fs::remove_all(scratch,ec);
    }
    if(SUCCEEDED(com))CoUninitialize();
    return rc;
}
