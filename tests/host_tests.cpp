#include "fixtures.hpp"
#include "host.hpp"
#include <dwmapi.h>
#include <numeric>

using namespace test;
namespace {
double stamp(){return std::chrono::duration<double,std::milli>(Clock::now().time_since_epoch()).count();}
struct Result {
    double start=0,enter=0,visible=0,complete=0,close=0,done=0,exit=0;
    std::wstring device;
    std::string trace;
};
void key(HWND hwnd,int code) {
    PostMessageW(hwnd,WM_KEYDOWN,code,1);
    PostMessageW(hwnd,WM_KEYUP,code,0xC0000001);
}
int child(const fs::path& path,const fs::path& data,int kind,bool software,Result& times) {
    times.enter=stamp();
    verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    int stage=kind==1?-3:0;
    Launch options;
    options.instance=GetModuleHandleW(nullptr);options.show=SW_HIDE;
    const auto jpeg=path.parent_path()/L"旁观.jpeg";
    bool sentJpeg=false,sentRaw=false;
    options.data=data;
    if(kind!=3)options.request.location=path;
    options.test=true;options.software=software;
    options.trace=[&](const char* event){times.trace+=std::format("{}={:.2f} ",event,stamp()-times.enter);};
    options.firstPhoto=[&](HWND,const Workspace& m){
        times.visible=stamp();
        CHECK(m.frame && m.primary()->path.filename()==(kind==3?jpeg:path).filename());
    };
    options.presented=[&](HWND h,Workspace& m,PhotoView& ui,Graphics& gpu) {
        // Exercise the existing-instance message that Explorer's Open With
        // dispatches, targeting only this isolated test HWND.
        if(kind==3 && !sentRaw) {
            auto send=[&](const fs::path& file){
                auto name=file.native();
                COPYDATASTRUCT data{fileMessage,DWORD((name.size()+1)*sizeof(wchar_t)),name.data()};
                CHECK(SendMessageW(h,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&data))==TRUE);
            };
            if(!sentJpeg){
                CHECK(!m.frame && m.total()==0 && !m.markable());
                CHECK(ui.find({Command::Menu}) && ui.find({Command::OpenFile}));
                sentJpeg=true;
                send(jpeg);
            }else if(m.frame && !m.scanning){
                CHECK(m.count()==2 && m.primary()->path.filename()==jpeg.filename());
                CHECK(!m.raw() && !m.markable() && m.modeLabel()==L"JPEG");
                ui.action({Command::Stars,5});
                CHECK(m.mark()==Mark{} && !m.canUndo());
                sentRaw=true;
                send(path);
            }
            return;
        }
        if(!m.frame)return;
        if(!times.complete){
            times.complete=stamp();
            times.device=gpu.deviceName();
            CHECK(m.primary()->path.filename()==path.filename());
        }
        if(kind==0) {
            if(!times.close){times.close=stamp();PostMessageW(h,WM_CLOSE,0,0);}
            return;
        }
        if(kind==2) {
            if(stage==0){key(h,'D');stage++;}
            else if(stage==1&&m.developing()&&m.images.queued()) {
                stage++;
                SetTimer(h,450,60,[](HWND wnd,UINT,UINT_PTR id,DWORD){
                    KillTimer(wnd,id);PostMessageW(wnd,WM_KEYDOWN,'5',1);
                });
            }else if(stage==2&&m.mark().stars==5){
                times.close=stamp();PostMessageW(h,WM_CLOSE,0,0);stage++;
            }
            return;
        }
        if(m.scanning)return;
        auto click=[&](Command command,int arg=0){
            auto hit=ui.find({command,arg});
            CHECK(hit && hit->enabled);
            auto point=MAKELPARAM(int(hit->box.cx()*gpu.scale()),int(hit->box.cy()*gpu.scale()));
            PostMessageW(h,WM_LBUTTONDOWN,MK_LBUTTON,point);
            PostMessageW(h,WM_LBUTTONUP,0,point);
        };
        if(stage<0){
            // Exercise the non-client path on the isolated test HWND only.
            // Keep the window cloaked even when SW_MAXIMIZE sets WS_VISIBLE.
            auto point=[&](float x,float y,int hit){
                POINT p{LONG(x*gpu.scale()),LONG(y*gpu.scale())};
                CHECK(ClientToScreen(h,&p));
                LPARAM screen=MAKELPARAM(p.x,p.y);
                CHECK(SendMessageW(h,WM_NCHITTEST,0,screen)==hit);
                return screen;
            };
            auto box=ui.find({Command::Maximize})->box;
            auto screen=point(box.cx(),box.cy(),HTMAXBUTTON);
            auto client=MAKELPARAM(int(box.cx()*gpu.scale()),int(box.cy()*gpu.scale()));
            if(stage==-3){
                BOOL cloak=TRUE;
                CHECK(SUCCEEDED(DwmSetWindowAttribute(h,DWMWA_CLOAK,&cloak,sizeof(cloak))));
                ShowWindow(h,SW_HIDE);
                CHECK(!IsZoomed(h)&&!ui.maximized);
                SendMessageW(h,WM_NCLBUTTONDOWN,HTMAXBUTTON,screen);
                SendMessageW(h,WM_LBUTTONUP,0,MAKELPARAM(20,50));
                CHECK(!IsZoomed(h)&&GetCapture()!=h);
                SendMessageW(h,WM_NCLBUTTONDOWN,HTMAXBUTTON,screen);
                CHECK(GetCapture()==h);
                SendMessageW(h,WM_LBUTTONUP,0,client);
                CHECK(IsZoomed(h)&&GetCapture()!=h);
            }else if(stage==-2){
                CHECK(IsZoomed(h)&&ui.maximized);
                RECT area{};GetClientRect(h,&area);
                MapWindowPoints(h,nullptr,reinterpret_cast<POINT*>(&area),2);
                MONITORINFO info{sizeof(info)};
                CHECK(GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&info));
                CHECK(EqualRect(&area,&info.rcWork));
                SendMessageW(h,WM_NCLBUTTONDOWN,HTMAXBUTTON,screen);
                SendMessageW(h,WM_NCLBUTTONUP,HTMAXBUTTON,screen);
                CHECK(!IsZoomed(h)&&GetCapture()!=h);
            }else{
                CHECK(!IsZoomed(h)&&!ui.maximized);
                SendMessageW(h,WM_NCLBUTTONDBLCLK,HTCAPTION,point(20,18,HTCAPTION));
                CHECK(IsZoomed(h));
                SendMessageW(h,WM_NCLBUTTONDBLCLK,HTCAPTION,point(20,18,HTCAPTION));
                CHECK(!IsZoomed(h));
                ShowWindow(h,SW_HIDE);
                std::cout<<"PASS maximize, cancel, work area, restore and title double-click\n";
            }
            ++stage;return;
        }
        if(stage==0){
            CHECK(m.index()==3 && m.count()==5 && m.markable());
            CHECK(m.state.hand && m.state.selection.ratio(m.imageSize())==Aspect{3,2});
            key(h,'4');key(h,'P');key(h,'8');stage++;
        }else if(stage==1&&m.mark()==Mark{4,3,1}){
            key(h,VK_LEFT);stage++;
        }else if(stage==2&&m.index()==2){
            key(h,'J');stage++;
        }else if(stage==3&&m.state.zoom==1&&m.frame->quality==Quality::Full){
            auto v=ui.layout.viewport;
            auto center=MAKELPARAM(int(v.cx()*gpu.scale()),int(v.cy()*gpu.scale()));
            SendMessageW(h,WM_MBUTTONDOWN,MK_MBUTTON,center);
            SendMessageW(h,WM_CANCELMODE,0,0);
            SendMessageW(h,WM_MBUTTONUP,0,center);
            CHECK(GetCapture()!=h && m.state.zoom==1 && !ui.dragging());
            // A second mouse button cannot take over or finish the drag.
            SendMessageW(h,WM_LBUTTONDOWN,MK_LBUTTON,center);
            SendMessageW(h,WM_MBUTTONDOWN,MK_LBUTTON|MK_MBUTTON,center);
            SendMessageW(h,WM_MBUTTONUP,MK_LBUTTON,center);
            CHECK(GetCapture()==h && m.state.zoom==1 && ui.dragging());
            SendMessageW(h,WM_LBUTTONUP,0,center);
            CHECK(GetCapture()!=h && m.state.zoom==1 && !ui.dragging());
            SendMessageW(h,WM_MBUTTONDOWN,MK_MBUTTON,center);
            SendMessageW(h,WM_LBUTTONDOWN,MK_LBUTTON|MK_MBUTTON,center);
            SendMessageW(h,WM_LBUTTONUP,MK_MBUTTON,center);
            CHECK(GetCapture()==h && m.state.zoom==1 && ui.dragging());
            SendMessageW(h,WM_MBUTTONUP,0,center);
            CHECK(!m.state.zoom && !m.state.focusReturn && !ui.dragging());
            SendMessageW(h,WM_MBUTTONDBLCLK,MK_MBUTTON,center);
            SendMessageW(h,WM_MBUTTONUP,0,center);
            CHECK(!m.state.zoom && !ui.dragging() && GetCapture()!=h);
            key(h,'R');key(h,VK_RIGHT);stage++;
        }else if(stage==4&&m.index()==3&&m.mark()==Mark{4,3,1}){
            CHECK(!m.state.hand && m.state.selection.locked);
            click(Command::RatioLock); // Exercise unconstrained edge resizing below.
            auto r=ui.layout.image;
            auto pt=[&](float x,float y){return MAKELPARAM(int((r.x+r.w*x)*gpu.scale()),int((r.y+r.h*y)*gpu.scale()));};
            PostMessageW(h,WM_LBUTTONDOWN,MK_LBUTTON,pt(.2f,.13f));
            PostMessageW(h,WM_MOUSEMOVE,MK_LBUTTON,pt(.5f,.6f));
            PostMessageW(h,WM_LBUTTONUP,0,pt(.5f,.6f));
            stage++;
        }else if(stage==5 && m.state.roi.valid() && ui.histogram() && !ui.histogram()->sampled){
            CHECK(m.state.selection.localHistogram);
            CHECK(ui.histogram()->count>100 && ui.histogram()->count<uint64_t(m.frame->w)*m.frame->h);
            click(Command::HistScope,0);stage++;
        }else if(stage==6 && !m.state.selection.localHistogram && ui.histogram()){
            CHECK(ui.histogram()->count==uint64_t(m.frame->w)*m.frame->h);
            click(Command::HistScope,1);
        }else if(stage==6 && m.state.selection.localHistogram && ui.histogram()){
            CHECK(ui.histogram()->count>100 && ui.histogram()->count<uint64_t(m.frame->w)*m.frame->h);
            auto b=projectRegion(m.state.roi,ui.layout.image);
            auto edge=MAKELPARAM(int((b.x+b.w)*gpu.scale()),int(b.cy()*gpu.scale()));
            auto shifted=MAKELPARAM(int((b.x+b.w+22)*gpu.scale()),int((b.cy()+12)*gpu.scale()));
            PostMessageW(h,WM_LBUTTONDOWN,MK_LBUTTON|MK_SHIFT,edge);
            PostMessageW(h,WM_MOUSEMOVE,MK_LBUTTON|MK_SHIFT,shifted);
            PostMessageW(h,WM_LBUTTONUP,MK_SHIFT,shifted);stage++;
        }else if(stage==7 && m.state.roi.w>.32f){
            CHECK(std::abs(m.state.roi.cx()-.35f)<.004 && std::abs(m.state.roi.h-.47f)<.005);
            click(Command::Undo);stage++;
        }else if(stage==8 && m.state.roi.w<.32f){
            CHECK(m.historyNotice==-1 && !m.toast.empty());
            click(Command::Redo);stage++;
        }else if(stage==9 && m.state.roi.w>.32f){
            CHECK(m.historyNotice==1 && !m.toast.empty());
            click(Command::RatioLock);stage++;
        }else if(stage==10 && m.state.selection.locked){
            click(Command::RatioMenu);stage++;
        }else if(stage==11 && ui.ratioOpen()){
            click(Command::RatioField,0);
            PostMessageW(h,WM_CHAR,'1',1);
            PostMessageW(h,WM_CHAR,'1',1);
            key(h,VK_TAB);
            PostMessageW(h,WM_CHAR,'8',1);
            key(h,VK_RETURN);stage++;
        }else if(stage==12 && !ui.ratioOpen()){
            CHECK(m.state.selection.custom==Aspect{11,8} && m.state.selection.preset==-1);
            CHECK(std::abs(m.state.roi.w/m.state.roi.h*m.imageSize().value()-11./8)<.00001);
            CHECK(m.mark()==Mark{4,3,1});
            key(h,VK_ESCAPE);stage++;
        }else if(stage==13 && !m.state.roi.valid() && m.state.hand){
            CHECK(!m.state.selection.localHistogram);
            CHECK(ui.key('L',true,false,false,true));key(h,'X');key(h,'0');stage++;
        }else if(stage==14&&m.state.locked){
            CHECK(m.mark()==Mark{4,3,1});
            CHECK(ui.key('L',true,false,false,true));
            key(h,'5');
            stage++;
        }else if(stage==15 && m.mark()==Mark{5,3,1}){
            ui.action({Command::Actual});
            SendMessageW(h,WM_KEYDOWN,VK_LEFT,1);
            SendMessageW(h,WM_KEYDOWN,VK_LEFT,0x40000001);
            CHECK(m.index()==1 && m.state.zoom==1 && m.rapidNavigation() && !m.settled());
            SendMessageW(h,WM_KEYUP,VK_LEFT,0xC0000001);
            CHECK(m.settled() && !m.rapidNavigation() && m.state.zoom==1);
            ui.action({Command::Fit});
            ui.action({Command::Develop});
            SendMessageW(h,WM_KEYDOWN,VK_RIGHT,1);
            SendMessageW(h,WM_KEYDOWN,VK_RIGHT,0x40000001);
            CHECK(m.index()==3 && !m.state.zoom && m.developing() && m.rapidNavigation());
            SendMessageW(h,WM_KEYUP,VK_RIGHT,0xC0000001);
            CHECK(m.settled() && !m.rapidNavigation() && !m.state.zoom);
            SendMessageW(h,WM_KEYDOWN,VK_LEFT,1);
            SendMessageW(h,WM_KEYDOWN,VK_LEFT,0x40000001);
            SendMessageW(h,WM_KILLFOCUS,0,0);
            SendMessageW(h,WM_KEYUP,VK_LEFT,0xC0000001);
            CHECK(m.index()==1 && m.rapidNavigation() && !m.settled());
            ui.action({Command::Look,4});
            CHECK(m.settled() && !m.rapidNavigation() && m.developing());
            stage++;
            times.close=stamp();PostMessageW(h,WM_CLOSE,0,0);
        }
    };
    int status=runWindow(std::move(options));
    times.done=stamp();
    CoUninitialize();
    CHECK(status==0&&times.visible&&times.close);
    if(kind==1 || kind==3)CHECK(stage==16);
    if(kind==3)CHECK(sentJpeg && sentRaw);
    return status;
}
void freshCopy(const fs::path& original,const fs::path& scratch) {
    Input source(original);
    auto bytes=source.version().size;
    if(!bytes || bytes>128*MiB || bytes%4096)throw Problem("expected an aligned public ARW fixture");
    auto mem=VirtualAlloc(nullptr,bytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    if(!mem)throw Problem("buffer allocation failed");
    struct Free { LPVOID data;~Free(){VirtualFree(data,0,MEM_RELEASE);} } memory{mem};
    DWORD actual=0;
    CHECK(ReadFile(source.handle(),mem,DWORD(bytes),&actual,nullptr) && actual==bytes);
    Handle target(CreateFileW(scratch.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_NO_BUFFERING|FILE_FLAG_WRITE_THROUGH,nullptr));
    CHECK(target);
    CHECK(WriteFile(target.get(),mem,DWORD(bytes),&actual,nullptr) && actual==bytes);
}
void benchmark(int count,const fs::path& path,const fs::path& data,const fs::path& resultPath,bool fresh) {
    std::wstring program(32768,0);
    auto n=GetModuleFileNameW(nullptr,program.data(),DWORD(program.size()));
    program.resize(n);
    std::vector<double> opens,ready,closes;
    std::cout<<"trial,entry_ms,first_submit_ms,d3d_paint_ms,exit_ms,device,trace"<<std::endl;
    for(int i=0;i<count;i++) {
        // Cold-file proxy. Never purge the system file cache or touch a user image.
        std::unique_ptr<Temp> isolated;
        auto photo=path;
        if(fresh){
            isolated=std::make_unique<Temp>();
            photo=isolated->path/std::format(L"fresh-{:03}.ARW",i);
            freshCopy(path,photo);
        }
        auto command=std::format(L"\"{}\" --measure \"{}\" \"{}\" \"{}\"",program,photo.native(),data.native(),resultPath.native());
        STARTUPINFOW startup{sizeof(STARTUPINFOW)};
        startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
        PROCESS_INFORMATION pi{};
        double start=stamp();
        CHECK(CreateProcessW(program.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&pi));
        Handle process(pi.hProcess),thread(pi.hThread);
        CHECK(WaitForSingleObject(process.get(),30000)==WAIT_OBJECT_0);
        double end=stamp();
        DWORD exitCode=0;
        CHECK(GetExitCodeProcess(process.get(),&exitCode)&&exitCode==0);
        Result result;
        std::ifstream in(resultPath);
        CHECK(in>>result.enter>>result.visible>>result.complete>>result.close>>result.done);
        std::string device;std::getline(in,device);
        opens.push_back(result.visible-start);
        ready.push_back(result.complete-start);
        closes.push_back(end-result.close);
        std::cout<<std::format("{},{:.2f},{:.2f},{:.2f},{:.2f},{}",i+1,result.enter-start,opens.back(),ready.back(),closes.back(),device)<<std::endl;
    }
    auto print=[](std::string_view name,std::vector<double>& data) {
        std::sort(data.begin(),data.end());
        auto val=[&](double q){return data[std::max(1,int(std::ceil(q*data.size())))-1];};
        std::cout<<std::format("{} ms, n={}, p50={:.2f}, p95={:.2f}, p99={:.2f}, max={:.2f}",name,data.size(),val(.5),val(.95),val(.99),data.back())<<"\n";
    };
    print("Startup (process to first photo, hidden HWND)",opens);
    print("Ready (process to first complete UI on hidden swap chain)",ready);
    print("Close (request to process exit)",closes);
}
}
int wmain(int argc,wchar_t** argv)try{
    if(argc==5 && std::wstring_view(argv[1])==L"--measure"){
        Result t;child(argv[2],argv[3],0,false,t);
        std::ofstream(argv[4])<<std::format("{:.5f} {:.5f} {:.5f} {:.5f} {:.5f} {},{}",t.enter,t.visible,t.complete,t.close,t.done,utf8(t.device),t.trace);
        return 0;
    }
    if(argc<2)throw Problem("Usage: c2_host_tests SAMPLES [--benchmark COUNT|--fresh COUNT|--empty|--cancel|--software]");
    Temp root;auto dir=root.path/L"test",data=root.path/L"db";
    makeGallery(argv[1],dir);
    auto target=dir/L"DSC02418.ARW";
    if(argc==4&&(std::wstring_view(argv[2])==L"--benchmark"||std::wstring_view(argv[2])==L"--fresh")){
        benchmark(std::clamp(_wtoi(argv[3]),1,100),target,data,root.path/L"result.txt",std::wstring_view(argv[2])==L"--fresh");return 0;
    }
    int kind=argc>=3&&std::wstring_view(argv[2])==L"--cancel"?2:1;
    if(argc>=3 && std::wstring_view(argv[2])==L"--empty")kind=3;
    Result t;t.start=stamp();
    child(target,data,kind,argc>=3&&std::wstring_view(argv[2])==L"--software",t);
    std::cout<<t.trace;
    MarkStore reloaded(data);
    CHECK(reloaded.get(*inspect(target))==(kind==2?Mark{5,0,0}:Mark{5,3,1}));
    if(kind==1||kind==3){
        // No sidecar existed at startup. All the release/undo/ratio events
        // and the last rating have to survive an immediate close together.
        std::ifstream file(sidecar(target),std::ios::binary);
        auto d=readMetadata(std::string(std::istreambuf_iterator<char>(file),{}));
        auto crop=decodeCrop(d,inspect(target)->meta);
        CHECK(crop.valid()&&d.rating==5&&d.flag==1&&!d.label.empty());
        CHECK(std::abs(crop.rect.w/crop.rect.h*1.5-11./8)<.00001);
    }
    std::cout<<std::format("\nPASS native HWND {} | start to initial submission {:.2f} ms, close {:.2f} ms, checks {}",
        utf8(t.device),t.visible-t.start,t.done-t.close,passes)<<std::endl;
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
