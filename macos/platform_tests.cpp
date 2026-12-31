#include "../tests/check.hpp"
#include <fstream>
#include <unistd.h>

using namespace test;
int main()try{
    CHECK(utf8(wide("相机/旅行 📷.ARW"))=="相机/旅行 📷.ARW");
    CHECK(lower(L"RAW 样片")==L"raw 样片");
    CHECK(isRaw("测试.ARW") && isJpeg("测试.JpEg") && !isRaw("foo.ARW.tmp"));
    CHECK(sonyCamera(L"Sony",L"ILCE-7CM2"));
    CHECK(brandFromMake(L"LEICA CAMERA AG")==Brand::Leica);
    Meta m;
    m.when=L"1970-01-01 00:00:00";
    m.subSecond=L"1234";
    CHECK(m.captureTimeMs()==11644473600123LL);
    m.when=L"2025-02-29 12:00:00";
    CHECK(m.captureTimeMs()==-1);

    auto dir=fs::temp_directory_path()/std::format("alpha-mac-{}-{}",getpid(),Clock::now().time_since_epoch().count());
    CHECK(fs::create_directory(dir));
    auto path=dir/"图像 📷.ARW";
    std::ofstream(path,std::ios::binary)<<"0123456789";
    Input file(path);
    CHECK(file.version().size==10 && file.unchanged());
    CHECK(file.read(8,2)==Bytes{'8','9'});
    CHECK(file.read(0,1)==Bytes{'0'} && file.read(10,0).empty());
    rejected([&]{file.read(8,3);});
    rejected([&]{file.read(UINT64_MAX,1);});
    rejected([&]{Input invalid(dir);});
    std::ofstream(path,std::ios::app)<<"x";
    CHECK(!file.unchanged());
    std::cout<<"PASS "<<passes<<" macOS platform checks\n";
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
