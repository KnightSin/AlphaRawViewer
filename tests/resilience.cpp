#include "fixtures.hpp"
#include "workspace.hpp"

using namespace test;
namespace {
void storageFaults(const fs::path& root) {
    Photo photo;photo.path=L"synthetic.ARW";photo.meta.raw=true;photo.file.id="stable";
    const Mark wanted{5,3,1};
    {
        MarkStore store(root);
        {
            Db another(root/L"marks.sqlite3");
            Transaction hold(another);
            store.set(photo,wanted);
            CHECK(!store.flush());
            CHECK(store.saving()&&!store.problem().empty());
            CHECK(store.get(photo)==wanted);
            rejected([&]{store.backup();});
            hold.commit();
        }
        CHECK(store.flush(true));
        CHECK(!store.saving()&&store.problem().empty());
        auto path=store.backup();
        CHECK(fs::is_regular_file(path));
        CHECK(!fs::exists(root/L"synthetic.ARW"));
    }
    MarkStore reloaded(root);
    CHECK(reloaded.get(photo)==wanted);
}
void cubeTests(const fs::path& root) {
    auto good=cubeFile(root);
    auto cube=readLut(good);
    CHECK(cube->size==2 && cube->values.size()==8);
    auto end=cube->sample({1,1,1});
    CHECK(std::abs(end.b-.91f)<1e-5f&&std::abs(end.r-1)<1e-5f);
    auto mid=cube->sample({.5f,.5f,.5f});
    CHECK(mid.r>mid.b);
    auto big=root/L"大 65.cube";
    {
        std::ofstream dest(big,std::ios::binary);
        dest<<"\xef\xbb\xbf# UTF-8\r\n TITLE \"stress\"\r\nLUT_3D_SIZE 65\r\nLUT_3D_INPUT_RANGE +0 1.0 # range\r\n";
        for(int i=0;i<65*65*65;++i)dest<<"+1.0e-2 \t.2 3e-1 # comment\r\n";
    }
    int checkpoints=0;
    rejected([&]{readLut(big,[&]{return ++checkpoints>3;});});
    CHECK(checkpoints==4);
    auto start=Clock::now();
    auto large=readLut(big);
    CHECK(large->size==65 && large->values.size()==274625);
    CHECK(std::abs(large->sample({.75f,1,.6f}).b-.3f)<1e-6f);
    std::cout<<"65^3 LUT parse ms "<<std::chrono::duration<double,std::milli>(Clock::now()-start).count()<<"\n";
    auto test=root/L"bad.cube";
    for(auto invalid:{"LUT_3D_SIZE 1\n","LUT_3D_SIZE 66\n","LUT_3D_SIZE 2\n0 0 0\n",
        "LUT_1D_SIZE 1\n","LUT_3D_SIZE 2\nLUT_3D_SIZE 3\n","TITLE \"abc\"\n1 1 1\n",
        "LUT_3D_SIZE 2\n0 0 inf\n","DOMAIN_MIN 3 3 3\nLUT_3D_SIZE 2\n",
        "","LUT_3D_SIZE 2\n+-1 1 1","LUT_3D_SIZE +2\n0 0 1 2\n","LUT_3D_SIZE 2.0\n"}) {
        std::ofstream(test)<<invalid;
        rejected([&]{readLut(test);});
    }
    CHECK(!makeGrade(0,0));
    for(int look=0;look<=10;look++)for(int preset=0;preset<5;preset++) {
        auto grade=makeGrade(look,preset,cube);
        CHECK(grade&&grade->size==33);
        auto c=grade->sample({.4f,.72f,.9f});
        CHECK(std::isfinite(c.r)&&std::isfinite(c.g)&&std::isfinite(c.b)&&c.g>=0&&c.g<=1);
    }
}
struct ReadOnly {
    fs::path path;
    DWORD old;
    Handle lock;
    explicit ReadOnly(const fs::path& p):path(p),old(GetFileAttributesW(path.c_str())) {
        if(old==INVALID_FILE_ATTRIBUTES || !SetFileAttributesW(path.c_str(),old|FILE_ATTRIBUTE_READONLY))
            throw Problem("cannot protect test fixture");
        lock.reset(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    }
    ~ReadOnly(){lock.reset();SetFileAttributesW(path.c_str(),old);}
};
void files(const fs::path& root,const fs::path& src) {
    auto folder=root/L"只读测试",db=root/L"database";
    fs::create_directory(folder);
    auto path=folder/L"DSC00002.ARW";
    auto sample=src/L"6868.ARW";
    fs::copy_file(sample,path);
    auto before=inspect(path);
    {
        ReadOnly protect(path);CHECK(protect.lock);
        Workspace m(db);
        m.open({path,Source::Folder,{},false,false});
        CHECK(until([&]{m.tick();return m.frame&&m.settled()&&m.images.queued()==0;}));
        CHECK(m.frame->w==7008);
        m.shown(true);
        m.run({Command::Flag,-1});m.run({Command::Stars,4});m.run({Command::Color,5});
        CHECK(m.mark()==Mark{4,5,-1}&&m.marks.flush());
        auto camera=m.frame;
        CHECK(m.modeLabel()==L"机内预览 · 全尺寸");
        m.run({Command::Look,9});
        CHECK(until([&]{m.tick();return m.frame&&m.frame->quality==Quality::Develop;},15000));
        CHECK(m.applied()&&m.focus());
        CHECK(m.modeLabel().starts_with(L"RAW预览") && m.modeLabel().find(L"BW")!=std::wstring::npos);
        // Simulate a pending/failed RAW request with the real camera preview still visible.
        auto developed=m.frame;
        m.frame=camera;
        CHECK(m.modeLabel()==L"正在生成 RAW预览");
        m.issue=L"RAW 读取失败";
        CHECK(!m.applied() && m.modeLabel()==L"机内预览 · 全尺寸");
        m.frame=developed;m.issue.clear();
        m.run({Command::Compare});CHECK(!m.applied());
        m.xmp.flush(true);m.tick();
        auto xmp=Input(sidecar(path));
        auto xml=xmp.read(0,xmp.version().size);
        CHECK(readRating({reinterpret_cast<const char*>(xml.data()),xml.size()}).value==4);
        CHECK(std::distance(fs::directory_iterator(folder),fs::directory_iterator{})==2);
        CHECK(Input(path).version()==before->file);
    }
    CHECK(Input(path).version()==before->file);
    auto original=Input(sample).read(0,before->file.size);
    CHECK(Input(path).read(0,before->file.size)==original);
    {
        std::ofstream(db/L"index.sqlite3")<<"invalid catalog";
        Browse disk{{},Source::Library,{folder},false,false};
        Message last;
        scan(disk,1,db,{},[&](Message&& update){last=std::move(update);});
        CHECK(last.type==Update::Complete&&last.items.size()==1&&!last.info.warning.empty());
        MarkStore marks(db);CHECK(marks.get(*last.items[0].photo)==Mark{4,5,-1});
    }
    // Erase only the JPEG SOI bytes in an isolated copy. The RAW mosaic and
    // the source asset are never modified. This forces the real LibRaw fallback.
    auto copy=folder/L"damaged-preview.ARW";
    for(auto& jpeg:before->meta.previews) {
        CHECK(original.at(jpeg.offset)==0xff);
        original.at(jpeg.offset)=0;
    }
    std::ofstream(copy,std::ios::binary).write(reinterpret_cast<const char*>(original.data()),original.size());
    auto broken=inspect(copy);
    CHECK(broken->meta.previews.empty());
    rejected([&]{decode(*broken,Quality::Thumb);});
    auto recovered=decode(*broken,Quality::Full);
    CHECK(recovered->quality==Quality::Develop&&recovered->w==7008&&recovered->h==4672);
    auto fast=decode(*broken,Quality::Fast);
    CHECK(fast->w>=3000&&fast->w<recovered->w);
    CHECK(std::wstring_view(previewSource(*recovered,true))==L"RAW预览");
    CHECK(std::wstring_view(previewSource(*fast,true))==L"RAW预览 · 快速");
    int checks=0;
    rejected([&]{decode(*broken,Quality::Develop,[&]{return ++checks>6;});});
    CHECK(checks>6);
    auto fake=folder/L"foreign.arw";
    auto signature=std::string_view("ILCE-7CM2");
    auto tag=std::search(original.begin(),original.end(),signature.begin(),signature.end());
    CHECK(tag!=original.end());*tag='?';
    std::ofstream(fake,std::ios::binary).write(reinterpret_cast<const char*>(original.data()),65536);
    rejected([&]{inspect(fake);});rejected([&]{inspect(fake,true);});
}
}
int wmain(int argc,wchar_t** argv) try {
    Temp temp;
    storageFaults(temp.path/L"storage");cubeTests(temp.path);
    if(argc>1)files(temp.path,argv[1]);
    std::cout<<"PASS resilience: "<<passes<<" checks\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
