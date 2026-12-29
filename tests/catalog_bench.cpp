#include "fixtures.hpp"
#include <unordered_set>

using namespace test;
namespace {
using Paths=std::unordered_set<std::wstring>;
constexpr int perSource=500;
struct Trial {
    double first=0,total=0;
    Message last;
};

Trial measure(const Browse& request,const fs::path& database,const Paths& expected,
              std::string_view phase,int expectedReuses,int expectedPairs) {
    auto start=Clock::now();
    auto elapsed=[&]{return std::chrono::duration<double,std::milli>(Clock::now()-start).count();};
    Trial trial;
    scan(request,42,database,{},[&](Message&& update){
        if(!update.items.empty() && !trial.first)trial.first=elapsed();
        if(update.type==Update::Complete)trial.last=std::move(update);
    });
    trial.total=elapsed();
    auto& last=trial.last;
    CHECK(last.type==Update::Complete && last.info.warning.empty() && !last.info.unreadable);
    CHECK(last.items.size()==expected.size() && last.info.candidates==expected.size()+4 && last.info.rejected==4);
    CHECK(last.info.reused==expectedReuses);
    auto unseen=expected;
    int paired=0;
    for(auto& it:last.items) {
        CHECK(it.photo->meta.raw && it.photo->meta.model==L"ILCE-7CM2");
        CHECK(unseen.erase(it.photo->path.native())==1);
        if(!it.companion.empty())++paired;
    }
    CHECK(unseen.empty() && paired==expectedPairs);
    std::cout<<std::format("{},{:.3f},{:.3f},{},{},{},{},{},{}",phase,trial.first,trial.total,
        last.items.size(),paired,last.info.rejected,last.info.reused,last.info.directories,last.info.files)<<std::endl;
    return trial;
}
}

int wmain(int argc,wchar_t**argv)try{
    int photos=argc==3?std::stoi(argv[2]):2500;
    if(argc<2||argc>3||(photos!=2500&&photos!=10000))throw Problem("Usage: c2_catalog_bench SAMPLES [2500|10000]");
    int pairs=photos/10,changed=photos/100;
    Temp temp;
    auto originals=temp.path/L"scratch-copies";
    makeGallery(argv[1],originals);
    auto db=temp.path/L"catalog";
    Browse request{{},Source::Library};
    for(int i=0;i<4;++i) {
        auto root=temp.path/std::format(L"测试盘 {}",i);
        fs::create_directory(root);
        request.roots.push_back(root);
        fs::copy_file(originals/L"旁观.jpeg",root/L"伪装.ARW");
    }
    // Hard links point only to our own temporary copies. This exercises real
    // Win32 enumeration, header validation and SQLite without 100 GB of writes.
    Paths expected;
    std::vector<fs::path> moved;
    for(int block=0;block<photos/perSource;++block) {
        auto photo=originals/std::format(L"DSC{:05}.ARW",2415+block);
        if(block>=5)fs::copy_file(originals/std::format(L"DSC{:05}.ARW",2415+block%5),photo);
        auto jpg=originals/std::format(L"jpg-{}.jpg",block);
        fs::copy_file(originals/L"旁观.jpeg",jpg);
        auto other=originals/std::format(L"noise-{}.txt",block);
        std::ofstream(other)<<"non photo";
        for(int j=0;j<perSource;++j) {
            int i=block*perSource+j;
            auto folder=request.roots[i%4]/std::format(L"南京·{} 年",2022+block)/std::format(L"巡游 {:03}",j/20);
            fs::create_directories(folder);
            auto stem=std::format(L"DSC{:05}",i);
            auto raw=folder/(stem+(j%2?L".ArW":L".ARW"));
            fs::create_hard_link(photo,raw);
            expected.insert(raw.native());
            if(j%100==0)moved.push_back(raw);
            fs::create_hard_link(jpg,folder/((j%10?L"单独":L"")+stem+L".JpG"));
            fs::create_hard_link(other,folder/(stem+L".txt"));
            fs::create_hard_link(other,folder/(stem+L".xmp"));
        }
    }
    CHECK(expected.size()==size_t(photos) && moved.size()==size_t(changed));
    std::cout<<std::format("4 temporary NTFS roots, {} ARW paths ({} isolated source copies), {} JPEG, {} other, 4 renamed JPEG impostors\n",photos,photos/perSource,photos,2*photos);
    std::cout<<"phase,first_result_ms,final_ms,raw_paths,pair_candidates,rejected,reused,directories,enumerated_entries\n";
    measure(request,db,expected,"build",0,pairs);
    measure(request,db,expected,"cached",photos,pairs);
    for(auto& path:moved) {
        auto renamed=path.parent_path()/(L"重命名 "+path.filename().native());
        fs::rename(path,renamed);
        expected.erase(path.native());
        expected.insert(renamed.native());
    }
    measure(request,db,expected,"renamed",photos-changed,pairs-changed);
    request.refresh=true;
    measure(request,db,expected,"force_reinspect",0,pairs-changed);
    std::cout<<std::format("PASS {} checks. All expected ARW paths and zero standalone JPEG in all four final results.",passes)<<std::endl;
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
