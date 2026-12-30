#include "fixtures.hpp"
#include "ui.hpp"
#include <psapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <cmath>
using namespace test;
namespace {
double ms(Clock::time_point start){return std::chrono::duration<double,std::milli>(Clock::now()-start).count();}
uint64_t ticks(FILETIME t){return uint64_t(t.dwHighDateTime)<<32 | t.dwLowDateTime;}
struct Resources {
    uint64_t cpu=0,read=0,write=0,privateBytes=0,working=0,video=0;
    void readFrom(const Graphics& gpu) {
        auto self=GetCurrentProcess();
        FILETIME c{},e{},k{},u{};
        IO_COUNTERS io{};
        PROCESS_MEMORY_COUNTERS_EX mem{sizeof(mem)};
        CHECK(GetProcessTimes(self,&c,&e,&k,&u));
        CHECK(GetProcessIoCounters(self,&io));
        CHECK(GetProcessMemoryInfo(self,reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&mem),sizeof(mem)));
        cpu=ticks(k)+ticks(u);read=io.ReadTransferCount;write=io.WriteTransferCount;
        privateBytes=mem.PrivateUsage;working=mem.WorkingSetSize;video=gpu.localVideoBytes();
    }
};
// Query at phase boundaries only. Filter the system counter to this process's
// busiest 3D engine. An unavailable counter stays blank, never zero-filled.
class Engine {
    PDH_HQUERY query_=nullptr;
    PDH_HCOUNTER counter_=nullptr;
public:
    Engine(){
        if(PdhOpenQueryW(nullptr,0,&query_)==ERROR_SUCCESS)
            PdhAddEnglishCounterW(query_,L"\\GPU Engine(*)\\Utilization Percentage",0,&counter_);
    }
    ~Engine(){if(query_)PdhCloseQuery(query_);}
    void begin(){if(counter_)PdhCollectQueryData(query_);}
    std::string end(){
        if(!counter_ || PdhCollectQueryData(query_)!=ERROR_SUCCESS)return {};
        DWORD bytes=0,n=0;
        if(PdhGetFormattedCounterArrayW(counter_,PDH_FMT_DOUBLE,&bytes,&n,nullptr)!=PDH_MORE_DATA)return {};
        std::vector<BYTE> buf(bytes);
        auto data=reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
        if(PdhGetFormattedCounterArrayW(counter_,PDH_FMT_DOUBLE,&bytes,&n,data)!=ERROR_SUCCESS)return {};
        auto prefix=std::format(L"pid_{}_",GetCurrentProcessId());
        double peak=-1;
        for(DWORD i=0;i<n;++i){
            std::wstring_view name=data[i].szName;
            auto& v=data[i].FmtValue;
            if(name.starts_with(prefix) && name.find(L"engtype_3D")!=name.npos &&
               (v.CStatus==PDH_CSTATUS_VALID_DATA || v.CStatus==PDH_CSTATUS_NEW_DATA))
                peak=std::max(peak,v.doubleValue);
        }
        return peak<0?std::string{}:std::format("{:.2f}",peak);
    }
};
struct Meter {
    Workspace& m;
    Graphics& gpu;
    Engine engine;
    int logical=int(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    void header(){
        MEMORYSTATUSEX ram{sizeof(ram)};
        CHECK(GlobalMemoryStatusEx(&ram));
        std::cout<<std::format("# {}, {} threads, {} MiB RAM, {} MiB image budget, {} MiB GPU texture budget\n",
            utf8(gpu.deviceName()),logical,ram.ullTotalPhys/MiB,m.images.limit()/MiB,gpu.budget()/MiB);
        std::cout<<"phase,n,wall_ms,p50_ms,p95_ms,p99_ms,max_ms,over_16_67ms,cpu_pct,cores,gpu_3d_pct,private_peak_MiB,working_peak_MiB,local_vram_peak_MiB,private_end_MiB,working_end_MiB,local_vram_end_MiB,cache_end_MiB,io_read_MiB,io_write_MiB,thumb_jobs,fast_jobs,full_jobs,raw_jobs,first_ms"<<std::endl;
    }
    template<class F> void run(std::string_view name,int count,F perform){
        std::vector<double> times;times.reserve(count);
        auto jobs=m.images.starts();
        Resources before,now;
        engine.begin();before.readFrom(gpu);
        auto peak=before;
        // A decoder can allocate and free its sensor buffers during a single
        // action. Sample independently of the render/event loop.
        std::jthread sampler([&](std::stop_token stop){
            while(!stop.stop_requested()){
                PROCESS_MEMORY_COUNTERS_EX mem{sizeof(mem)};
                if(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&mem),sizeof(mem))){
                    peak.working=std::max<uint64_t>(peak.working,mem.WorkingSetSize);
                    peak.privateBytes=std::max<uint64_t>(peak.privateBytes,mem.PrivateUsage);
                }
                peak.video=std::max(peak.video,gpu.localVideoBytes());
                std::this_thread::sleep_for(10ms);
            }
        });
        auto start=Clock::now();
        for(int i=0;i<count;++i){
            auto t=Clock::now();
            perform(i);gpu.finish();
            times.push_back(ms(t));
        }
        now.readFrom(gpu);
        double wall=ms(start),cores=double(now.cpu-before.cpu)/(10000*wall);
        auto after=m.images.starts();
        sampler.request_stop();
        auto usage=engine.end();
        sampler.join();
        peak.working=std::max(peak.working,now.working);
        peak.privateBytes=std::max(peak.privateBytes,now.privateBytes);
        peak.video=std::max(peak.video,now.video);
        auto first=times.front();
        std::sort(times.begin(),times.end());
        auto q=[&](double frac){return times[size_t(std::ceil(frac*count))-1];};
        auto mib=[](uint64_t n){return double(n)/MiB;};
        std::cout<<std::format("{},{},{:.2f},{:.3f},{:.3f},{:.3f},{:.3f},{},{:.2f},{:.2f},{},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.3f},{:.3f}",
            name,count,wall,q(.5),q(.95),q(.99),times.back(),
            std::count_if(times.begin(),times.end(),[](double v){return v>16.6667;}),
            100*cores/logical,cores,usage,mib(peak.privateBytes),mib(peak.working),mib(peak.video),
            mib(now.privateBytes),mib(now.working),mib(now.video),mib(m.images.bytes()),mib(now.read-before.read),mib(now.write-before.write));
        for(size_t n=0;n<jobs.size();++n)std::cout<<","<<after[n]-jobs[n];
        std::cout<<std::format(",{:.3f}",first)<<std::endl;
    }
};
// Keep dispatching the view timer during a pause, just as the native host does.
void idle(Meter& meter,PhotoView& ui){
    auto& m=meter.m;
    auto current=m.frame,fixed=m.otherFrame;
    CHECK(current && !m.images.queued());
    auto jobs=m.images.starts();
    meter.run("idle_15s",1,[&](int){
        auto end=Clock::now()+15s;
        do{
            auto delay=ui.timer();
            std::this_thread::sleep_for(std::chrono::milliseconds(delay?std::min(delay,100):100));
            if(ui.tick(&meter.gpu))ui.render(meter.gpu,true);
        }while(Clock::now()<end);
    });
    CHECK(m.frame==current && m.otherFrame==fixed && m.images.starts()==jobs);
}
void soak(const fs::path& samples,bool raw){
    Temp scratch;
    auto folder=scratch.path/L"gallery";
    fs::create_directory(folder);
    CHECK(fs::space(folder).available>10*GiB);
    constexpr int count=80;
    std::unordered_set<std::string> ids;
    for(int i=0;i<count;++i){
        auto dest=folder/std::format(L"DSC{:05}.ARW",i);
        fs::copy_file(samples/(i%2?L"6868.ARW":L"6867.ARW"),dest);
        CHECK(ids.insert(Input(dest).version().id).second);
    }
    Handle event(CreateEventW(nullptr,FALSE,FALSE,nullptr));CHECK(event);
    Graphics gpu(nullptr,3840,2160,144);
    Workspace m(scratch.path/L"db",[&]{SetEvent(event.get());});
    PhotoView ui(m);
    auto wait=[&](auto ready){
        auto end=Clock::now()+35s;
        for(;;){
            ui.tick();
            if(!m.issue.empty() || !m.warning.empty())throw Problem(utf8(m.issue)+utf8(m.warning));
            if(ready())return;
            if(Clock::now()>end)throw Problem("Timeout at "+std::to_string(m.index()));
            WaitForSingleObject(event.get(),4);
        }
    };
    m.open({folder/L"DSC00000.ARW",Source::Folder,{},false,false});
    wait([&]{return !m.scanning && m.count()==count && m.frame;});
    ui.render(gpu);gpu.finish();
    Meter meter{m,gpu};meter.header();
    auto quality=raw?Quality::Develop:Quality::Full;
    for(int pass=1;pass<=3;++pass){
        std::vector<double> visible;
        meter.run(std::format("{}_pass_{}",raw?"develop":"embedded",pass),count,[&](int i){
            if(raw && pass==1 && !i)ui.action({Command::Develop});
            auto start=Clock::now();
            m.select(i);
            CHECK(m.developing()==raw && m.index()==i);
            if(!raw){
                // Measure the first visible preview separately from the
                // intentional settle delay and the full-size histogram.
                wait([&]{return bool(m.frame);});
                ui.render(gpu);gpu.finish();
                visible.push_back(ms(start));
                CHECK(m.markable() && m.frame==m.images.get(m.item(i)->photo,m.frame->quality).frame);
            }
            wait([&]{return m.settled() && m.frame && m.frame->quality==quality;});
            CHECK(m.frame==m.images.get(m.item(i)->photo,quality).frame);
            CHECK(!m.frame->reducedRaw && m.frame->w==7008 && m.frame->h==4672);
            ui.render(gpu,true);
            CHECK(ui.histogram() && !ui.histogram()->sampled && ui.histogram()->count==7008*4672);
        });
        if(!visible.empty()){
            std::sort(visible.begin(),visible.end());
            std::cout<<std::format("# first_view_{},n={},p50_ms={:.3f},p95_ms={:.3f},max_ms={:.3f}",
                pass,count,visible[count/2-1],visible[count*95/100-1],visible.back())<<std::endl;
        }
        wait([&]{return !m.images.queued();});
    }
    idle(meter,ui);
    // An adjacent RAW should be ready on a machine with RAW prefetch.
    meter.run("resume_4k",12,[&](int i){
        int pos=count-2+i%2;
        m.select(pos);
        CHECK(m.index()==pos && m.frame);
        if(raw && m.images.limit()>=4*GiB)CHECK(m.frame->quality==Quality::Develop);
        ui.render(gpu,true);
        CHECK(m.markable() && m.frame==m.images.get(m.item(pos)->photo,m.frame->quality).frame);
    });
    std::cout<<"# PASS 240 full-size "<<(raw?"RAW developments":"embedded previews")<<" and idle resume."<<std::endl;
}
void exercise(const fs::path& samples,int count,bool xmp,bool pause,int mixed){
    Temp scratch;
    auto folder=scratch.path/L"gallery";
    fs::create_directory(folder);
    std::vector<fs::path> files;
    uint64_t bytes=0;
    for(int i=0;i<count;++i){
        // The extended run crosses the 768-entry GPU thumbnail cache. Use
        // smaller, complete 6869 files for the additional rows to bound disk use.
        auto path=samples/std::format(L"{}.ARW",i<mixed?6865+i%5:6869);
        bytes+=fs::file_size(path);
        files.push_back(path);
    }
    CHECK(fs::space(folder).available>bytes+8*GiB);
    std::unordered_set<std::string> ids;
    std::cout<<std::format("# Preparing {} copies, {} bytes of public ILCE-7CM2 samples 6865..6869 (6869 beyond {}), no OS cache eviction",count,bytes,mixed)<<std::endl;
    for(int i=0;i<count;++i){
        auto p=folder/std::format(L"DSC{:05}.ARW",i);
        fs::copy_file(files[i],p);
        if(xmp)fs::copy_file(samples/L"xmp-probe"/L"out"/std::format(L"case{}.xmp",i%6),sidecar(p));
        CHECK(ids.insert(Input(p).version().id).second);
    }
    Handle event(CreateEventW(nullptr,FALSE,FALSE,nullptr));CHECK(event);
    Graphics gpu(nullptr,1920,1080,96);
    Workspace m(scratch.path/L"db",[&]{SetEvent(event.get());});
    PhotoView ui(m);
    auto& l=ui.layout;
    auto key=[&](unsigned k){CHECK(ui.key(k,false,false));};
    auto wait=[&](auto condition){
        auto start=Clock::now();
        for(;;){
            ui.tick();if(condition())break;
            if(ms(start)>20000)throw Problem("photo timeout at "+std::to_string(m.index())+": "+utf8(m.issue)+" "+utf8(m.otherIssue));
            WaitForSingleObject(event.get(),1);
        }
    };
    auto settle=[&]{
        ui.tick();ui.render(gpu);
        wait([&]{return m.settled() && m.frame && (!m.split()||m.otherFrame) && !m.images.queued();});
        ui.render(gpu,true);gpu.finish();
    };
    auto visible=[&]{
        if(l.last<0)return false;
        for(int i=l.first;i<=l.last;++i)if(!m.thumb(i))return false;
        return true;
    };
    auto gridReady=[&]{
        ui.tick();ui.render(gpu);wait(visible);ui.render(gpu);
    };
    auto pairReady=[&]{
        wait([&]{return m.frame && m.otherFrame;});
        CHECK(m.split() && m.index()!=m.otherIndex() && !m.otherIssue.size() && !m.issue.size());
        CHECK(m.frame==m.images.get(m.primary(),m.frame->quality).frame);
        CHECK(m.otherFrame==m.images.get(m.otherPhoto(),m.otherFrame->quality).frame);
        ui.render(gpu);
        CHECK(m.markable());
    };
    ui.render(gpu);gpu.finish();
    Meter meter{m,gpu};meter.header();
    meter.run("scan_and_first_grid_1080",1,[&](int){
        m.open({folder,Source::Folder,{},false,xmp});key('G');
        wait([&]{return !m.scanning && m.count()==count;});
        gridReady();
    });
    if(xmp){
        meter.run("remaining_xmp_import",1,[&](int){m.xmp.flush(true);ui.tick();ui.render(gpu);});
        CHECK(!m.problemCount()&&m.xmp.parsed==count);
        std::cout<<"# Lightroom fixtures with rotation, custom, portrait and cleared crops. Parsed "<<m.xmp.parsed<<" sidecars"<<std::endl;
    }
    CHECK(m.state.grid && l.gridMax>0);
    std::cout<<std::format("# {} columns, first viewport {}..{}, row {:.1f} DIP",l.columns,l.first,l.last,l.rowH)<<std::endl;
    int steps=int(std::ceil(l.gridMax/(l.rowH*.72f)));
    auto wheel=[&](int dir){ui.wheel(l.canvas.cx(),l.canvas.cy(),float(dir),false);};
    meter.run("grid_first_scroll_1080",steps,[&](int){wheel(-1);gridReady();});
    settle();CHECK(l.last==count-1);
    for(int i=0;i<count;++i){
        auto f=m.thumb(i);
        CHECK(f && f->quality==Quality::Thumb && !f->reducedRaw && f->w==404 && f->h==270);
    }
    auto decoded=m.images.starts();
    CHECK(!decoded[1] && !decoded[2] && !decoded[3]);
    auto warmGrid=[&](std::string_view tag,int loops){
        int n=int(std::ceil(l.gridMax/(l.rowH*.72f)));
        meter.run(tag,n*loops,[&](int i){
            wheel((i/n)%2?-1:1);ui.tick();ui.render(gpu);CHECK(visible());
        });
        CHECK(m.images.starts()==decoded);
    };
    warmGrid("grid_cached_1080",24);
    CHECK(l.gridBar.valid());ui.press(l.gridBar.cx(),l.gridBar.cy());
    ui.pointer(l.gridBar.cx(),l.canvas.y,true);ui.release(l.gridBar.cx(),l.canvas.y);
    ui.render(gpu);CHECK(l.first==0);
    key(VK_HOME);
    meter.run("pair_first_1080",1,[&](int){key('C');pairReady();});
    settle();CHECK(m.index()==1 && m.otherIndex()==0);
    auto fixed=m.otherFrame;
    auto move=[&](bool forward){
        int dest=m.index()+(forward?1:-1);
        key(forward?VK_RIGHT:VK_LEFT);pairReady();
        CHECK(m.index()==dest && m.otherIndex()==0 && m.otherFrame==fixed);
    };
    meter.run("pair_first_sweep_1080",count-2,[&](int){move(true);});
    settle();
    auto pairs=[&](std::string_view tag,int loops){
        meter.run(tag,(count-2)*loops,[&](int i){move((i/(count-2))%2!=0);});
    };
    pairs("pair_cached_1080",6);
    settle();
    auto pan=[&](std::string_view tag,int n){
        key('Z');settle();CHECK(m.state.zoom==1);
        auto r=l.viewport;
        ui.press(r.cx(),r.cy());
        meter.run(tag,n,[&](int i){
            float x=r.cx()+r.w*.30f*std::sin(i*.044f),y=r.cy()+r.h*.34f*std::sin(i*.023f);
            ui.pointer(x,y,true);ui.tick();ui.render(gpu);
        });
        ui.release(r.cx(),r.cy());key('Z');settle();
    };
    pan("linked_100pct_1080",600);
    gpu.resize(3840,2160,144);settle();
    pairs("pair_cached_4k_150pct",4);settle();
    pan("linked_100pct_4k_150pct",400);
    key('G');settle();decoded=m.images.starts();
    warmGrid("grid_cached_4k_150pct",32);
    key(VK_HOME);settle();
    meter.run("mode_cycle_4k_150pct",600,[&](int i){
        if(i%3==0){key('C');pairReady();}
        else if(i%3==1){key('E');ui.render(gpu);CHECK(m.frame && !m.split() && !m.state.grid);}
        else {key('G');ui.render(gpu);CHECK(m.state.grid && visible());}
    });
    key(VK_HOME);key('C');settle();
    meter.run("raw_pair_4k_150pct",1,[&](int){
        // Classic D switches to the single-photo view. Use the panel action
        // so this measures two simultaneous developments with either keymap.
        ui.action({Command::Develop});CHECK(m.split());
        wait([&]{return m.frame && m.otherFrame && m.frame->quality==Quality::Develop &&
            m.otherFrame->quality==Quality::Develop;});ui.render(gpu);
    });
    key('G');settle();decoded=m.images.starts();
    warmGrid("grid_after_raw_4k_150pct",16);
    key('E');ui.action({Command::Embedded});settle();
    CHECK(!m.state.develop);
    auto started=m.images.starts();
    key('R');CHECK(m.quickCrop());ui.render(gpu);
    auto box=l.image;
    ui.press(box.x+box.w*.08f,box.y+box.h*.08f);
    meter.run("crop_drag_4k",600,[&](int i){
        ui.pointer(box.x+box.w*(.72f+.12f*std::sin(.06f*i)),box.y+box.h*.90f,true);
        ui.tick();ui.render(gpu);
    });
    CHECK(!m.xmp.writes&&m.images.starts()==started);
    ui.release(box.x+box.w*.70f,box.y+box.h*.8f);
    m.xmp.flush();settle();
    auto revision=ui.histogram()->revision;
    auto saved=m.state.roi;
    meter.run("crop_guides_4k",240,[&](int){
        key('O');ui.tick();ui.render(gpu);
    });
    CHECK(m.xmp.writes==1&&m.images.starts()==started&&m.state.roi==saved);
    CHECK(ui.histogram()&&ui.histogram()->revision==revision);
    auto knob=RegionFrame(l.region(saved),0).handle(l.canvas);
    CHECK(knob.valid()&&ui.regionCursor(knob.cx(),knob.cy())==IDC_HAND);
    ui.press(knob.cx(),knob.cy());
    meter.run("crop_rotation_4k",600,[&](int i){
        ui.pointer(knob.cx()+150*std::sin(.06f*i),knob.cy(),true);
        ui.tick();ui.render(gpu);
    });
    CHECK(m.xmp.writes==1&&m.images.starts()==started);
    ui.release(knob.cx()+80,knob.cy());m.xmp.flush();settle();
    CHECK(m.state.roiAngle!=0&&m.xmp.writes==2&&m.images.starts()==started);
    key('H');settle();
    CHECK(!m.problemCount()&&m.projection(m.primary())!=Projection{});
    meter.run("rotated_preview_toggle_4k",120,[&](int){
        key('O');ui.tick();ui.render(gpu);
        CHECK(m.state.cropPreview!=m.cropOutline().has_value());
    });
    if(m.state.cropPreview)key('O');
    settle();
    auto fullRevision=ui.histogram()->revision;
    meter.run("straighten_full_toggle_4k",120,[&](int){
        ui.action({Command::StraightenPreview});ui.tick();ui.render(gpu);
        auto corners=m.cropOutline();
        CHECK(corners&&m.state.straightenPreview==(std::abs((*corners)[0].y-(*corners)[1].y)<.00001f));
        CHECK(ui.histogram()&&ui.histogram()->revision==fullRevision);
    });
    CHECK(m.xmp.writes==2&&m.images.starts()==started);
    if(xmp){
        auto p=m.primary();
        auto path=sidecar(p->path);
        std::ifstream in(path,std::ios::binary);
        std::string body{std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};in.close();
        std::string edits[]{ratedXml(body,4),ratedXml(body,3)};
        meter.run("external_xmp_to_screen_4k",60,[&](int i){
            std::ofstream(path,std::ios::binary)<<edits[i%2];
            wait([&]{return m.mark().stars==(i%2?3:4);});ui.render(gpu);
        });
        CHECK(m.xmp.writes==2&&!m.problemCount());
    }
    if(pause){
        key(VK_HOME);key('C');settle();
        CHECK(m.index()==1 && m.otherIndex()==0);
        fixed=m.otherFrame;
        idle(meter,ui);
        meter.run("pair_resume_4k",120,[&](int i){move((i/6)%2==0);});
    }
    auto start=Clock::now();m.shutdown();
    std::cout<<std::format("# PASS {} unique file identities. Worker stop request {:.3f} ms. Samples and DB are temporary.",ids.size(),ms(start))<<std::endl;
}
}
int wmain(int argc,wchar_t**argv)try{
    if(argc<2)throw Problem("Usage: c2_views_bench SAMPLES [--soak | --browse | count=200 [--xmp] [--idle] [--compact]]");
    if(argc==3 && std::wstring_view(argv[2])==L"--soak"){soak(argv[1],true);return 0;}
    if(argc==3 && std::wstring_view(argv[2])==L"--browse"){soak(argv[1],false);return 0;}
    int count=argc>2?std::stoi(argv[2]):200;
    CHECK(count>=100 && count<=1000);
    bool xmp=false,pause=false;
    int mixed=200;
    for(int i=3;i<argc;i++){
        if(std::wstring_view(argv[i])==L"--xmp")xmp=true;
        else if(std::wstring_view(argv[i])==L"--idle")pause=true;
        else if(std::wstring_view(argv[i])==L"--compact")mixed=80;
        else throw Problem("Unknown benchmark option");
    }
    exercise(argv[1],count,xmp,pause,mixed);
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
