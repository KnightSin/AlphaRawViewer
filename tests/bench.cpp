#include "fixtures.hpp"
#include "ui.hpp"
#include <random>
#include <psapi.h>

namespace c2 {
struct WorkspaceFixture {
    // Reuse exactly five decoded public images. Generate 100k distinct searchable
    // catalog rows in memory, without writing 100k fake files or any user path.
    static void catalog(Workspace& m,int count) {
        auto originals=m.items_;
        std::vector<Item> generated;generated.reserve(count);
        for(int n=0;n<count;n++) {
            Item it=originals[n%originals.size()];
            auto photo=std::make_shared<Photo>(*it.photo);
            photo->search=std::format(L"照片\\2025\\{:02}\\江苏·南京\\dsc{:06}.arw {} sigma {}mm f/2.8 iso{}",
                n%12+1,n,n%2?L"人像":L"风光",24+n%90,100<<(n%6));
            it.photo=photo;
            generated.push_back(std::move(it));
        }
        m.items_=std::move(generated);m.index_=-1;m.filtered_.clear();
        m.refilter(false);
    }
};
}
using namespace test;
namespace {
double ms(Clock::time_point t) {return std::chrono::duration<double,std::milli>(Clock::now()-t).count();}
struct Samples {
    std::string tag;
    std::vector<double> values;
    void take(Clock::time_point t){values.push_back(ms(t));}
    void report(){
        CHECK(!values.empty());
        std::sort(values.begin(),values.end());
        auto q=[&](double p){return values[size_t(std::ceil(p*values.size()))-1];};
        std::cout<<std::format("{},{},{:.4f},{:.4f},{:.4f},{:.4f}",tag,values.size(),q(.5),q(.95),q(.99),values.back())<<std::endl;
    }
};
void resources(Workspace& model,Graphics& gpu) {
    PROCESS_MEMORY_COUNTERS_EX memory{sizeof(memory)};
    GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&memory),sizeof(memory));
    std::cout<<std::format("Memory MiB: cache {}/{} GPU textures {}/{} process private {} peak working set {}",
        model.images.bytes()/MiB,model.images.limit()/MiB,gpu.gpuBytes()/MiB,gpu.budget()/MiB,
        memory.PrivateUsage/MiB,memory.PeakWorkingSetSize/MiB)<<std::endl;
}
void speed(const fs::path& sample,int width,int height,float dpi,int n) {
    Temp scratch;
    auto data=scratch.path/L"db",dir=scratch.path/L"test";
    makeGallery(sample,dir);
    Graphics gpu(nullptr,width,height,dpi);
    std::cout<<std::format("D3D11 {} {} x {} dpi={} {}",utf8(gpu.deviceName()),width,height,dpi,utf8(gpu.diagnostics()))<<std::endl;
    Workspace model(data);
    PhotoView view(model);
    model.open({dir/L"DSC02418.ARW"});
    CHECK(until([&]{model.tick();return model.count()==5 && model.frame && model.settled()&&!model.scanning;},6000));
    view.render(gpu);
    CHECK(until([&]{model.tick();return model.images.queued()==0;},6000));
    for(int i=0;i<5;i++) {
        model.select(i);
        CHECK(model.frame&&model.frame->quality==Quality::Fast);
        view.render(gpu);gpu.finish();
    }
    std::cout<<"metric,n,p50_ms,p95_ms,p99_ms,max_ms"<<std::endl;
    Samples nav{"cached_nav_submit"},finished{"cached_nav_complete"},marks{"mark_submit"},change{"preset_submit"};
    int hits=0;
    std::mt19937 random(473);
    for(int i=0;i<n;i++) {
        auto j=i%8;
        int target=i%20<16?(j<5?j:8-j):int(random()%5);
        if(target==model.index())target=(target+1)%5;
        auto expected=model.item(target)->photo;
        auto t=Clock::now();
        view.action({Command::Select,target});
        if(model.frame&&model.frame->quality==Quality::Fast)hits++;
        CHECK(model.frame && model.primary()==expected);
        view.render(gpu);
        nav.take(t);
        gpu.finish();
        finished.take(t);
        CHECK(model.markable());
        if(i%5==0) {
            int stars=(model.mark().stars+1)%6;
            auto start=Clock::now();
            view.action({Command::Stars,stars});
            view.render(gpu);
            marks.take(start);
            CHECK(model.mark().stars==stars);
            gpu.finish();
        }
    }
    nav.report();finished.report();marks.report();
    std::cout<<std::format("Hot cache hit {}/{}",hits,n)<<std::endl;
    CHECK(hits==n);CHECK(model.marks.flush());
    Samples replay{"cached_photo_history_submit"};
    auto startIndex=model.index();
    auto nextIndex=(startIndex+1)%5;
    view.action({Command::Select,nextIndex});view.render(gpu);gpu.finish();
    for(int i=0;i<n;i++){
        bool forward=i%2!=0;
        auto t=Clock::now();
        view.key('Z',true,forward);
        view.render(gpu);replay.take(t);gpu.finish();
        CHECK(model.index()==(forward?nextIndex:startIndex) && model.markable());
    }
    replay.report();
    model.select(3);model.askFull();
    CHECK(until([&]{model.tick();return model.frame && model.frame->quality==Quality::Full;},6000));
    CHECK(model.frame->w==7008 && model.frame->h==4672);
    view.render(gpu,true);gpu.finish();
    for(int i=0;i<std::max(25,n/10);i++){
        auto t=Clock::now();
        view.action({Command::Preset,(i+1)%5});
        view.render(gpu);change.take(t);gpu.finish();
    }
    change.report();
    view.action({Command::ResetGrade});
    Samples move{"region_drag_full_scope_submit"},resize{"region_resize_local_scope_submit"};
    view.action({Command::Area});
    if(model.state.selection.locked)view.action({Command::RatioLock});
    model.state.roi={.27f,.23f,.38f,.45f};
    for(bool local:{false,true}){
        model.run({Command::HistScope,local});view.render(gpu,true);gpu.finish();
        CHECK(view.histogram());
        auto revision=view.histogram()->revision;
        auto box=projectRegion(model.state.roi,view.layout.image);
        float x=local?box.x+box.w:box.cx(),y=local?box.y+box.h:box.cy();
        view.press(x,y);
        for(int i=0;i<std::max(100,n/4);i++){
            float dx=float(i%25-12),dy=float(i%15-7);
            auto t=Clock::now();
            view.pointer(x+dx,y+dy,true,local);
            view.render(gpu);
            (local?resize:move).take(t);
            gpu.finish();
            if(!local)CHECK(view.histogram() && view.histogram()->revision==revision);
        }
        view.release(x,y);view.render(gpu,true);gpu.finish();
        CHECK(view.histogram() && !view.histogram()->sampled);
        CHECK(local?view.histogram()->revision!=revision:view.histogram()->revision==revision);
    }
    move.report();resize.report();
    Samples roi{"roi_histogram_complete"};
    for(int i=0;i<50;i++){
        model.state.roi={.02f*(i%20),.009f*i,.38f,.45f};
        auto t=Clock::now();
        view.render(gpu,true);gpu.finish();
        roi.take(t);CHECK(view.histogram().has_value());
        auto stats=toPixels(model.state.roi,model.frame->w,model.frame->h);
        CHECK(view.histogram()->count==uint64_t(stats.width())*stats.height());
    }
    roi.report();model.state.roi={};model.run({Command::HistScope,0});
    // Commit one crop on the temporary ARW, then alternate the two display
    // switches without decoding again, editing the sidecar or moving history.
    auto im=view.layout.image;
    view.press(im.x+.16f*im.w,im.y+.14f*im.h);
    view.release(im.x+.78f*im.w,im.y+.76f*im.h);
    view.action({Command::Hand});model.xmp.flush(true);model.tick();
    view.render(gpu,true);gpu.finish();
    auto original=model.frame;
    auto writes=model.xmp.writes.load();
    auto undo=model.historyHint(false);
    CHECK(model.hasViewableCrop()&&model.state.cropPreview&&model.frame->quality==Quality::Full);
    Samples cropPreview{"crop_preview_toggle_complete"},outline{"crop_frame_toggle_complete"};
    for(int i=0;i<100;i++){
        auto t=Clock::now();
        view.action({Command::CropPreview});view.render(gpu,true);gpu.finish();
        cropPreview.take(t);
        CHECK(view.histogram()&&model.frame==original&&bool(model.cropOutline())==!(i%2));
        if(i%2)continue;
        auto revision=view.histogram()->revision;
        for(int j=0;j<2;j++){
            t=Clock::now();
            view.action({Command::CropFrame});view.render(gpu,true);gpu.finish();
            outline.take(t);
            CHECK(view.histogram()&&view.histogram()->revision==revision&&bool(model.cropOutline())==bool(j));
        }
    }
    cropPreview.report();outline.report();
    CHECK(model.historyHint(false)==undo&&model.xmp.writes==writes&&!model.xmp.pending);
    view.action({Command::Area});view.action({Command::ClearArea});view.action({Command::Hand});
    model.xmp.flush(true);model.tick();
    Samples fast{"uncached_decode_and_submit"},full{"uncached_full_and_submit"};
    std::vector<PhotoPtr> photos;
    for(int i=0;i<5;i++)photos.emplace_back(model.item(i)->photo);
    for(auto q:{Quality::Fast,Quality::Full}) {
        auto& samples=q==Quality::Fast?fast:full;
        for(int i=0;i<(q==Quality::Fast?100:30);i++) {
            int target=int(random()%5);
            auto path=photos[target]->path;
            auto start=Clock::now();
            model.select(target);
            auto p=inspect(path);
            model.frame=decode(*p,q);
            CHECK(model.frame && model.frame->quality==q);
            view.render(gpu);samples.take(start);
            gpu.finish();
        }
        samples.report();
    }
    resources(model,gpu);
    WorkspaceFixture::catalog(model,100000);
    view.render(gpu,true);gpu.finish();
    Samples indexed{"100k_filter_submit"},indexedFull{"100k_filter_complete"};
    for(int i=0;i<120;i++){
        std::wstring query;
        switch(i%6){
        case 0:query=L"不存在的目录";break;
        case 1:query=L"南京";break;
        case 2:query=std::format(L"dsc{:06}",int(random()%100000));break;
        case 3:query=L"sigma 35mm";break;
        case 4:query=L"iso3200";break;
        default:query=L"风光";
        }
        auto t=Clock::now();
        model.filterText(query);view.render(gpu);
        indexed.take(t);gpu.finish();indexedFull.take(t);
        if(i%6==2)CHECK(model.count()==1);
        if(i%6==0)CHECK(!model.count());
        if(i%6==5)CHECK(model.count()==50000);
    }
    indexed.report();indexedFull.report();resources(model,gpu);
    std::cout<<"PASS "<<passes<<" checks"<<std::endl;
}
}
int wmain(int argc,wchar_t**argv)try{
    if(argc<2)throw Problem("Usage: c2_bench SAMPLES [1920 1080 96 1000]");
    verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    speed(argv[1],argc>2?_wtoi(argv[2]):1920,argc>3?_wtoi(argv[3]):1080,
        argc>4?float(_wtoi(argv[4])):96,argc>5?std::clamp(_wtoi(argv[5]),20,10000):1000);
    CoUninitialize();return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
