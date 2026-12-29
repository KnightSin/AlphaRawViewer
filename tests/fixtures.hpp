#pragma once
#include "library.hpp"
#include <fstream>
#include <iostream>

namespace test {
using namespace c2;
inline int passes=0;
inline void require(bool ok,const char* msg,int line) {
    if(!ok) throw Problem(std::format("Check failed on line {}: {}",line,msg));
    ++passes;
}
#define CHECK(...) ::test::require(bool(__VA_ARGS__),#__VA_ARGS__,__LINE__)
template<class Function> void rejected(Function f){
    bool failed=false;
    try {f();} catch(const Problem&) {failed=true;}
    CHECK(failed);
}
template<class Function> bool until(Function condition,int ms=5000) {
    auto until=Clock::now()+std::chrono::milliseconds(ms);
    do {
        if(condition()) return true;
        std::this_thread::sleep_for(2ms);
    }while(Clock::now()<until);
    return false;
}

// Temporary directories are unique to one test invocation. Never use the supplied
// fixture path as the scratch directory. Work only with copies of public fixtures.
struct Temp {
    fs::path parent=fs::temp_directory_path(),path;
    Temp() {
        path=parent/std::format(L"c2-test-{}-{}",GetCurrentProcessId(),GetTickCount64());
        if(!fs::create_directory(path)) throw Problem("temporary directory unavailable");
    }
    Temp(const Temp&)=delete;
    ~Temp() {
        std::error_code ec;
        if(path.filename().native().starts_with(L"c2-test-") && fs::equivalent(path.parent_path(),parent,ec))
            fs::remove_all(path,ec);
    }
};
inline void makeGallery(const fs::path& src,const fs::path& dst,int count=5) {
    fs::create_directories(dst);
    for(int n=0;n<count;n++) {
        auto p=src/std::format(L"{}.ARW",6865+n);
        auto next=dst/std::format(L"DSC{:05}.ARW",2415+n);
        fs::copy_file(p,next);
        if(n==3 || n==0) {
            auto photo=inspect(p);
            auto part=photo->meta.choose(1600);
            auto bytes=Input(p).read(part.offset,part.size);
            auto dest=n==3?next.replace_extension(L".JpG"):dst/L"旁观.jpeg";
            std::ofstream output(dest,std::ios::binary);
            output.write(reinterpret_cast<char*>(bytes.data()),bytes.size());
        }
    }
}
inline fs::path cubeFile(const fs::path& root) {
    auto path=root/L"Amber 35.cube";
    std::ofstream(path)<<"TITLE \"Amber 35\"\nLUT_3D_SIZE 2\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n"
        "0.04 0.02 0.01\n1 .03 0\n.05 .95 .01\n1 .96 .03\n.05 .03 .86\n1 .04 .9\n.05 .95 .88\n1 .97 .91\n";
    return path;
}
} // namespace test
