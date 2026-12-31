#include "update.hpp"
#include "fixtures.hpp"

using namespace test;
using namespace c2::update;

static std::string readFile(const fs::path& path){
    std::ifstream stream(path,std::ios::binary);
    CHECK(stream.good());
    return {std::istreambuf_iterator<char>(stream),{}};
}
static void testUpdate(){
    CHECK(newer("3.10.0","3.9.99"));
    CHECK(!newer("3.2.0","3.2.0"));
    CHECK(!newer("2.99.1","3.0.0"));
    for(auto bad:{"3.2","3.2.0.1","03.2.0","3.-1.0","3.1.0-beta","3.1.99999","3.2."})
        rejected([&]{newer(bad,"3.1.4");});
    CHECK(hash("abc")=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    Package asset{L"file.zip",3,hash("abc")};
    verify(asset,"abc");
    rejected([&]{verify(asset,"xyz");});
    rejected([&]{verify(asset,"ab");});
    rejected([]{parse("{}");});
    rejected([]{parse("{\"signature\":\""+std::string(128,'0')+"\",\"release\":{}}");});
    Temp tmp;
    auto target=tmp.path/L"便携 副本",source=tmp.path/L"升级包",installed=tmp.path/L"已安装";
    for(auto& path:{target,source,installed})fs::create_directory(path);
    CHECK(modeAt(target,installed)==Mode::Portable);
    CHECK(modeAt(installed,installed/L"")==Mode::Installer);
    std::ofstream(installed/L"unins000.dat")<<"test";
    rejected([&]{modeAt(installed,{});});
    auto p=load(tmp.path);
    CHECK(p.automatic&&p.due(1234));
    p.last=3000;p.skipped="4.0.0";
    CHECK(!p.due(3000+86399)&&p.due(3000+86400));
    p.automatic=false;
    CHECK(save(tmp.path,p));
    auto settings=load(tmp.path);
    CHECK(settings.last==3000 && settings.skipped==p.skipped && !settings.automatic && !settings.due(100000));
    std::ofstream(target/L"假期.ARW")<<"photo";
    std::ofstream(target/L"假期.xmp")<<"stars";
    std::ofstream(target/L"libraw.dll")<<"old";
    std::ofstream(target/L"AlphaRawViewer.exe")<<"app";
    std::ofstream(source/L"libraw.dll")<<"new";
    std::ofstream(source/L"AlphaRawViewer.exe")<<"version";
    auto sums=source/L"SHA256SUMS.txt";
    std::ofstream(sums)<<hash("stars")<<"  ../假期.xmp\n";
    rejected([&]{replacePortable(source,target,tmp.path/L"bad");});
    std::ofstream(sums)<<hash("new")<<"  libraw.dll\n"<<hash("version")<<"  AlphaRawViewer.exe\n";
    auto lock=CreateFileW((target/L"AlphaRawViewer.exe").c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    CHECK(lock!=INVALID_HANDLE_VALUE);
    rejected([&]{replacePortable(source,target,tmp.path/L"rollback");});
    CloseHandle(lock);
    CHECK(readFile(target/L"libraw.dll")=="old" && readFile(source/L"libraw.dll")=="new");
    auto backup=tmp.path/L"backup";
    replacePortable(source,target,backup);
    CHECK(readFile(target/L"libraw.dll")=="new" && readFile(backup/L"libraw.dll")=="old");
    CHECK(readFile(target/L"AlphaRawViewer.exe")=="version" && readFile(backup/L"AlphaRawViewer.exe")=="app");
    CHECK(readFile(target/L"假期.ARW")=="photo" && readFile(target/L"假期.xmp")=="stars");
}
static void checkRelease(const fs::path& site){
    bool online=site==L"--online";
    auto r=online?check():parse(readFile(site/L"alpharawviewer/latest.json"));
    CHECK(r.version==current());
    CHECK(r.installer.name.ends_with(L"-Setup.exe")&&r.portable.name.ends_with(L".zip"));
    auto tampered=r.document;
    tampered.at(tampered.find(r.version))='9';
    rejected([&]{parse(tampered);});
    for(auto edition:{Mode::Portable,Mode::Installer}){
        std::atomic<int> percent=0;
        auto path=online?download(r,edition,{},percent):site/L"downloads/alpharawviewer";
        if(online)CHECK(percent==100);
        const auto& package=r.package(edition);
        verify(package,readFile(path/package.name));
        std::cout<<utf8(package.name)<<" "<<package.sha256<<'\n';
    }
}
int wmain(int argc,wchar_t** argv){
    try{
        testUpdate();
        if(argc==2)checkRelease(argv[1]);
        std::cout<<"PASS "<<passes<<" checks\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
