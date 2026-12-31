#include "cache_fixture.hpp"
#include "host.hpp"
#include <psapi.h>

using namespace test;
namespace {
double delta(Clock::time_point start) {
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}
void report(std::string_view phase,std::vector<double> times) {
    CHECK(!times.empty());
    std::sort(times.begin(),times.end());
    auto q=[&](double percentile){return times[size_t(std::ceil(times.size()*percentile))-1];};
    std::cout<<std::format("{},{},{:.3f},{:.3f},{:.3f},{:.3f},{}",phase,times.size(),q(.5),q(.95),q(.99),times.back(),
        std::count_if(times.begin(),times.end(),[](double t){return t>16.667;}))<<std::endl;
}
void exercise(const fs::path& samples,bool pair,bool mixed,bool brands,bool extended,bool resume,bool zoom,bool develop,int hz,bool held) {
    const int count=resume?128:36,passesPerRun=resume?3:4;
    // End a detail run away from the preloaded first frame and its neighbours.
    int base=pair?1:0,steps=count-1-base,finish=(zoom||develop)?12:0,actions=steps*passesPerRun+finish;
    Temp root;
    if(!resume && fs::space(root.path).available<4*GiB)throw Problem("Insufficient free space for temporary gallery");
    auto folder=root.path/std::format(L"{} 张连续选片",count);
    fs::create_directory(folder);
    std::vector<PhotoPtr> expected;
    constexpr const wchar_t* cameras[]{L"6868.ARW",L"8846.ARW",L"6735.ARW",L"4144.ARW",
        L"7035.ARW",L"4465.ARW",L"3478.ARW",L"5811.ARW",L"1457.ARW",L"2346.ARW",L"1351.SRF",L"3221.SR2"};
    constexpr const wchar_t* crossBrand[]{L"6868.ARW",L"brands/Nikon-Z8-HE-Star.NEF",L"brands/Canon-EOS-R5-Mark-II.CR3",
        L"8846.ARW",L"brands/Nikon-Coolpix-P1000.NRW",L"brands/RAW_CANON_5DMARK2_PREPROD.CR2",
        L"1351.SRF",L"brands/Nikon-Z6III.NEF",L"brands/Canon-EOS-R50.CR3",
        L"3221.SR2",L"brands/Nikon-Z6.NEF",L"brands/IMG_0483_craw.CR3"};
    constexpr const wchar_t* all[]{L"6868.ARW",L"brands/Nikon-Z6III.NEF",L"brands/Canon-EOS-R50.CR3",
        L"extended/Fujifilm-X-T4.RAF",L"extended/Panasonic-G9.RW2",L"extended/Ricoh-GR-III.DNG",
        L"extended/Leica-D-LUX6.RWL",L"extended/DJI-Mavic-3-Pro.DNG",L"extended/Hasselblad-CFV50c.3FR",
        L"extended/OM-System-OM-1.ORF",L"extended/Samsung-NX300.SRW",L"extended/Pentax-K2000.PEF"};
    std::unordered_set<std::string> identities;
    uint64_t bytes=0;
    auto sourceAt=[&](int i){
        return samples/(extended?all[i%std::size(all)]:brands?crossBrand[i%std::size(crossBrand)]:mixed?cameras[i%std::size(cameras)]:(i<count/2?L"6868.ARW":L"6869.ARW"));
    };
    for(int i=0;i<count;++i) {
        auto source=resume?fs::path(L"fixture.jpg"):sourceAt(i);
        auto p=folder/std::format(L"DSC{:05}{}",i+1,source.extension().native());
        if(resume)cacheJpeg(p,i);
        else fs::copy_file(source,p);
        expected.push_back(inspect(p));
        Input input(p);
        CHECK(identities.insert(input.version().id).second);
        bytes+=input.version().size;
    }
    std::sort(expected.begin(),expected.end(),earlier);
    std::cout<<std::format("Hidden 1366 x 768 HWND, {} unique file IDs, {} bytes in temporary copies of {}",
        identities.size(),bytes,resume?"generated 192x128 JPEGs":extended?"12 mixed brands with embedded JPEG and RGB previews":brands?"12 Sony/Nikon/Canon cameras with JPEG previews":mixed?"12 Sony cameras (ARW/SR2/SRF)":"6868 and 6869")<<std::endl;
    Handle submitted(CreateEventW(nullptr,FALSE,FALSE,nullptr));
    CHECK(submitted);
    std::atomic_int waiting=-1;
    std::atomic_bool failed=false;
    Clock::time_point sent,firstInput;
    std::vector<double> elapsed;
    uint64_t lastFast=0;
    std::jthread keys;
    bool pairRequested=false,detailRequested=false,waitingForDetail=false;
    size_t presents=0;
    std::array<uint64_t,4> before{};
    Launch launch;
    launch.instance=GetModuleHandleW(nullptr);launch.test=true;launch.show=SW_HIDE;
    launch.request.location=expected.front()->path;launch.request.live=false;launch.data=root.path/L"db";
    launch.presented=[&](HWND hwnd,Workspace& m,PhotoView& view,Graphics& gpu){
        if(m.scanning || !m.frame)return;
        if(pair && !pairRequested){
            pairRequested=true;
            CHECK(PostMessageW(hwnd,WM_KEYDOWN,'C',1));
            CHECK(PostMessageW(hwnd,WM_KEYUP,'C',0xC0000001));
            return;
        }
        if(pair && (!m.split() || !m.otherFrame))return;
        if((zoom||develop) && !detailRequested){
            detailRequested=true;
            if(develop)view.action({Command::Develop});
            if(zoom)view.action({Command::Actual});
            PostMessageW(hwnd,WM_APP+9,0,0);
            return;
        }
        auto detailReady=[&]{
            auto ready=[&](const FramePtr& f){return f&&f->quality==(develop?Quality::Develop:Quality::Full);};
            return ready(m.frame)&&(!pair||ready(m.otherFrame));
        };
        if(waitingForDetail){
            if(!detailReady())return;
            CHECK(m.index()==base+finish && m.frame==m.images.get(m.primary(),m.frame->quality).frame);
            CHECK(m.state.zoom==(zoom?1.f:0.f) && m.markable());
            CHECK(m.frame->w==expected[base+finish]->meta.width && m.frame->h==expected[base+finish]->meta.height);
            std::cout<<std::format("# final_detail_ms,{:.3f}",delta(sent))<<std::endl;
            waitingForDetail=false;
            SetEvent(submitted.get());
            return;
        }
        if(!keys.joinable()) {
            if(detailRequested && !detailReady())return;
            before=m.images.starts();
            CHECK(m.index()==base && m.count()==count);
            CHECK(m.markable()==!resume); // Only RAW photos can be marked.
            std::cout<<(pair?"X/Y comparison":"Single photo")<<std::endl;
            std::cout<<"Adapter "<<utf8(gpu.deviceName())<<" "<<utf8(gpu.diagnostics())<<std::endl;
            keys=std::jthread([&,hwnd](std::stop_token stop){
                // Never coalesce a missed target, even at the fastest cadence.
                // The release/acquire on waiting protects the send timestamp.
                Handle pace(CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                    TIMER_MODIFY_STATE|SYNCHRONIZE));
                auto next=Clock::now();
                for(int i=0;i<actions && !stop.stop_requested();++i) {
                    // Allow the real idle timer to fire after one forward
                    // pass. Keep the run within the 20 s test host timeout.
                    if(resume && i==steps){
                        for(int j=0;j<100 && !stop.stop_requested();++j)
                            std::this_thread::sleep_for(100ms);
                        if(stop.stop_requested())break;
                        PROCESS_MEMORY_COUNTERS_EX mem{sizeof(mem)};
                        if(!GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&mem),sizeof(mem))){
                            failed=true;break;
                        }
                        std::cout<<std::format("# idle,{},{}",mem.WorkingSetSize,mem.PrivateUsage)<<std::endl;
                        next=Clock::now();
                    }
                    auto remain=std::chrono::duration_cast<std::chrono::nanoseconds>(next-Clock::now()).count();
                    if(remain>0){
                        LARGE_INTEGER due{};due.QuadPart=-((remain+99)/100);
                        if(pace && SetWaitableTimer(pace.get(),&due,0,nullptr,nullptr,FALSE))
                            WaitForSingleObject(pace.get(),100);
                        else std::this_thread::sleep_until(next);
                    }
                    bool forward=(i/steps)%2==0;
                    int n=i%steps+1;
                    auto key=forward?VK_RIGHT:VK_LEFT;
                    sent=Clock::now();if(!i)firstInput=sent;
                    next=std::max(next+std::chrono::microseconds((1000000+hz/2)/hz),sent);
                    waiting.store(forward?base+n:count-1-n,std::memory_order_release);
                    auto flags=held && n>1?0x40000001:1;
                    bool release=!held || n==steps || i+1==actions;
                    if(!PostMessageW(hwnd,WM_KEYDOWN,key,flags) || (release&&!PostMessageW(hwnd,WM_KEYUP,key,0xC0000001)) ||
                       WaitForSingleObject(submitted.get(),3000)!=WAIT_OBJECT_0) {
                        failed=true;break;
                    }
                }
                if(!stop.stop_requested())PostMessageW(hwnd,WM_CLOSE,0,0);
            });
            return;
        }
        ++presents;
        int target=waiting.load(std::memory_order_acquire);
        if(target<0 || m.index()!=target)return;
        auto latency=delta(sent);
        CHECK(m.primary()->path==expected[target]->path && m.issue.empty());
        CHECK(m.primary()->meta.raw==!resume && m.markable()==!resume);
        CHECK(m.primary()->meta.width==expected[target]->meta.width && m.primary()->meta.model==expected[target]->meta.model);
        CHECK(m.frame==m.images.get(m.primary(),m.frame->quality).frame);
        if(zoom)CHECK(m.state.zoom==1);
        if(pair){
            CHECK(!m.activeLeft() && m.otherIndex()==0 && m.otherPhoto()->path==expected[0]->path);
            CHECK(m.otherFrame==m.images.get(m.otherPhoto(),m.otherFrame->quality).frame);
        }
        elapsed.push_back(latency);
        if(resume && elapsed.size()%steps==0){
            auto fast=m.images.starts()[int(Quality::Fast)];
            std::cout<<std::format("# round,{},{},{},{}",elapsed.size()/steps,
                m.images.bytes(),gpu.gpuBytes(),fast-lastFast)<<std::endl;
            lastFast=fast;
        }
        if(elapsed.size()==actions){
            auto jobs=m.images.starts();
            std::cout<<std::format("# presents,{},fast_jobs,{},full_jobs,{},develop_jobs,{}",presents,
                jobs[1]-before[1],jobs[2]-before[2],jobs[3]-before[3])<<std::endl;
            std::cout<<std::format("Delivered {} different adjacent selections over {:.2f} ms, image cache {} MiB, GPU textures {} MiB",
                elapsed.size(),delta(firstInput),m.images.bytes()/MiB,gpu.gpuBytes()/MiB)<<std::endl;
            // Measure first correct presentation separately from the time
            // until the stopped-on frame is available at full resolution.
            if(detailRequested){
                if(!detailReady()){waiting.store(-1,std::memory_order_release);waitingForDetail=true;return;}
                std::cout<<std::format("# final_detail_ms,{:.3f}",delta(sent))<<std::endl;
            }
        }
        waiting.store(-1,std::memory_order_release);
        SetEvent(submitted.get());
    };
    CHECK(runWindow(std::move(launch))==0);
    if(keys.joinable())keys.join();
    CHECK(!failed && elapsed.size()==actions);
    std::cout<<"phase,n,p50_ms,p95_ms,p99_ms,max_ms,slower_than_16.667_ms\n";
    report("initial_forward",{elapsed.begin(),elapsed.begin()+steps});
    report("return_and_repeat",{elapsed.begin()+steps,elapsed.end()});
    if(resume){
        std::cout<<std::format("# resume_first,{:.3f}",elapsed[steps])<<std::endl;
        report("after_idle",{elapsed.begin()+steps,elapsed.end()});
    }
    report("post_key_to_submitted_view",elapsed);
    std::cout<<"PASS "<<passes<<" checks. No missing or out-of-order selected files."<<std::endl;
}
}
int wmain(int argc,wchar_t**argv) try {
    if(argc<2 || argc>8)throw Problem("Usage: c2_navigation_bench SAMPLES [--mixed|--brands|--extended|--resume] [--pair] [--zoom] [--develop] [--hz=12..120] [--held]");
    int hz=60;
    bool held=false;
    bool pair=false,mixed=false,brands=false,extended=false,resume=false,zoom=false,develop=false;
    for(int i=2;i<argc;i++){
        if(std::wstring_view(argv[i])==L"--pair")pair=true;
        else if(std::wstring_view(argv[i])==L"--resume")resume=true;
        else if(std::wstring_view(argv[i])==L"--zoom")zoom=true;
        else if(std::wstring_view(argv[i])==L"--develop")develop=true;
        else if(std::wstring_view(argv[i])==L"--held")held=true;
        else if(std::wstring_view(argv[i]).starts_with(L"--hz="))hz=std::stoi(argv[i]+5);
        else if(std::wstring_view(argv[i])==L"--mixed")mixed=true;
        else if(std::wstring_view(argv[i])==L"--brands")brands=true;
        else if(std::wstring_view(argv[i])==L"--extended")extended=true;
        else throw Problem("Unknown benchmark option");
    }
    if(resume && (mixed||brands||extended))throw Problem("--resume uses generated JPEGs only");
    if(hz<12 || hz>120 || (resume && hz!=60))throw Problem("Unsupported input cadence");
    if((zoom||develop)&&(mixed||brands||extended||resume))throw Problem("Detail tests use the two A7C II fixtures");
    verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    exercise(argv[1],pair,mixed,brands,extended,resume,zoom,develop,hz,held);CoUninitialize();
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
