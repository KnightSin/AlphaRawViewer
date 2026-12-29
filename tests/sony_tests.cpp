#include "fixtures.hpp"
#include "workspace.hpp"
#include <bcrypt.h>
#include <set>
#include <sstream>

using namespace test;
namespace {
// Regression check for the model/extension filter only. No image data is decoded.
void documentedModels(const fs::path& csv) {
    std::ifstream records(csv);
    std::string row;
    CHECK(std::getline(records,row) && row.starts_with("sample_id,exif_model,format,"));
    std::set<std::string> models;
    while(std::getline(records,row)) {
        std::istringstream columns(row);
        std::string id,model,ext;
        CHECK(std::getline(columns,id,',') && std::getline(columns,model,',') && std::getline(columns,ext,','));
        if(!sonyCamera(L"SONY",wide(model)) || !rawExtension(L"."+wide(ext)))
            throw Problem("Unsupported record "+id+": "+model+" "+ext);
        models.insert(model);
    }
    CHECK(records.eof() && models.size()>=104);
    CHECK(!sonyCamera(L"SONY",L"ILCE-") && !sonyCamera(L"Canon",L"ILCE-7M5"));
    CHECK(!rawExtension(L".ARQ") && cameraBrand(rawFormat(L".DNG"))!=Brand::Sony);
    std::cout<<"PASS "<<models.size()<<" Sony model identifiers (filter only)\n";
}

// Optional byte-level checks against prior builds. Keep them separate from
// portable camera tests because compiler and decoder updates can change rounding.
std::string sha256(const void* data,size_t bytes) {
    UCHAR hash[32]{};
    CHECK(bytes<=ULONG_MAX);
    CHECK(BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,
                     static_cast<PUCHAR>(const_cast<void*>(data)),ULONG(bytes),hash,sizeof(hash))==0);
    std::string hex;
    for(auto c:hash)hex+=std::format("{:02x}",c);
    return hex;
}
void checkPixels(const fs::path& dir,const fs::path& baseline,size_t expected,bool sony=false) {
    std::ifstream records(baseline);
    std::string row;
    std::set<std::string> photos;
    int looks=0;
    while(std::getline(records,row)){
        if(row.starts_with("Look ")){
            CHECK(sony && ++looks<=10);
            auto grade=makeGrade(looks,0);
            auto hash=sha256(grade->values.data(),grade->values.size()*sizeof(Node));
            if(row!=std::format("Look {} {}",looks,hash))throw Problem(std::format("Sony look {} changed",looks));
            continue;
        }
        auto name=row.substr(0,row.find(' '));
        auto path=fs::path(name);
        CHECK(path==path.filename() && isRaw(path));
        CHECK((cameraBrand(rawFormat(path.extension().native()))==Brand::Sony)==sony);
        CHECK(photos.insert(name).second);
        auto photo=inspect(dir/path);
        auto& m=photo->meta;
        auto actual=std::format("{} {} {} {} {} {} {}",name,utf8(m.model),m.width,m.height,
                                m.orientation,m.focus.mode,m.sequence);
        for(auto q:{Quality::Thumb,Quality::Fast,Quality::Develop}){
            auto f=decode(*photo,q);
            actual+=std::format(" {}x{} {}",f->w,f->h,sha256(f->pixels.data(),f->size()));
        }
        if(actual!=row)throw Problem("Pixel or metadata output changed for "+name+"\n"+actual);
    }
    CHECK(records.eof() && photos.size()==expected && looks==(sony?10:0));
}
void allPixels(const fs::path& root,const fs::path& refs) {
    checkPixels(root,refs/"sony-pixels-2.2.0.txt",30,true);
    checkPixels(root/"brands",refs/"brand-pixels-3.0.0.txt",18);
    checkPixels(root/"extended",refs/"extended-pixels-3.1.0.txt",26);
    std::ifstream records(refs/"camera-looks-3.1.0.csv");
    std::string row;
    CHECK(std::getline(records,row) && row=="brand,look,sha256");
    constexpr std::pair<Brand,const char*> profiles[]{{Brand::Nikon,"Nikon"},{Brand::Canon,"Canon"},
            {Brand::Fujifilm,"Fujifilm"},{Brand::Panasonic,"Panasonic"},{Brand::Ricoh,"Ricoh"},
            {Brand::Leica,"Leica"},{Brand::Generic,"Generic"}};
    for(auto [brand,name]:profiles){
        for(int i=1;i<=10;++i){
            auto grade=makeGrade(i,0,{},brand);
            auto hash=sha256(grade->values.data(),grade->values.size()*sizeof(Node));
            if(!std::getline(records,row) || row!=std::format("{},{},{}",name,i,hash))
                throw Problem(std::format("{} look {} changed",name,i));
        }
    }
    CHECK(!std::getline(records,row) && records.eof());
    std::cout<<"PASS 74 photos, 222 decoded frames, 80 look tables\n";
}

void camera(const fs::path& path,const std::wstring& model) {
    auto photo=inspect(path), catalog=inspect(path,true);
    auto& m=photo->meta;
    const auto& cached=catalog->meta;
    std::cout << utf8(path.filename().native()) << " " << utf8(m.model) << " "
              << m.width << "x" << m.height << " preview=" << m.choose(INT_MAX).longEdge()
              << " full=" << m.fullPreview << " catalog=" << cached.fullPreview << std::flush;
    CHECK(m.model==model && m.raw && m.make==L"SONY");
    CHECK(m.width>2000 && m.height>1500 && !m.previews.empty());
    CHECK(cached.model==m.model && cached.width==m.width && cached.height==m.height);
    CHECK(cached.fullPreview==m.fullPreview && cached.previews.empty());
    CHECK(photo->search.find(lower(m.cameraName()))!=std::wstring::npos);
    CHECK(decode(*catalog,Quality::Thumb)->quality==Quality::Thumb);
    CHECK(decode(*catalog,Quality::Fast)->quality==Quality::Fast);
    if(m.fullPreview)CHECK(decode(*photo,Quality::Full)->quality==Quality::Full);
    auto developed=decode(*catalog,Quality::Develop);
    std::cout << " developed=" << developed->w << "x" << developed->h << std::endl;
    int w=m.width,h=m.height;
    if(m.orientation>=5)std::swap(w,h);
    CHECK(developed->w==w && developed->h==h && !developed->reducedRaw);
    CHECK(developed->quality==Quality::Develop && developed->size()==size_t(w)*h*4);
    if(model==L"ILCE-7M5")CHECK(m.cameraName()==L"A7M5" && m.fullPreview);
    if(model==L"ILCE-6700")CHECK(m.cameraName()==L"A6700" && m.fullPreview);
    if(model==L"DSC-RX100" || model==L"NEX-5")CHECK(!m.fullPreview);
    if(model==L"DSC-F828")CHECK(m.typeText()==L"SRF" && !m.fullPreview);
    if(model==L"DSC-R1")CHECK(m.typeText()==L"SR2" && !m.fullPreview);
}

void mixed(const fs::path& src,const fs::path& temp) {
    auto folder=temp/L"混合机型";
    fs::create_directory(folder);
    for(auto name:{L"1351.SRF",L"3221.SR2",L"1457.ARW",L"6868.ARW",L"8846.ARW",L"6735.ARW"})
        fs::copy_file(src/name,folder/name);
    Browse request{{},Source::Library,{folder},false,false};
    for(int pass=0;pass<2;pass++){
        Message complete;
        bool cache=false;
        scan(request,pass,temp/L"index",{},[&](Message&& m){
            if(m.type==Update::Cache)cache=true;
            if(m.type==Update::Complete)complete=std::move(m);
        });
        CHECK(cache==(pass==1) && complete.items.size()==6 && complete.info.warning.empty());
        CHECK(complete.info.reused==(pass?6:0));
        for(auto& item:complete.items) {
            auto& meta=item.photo->meta;
            auto p=inspect(item.photo->path);
            CHECK(meta.model==p->meta.model && meta.fullPreview==p->meta.fullPreview);
            CHECK(meta.sequence==p->meta.sequence && meta.cameraSerial==p->meta.cameraSerial);
        }
    }
    Workspace ws(temp/L"workspace",{},512*MiB);
    ws.open({folder/L"1457.ARW",Source::Folder,{},false,false});
    auto settle=[&]{
        CHECK(until([&]{ws.tick();return ws.frame && !ws.scanning && ws.settled() && !ws.images.queued();},30000));
        CHECK(ws.issue.empty() && ws.warning.empty());
    };
    settle();
    CHECK(ws.count()==6 && ws.primary()->meta.model==L"NEX-5");
    CHECK(ws.frame->quality==Quality::Fast && !ws.developing());
    CHECK(!ws.images.get(ws.primary(),Quality::Full).frame && !ws.images.get(ws.primary(),Quality::Develop).frame);
    ws.run({Command::Actual});settle();
    CHECK(ws.developing() && ws.frame->quality==Quality::Develop);
    ws.run({Command::Embedded});settle();
    CHECK(ws.frame->quality==Quality::Fast && !ws.developing());
    ws.run({Command::Fit});settle();
    ws.filterText(L"a7m5");settle();
    CHECK(ws.count()==1 && ws.primary()->meta.model==L"ILCE-7M5" && ws.frame->quality==Quality::Full);
}

void directories(const fs::path& src,const fs::path& temp){
    CHECK(isRaw(L"DSC.sR2") && isRaw(L"DSC.Srf") && !isRaw(L"DSC.ARQ"));
    CHECK(!sonyCamera(L"Canon",L"ILCE-7CM2") && !sonyCamera(L"SONY",L"?LCE-7CM2"));
    CHECK(validResolution(9600,6376) && !validResolution(16384,16384));
    // Reproduce the late IFD0 layout of an early NEX using an isolated copy.
    auto file=temp/L"late.arw";
    fs::copy_file(src/L"6868.ARW",file);
    auto prefix=Input(file).read(0,4096);
    CHECK(prefix[4]==8 && prefix[9]==0);
    auto tail=uint32_t(fs::file_size(file));
    {
        std::fstream f(file,std::ios::binary|std::ios::in|std::ios::out);
        f.seekp(tail);f.write(reinterpret_cast<const char*>(prefix.data()+8),6+12*prefix[8]);
        f.seekp(4);f.write(reinterpret_cast<const char*>(&tail),4);CHECK(f.good());
    }
    CHECK(inspect(file,true)->meta.model==L"ILCE-7CM2");
    CHECK(inspect(file)->meta.fullPreview);
    std::ofstream(file,std::ios::binary|std::ios::trunc).write(reinterpret_cast<const char*>(prefix.data()),128);
    rejected([&]{inspect(file);});
}
} // namespace

int wmain(int argc,wchar_t** argv) try {
    if(argc==4 && std::wstring_view(argv[1])==L"--pixels"){
        checkPixels(argv[2],argv[3],30,true);
        std::cout<<"PASS 30 Sony photos, 90 decoded frames, 10 look tables\n";
        return 0;
    }
    if(argc==4 && std::wstring_view(argv[1])==L"--all-pixels"){
        allPixels(argv[2],argv[3]);
        return 0;
    }
    CHECK(argc==3);
    if(std::wstring_view(argv[1])==L"--models") {
        documentedModels(argv[2]);
        return 0;
    }
    Temp temp;
    fs::path root=argv[1];
    directories(root,temp.path);
    mixed(root,temp.path);
    std::ifstream manifest{fs::path(argv[2])};
    std::string row;
    CHECK(std::getline(manifest,row));
    std::set<std::string> bodies;
    int count=0,failures=0;
    while(std::getline(manifest,row)){
        std::istringstream columns(row);
        std::string id,model,ext;
        CHECK(std::getline(columns,id,',') && std::getline(columns,model,',') && std::getline(columns,ext,','));
        try {
            camera(root/(id+"."+ext),wide(model));
            bodies.insert(model);++count;
        } catch(const std::exception& e) {
            std::cerr<<" FAIL "<<id<<" "<<e.what()<<std::endl;
            ++failures;
        }
    }
    CHECK(!failures && count>=30);
    std::cout<<"PASS "<<count<<" files, "<<bodies.size()<<" models, "<<passes<<" checks\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
