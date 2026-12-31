#include "update.hpp"
#include <fstream>
#include <sstream>
#include <set>

namespace c2::update {
namespace {
using Handle=std::unique_ptr<void,decltype(&CloseHandle)>;
fs::path image(){
    std::wstring path(32768,L'\0');
    auto n=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
    if(!n||n>=path.size())throw Problem("无法确认当前程序位置。");
    path.resize(n);
    return path;
}
fs::path installation(){
    constexpr auto key=LR"(Software\Microsoft\Windows\CurrentVersion\Uninstall\{C87821E8-BF12-4F89-B51E-BB671F15ABC5}_is1)";
    std::wstring location(32768,L'\0');
    DWORD bytes=DWORD(location.size()*sizeof(wchar_t));
    auto rc=RegGetValueW(HKEY_CURRENT_USER,key,L"InstallLocation",RRF_RT_REG_SZ|RRF_SUBKEY_WOW6464KEY,
        nullptr,location.data(),&bytes);
    if(rc==ERROR_FILE_NOT_FOUND || rc==ERROR_PATH_NOT_FOUND)return {};
    if(rc!=ERROR_SUCCESS)throw Problem("无法确认当前安装信息，请检查 Windows 安装记录。");
    location.resize(wcslen(location.c_str()));
    return location;
}
std::wstring quoted(const fs::path& path){return L"\""+path.native()+L"\"";}
Handle start(const fs::path& exe,const std::wstring& args,const fs::path& cwd) {
    STARTUPINFOW info{sizeof(info)};
    PROCESS_INFORMATION process{};
    std::wstring cmd=quoted(exe)+L" "+args;
    if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,cwd.c_str(),&info,&process))
        throw Problem("无法启动更新程序，请检查程序目录权限和磁盘空间。");
    CloseHandle(process.hThread);
    return Handle(process.hProcess,CloseHandle);
}
// Pin the verified file against modification/deletion until CreateProcess or extraction completes.
struct Pinned {
    Handle stream{nullptr,CloseHandle};
    std::string bytes;
    explicit Pinned(const fs::path& path,size_t limit=64*MiB) {
        auto h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(h==INVALID_HANDLE_VALUE)throw Problem("无法读取更新文件，请重新下载。");
        stream.reset(h);
        LARGE_INTEGER n{};
        DWORD read=0;
        if(!GetFileSizeEx(h,&n)||n.QuadPart<=0||n.QuadPart>int64_t(limit))
            throw Problem("更新文件大小不正确。");
        bytes.resize(size_t(n.QuadPart));
        if(!ReadFile(h,bytes.data(),DWORD(bytes.size()),&read,nullptr)||read!=bytes.size())
            throw Problem("无法读取完整更新文件。");
    }
};
Release verifiedRelease(const fs::path& work){
    auto r=parse(Pinned(work/L"latest.json",32768).bytes);
    if(!newer(r.version,current()))throw Problem("只能更新至更高版本。");
    return r;
}
void plain(const fs::path& root,const fs::path& relative){
    auto path=root;
    for(const auto& part:relative){
        path/=part;
        auto attr=GetFileAttributesW(path.c_str());
        if(attr!=INVALID_FILE_ATTRIBUTES&&(attr&FILE_ATTRIBUTE_REPARSE_POINT))
            throw Problem("更新目录包含链接。请在独立的普通文件夹中解压便携版。");
    }
}
std::vector<fs::path> contents(const fs::path& source){
    // Only files owned by the portable distribution may be replaced.
    const std::set<std::string> allowed={
        "AlphaRawViewer.exe","libraw.dll","vcomp140.dll","README.md","compatibility.md","LICENSE","THIRD-PARTY.md",
        "licenses/libraw/COPYRIGHT","licenses/libraw/LICENSE.CDDL","licenses/libraw/LICENSE.LGPL",
        "licenses/libraw/LibRaw-202611-source.zip","licenses/libjpeg-turbo/LICENSE.md",
        "licenses/libjpeg-turbo/README.ijg","licenses/lcms2/LICENSE"
    };
    std::set<std::string> seen;
    std::vector<fs::path> paths;
    plain(source,L"SHA256SUMS.txt");
    std::istringstream lines(Pinned(source/L"SHA256SUMS.txt",16384).bytes);
    std::string line;
    while(std::getline(lines,line)){
        if(line.ends_with('\r'))line.pop_back();
        if(line.size()<=66||line.substr(64,2)!="  ")throw Problem("便携版文件清单格式错误。");
        auto name=line.substr(66);
        if(!allowed.contains(name)||!seen.insert(name).second)throw Problem("便携版包含无法识别的文件，请从官网下载。");
        plain(source,name);
        if(hash(Pinned(source/name).bytes)!=line.substr(0,64))throw Problem("解压后的文件校验失败。");
        if(name!="AlphaRawViewer.exe")paths.emplace_back(name);
    }
    if(!seen.contains("AlphaRawViewer.exe")||!seen.contains("libraw.dll"))throw Problem("便携版文件不完整。");
    paths.emplace_back(L"SHA256SUMS.txt");
    paths.emplace_back(L"AlphaRawViewer.exe");
    return paths;
}
}
Mode modeAt(const fs::path& dir,const fs::path& registered) {
    std::error_code ec;
    if(!registered.empty() && fs::equivalent(dir,registered,ec))return Mode::Installer;
    if(fs::exists(dir/L"unins000.dat")||fs::exists(dir/L"unins000.exe"))
        throw Problem("安装目录与 Windows 记录不符，请从官网下载并重新安装。");
    return Mode::Portable;
}
Mode mode(){return modeAt(image().parent_path(),installation());}

void launch(const fs::path& work,Mode expected){
    auto r=verifiedRelease(work);
    auto target=image().parent_path();
    if(mode()!=expected)throw Problem("安装信息已变化，请重新检查更新。");
    const auto& asset=r.package(expected);
    auto path=work/asset.name;
    Pinned package(path);
    verify(asset,package.bytes);
    if(expected==Mode::Installer){
        start(path,L"/DIR="+quoted(target)+L" /NORESTART /NOCLOSEAPPLICATIONS",work);
        return;
    }
    // Run a temporary copy so Windows releases the EXE and its loaded DLLs.
    auto helper=work/L"AlphaUpdate.exe";
    fs::copy_file(image(),helper);
    start(helper,L"--apply-portable "+std::to_wstring(GetCurrentProcessId())+L" "+quoted(target),work);
}

void replacePortable(const fs::path& source,const fs::path& target,const fs::path& backup){
    auto files=contents(source);
    for(auto& path:files){
        plain(target,path);
        if(fs::exists(target/path)&&!fs::is_regular_file(target/path))
            throw Problem("程序文件路径已被其他目录占用。");
    }
    if(!fs::create_directory(backup))throw Problem("无法创建便携版备份目录。");
    size_t done=0;
    bool moved=false;
    try{
        for(const auto& path:files){
            moved=false;
            fs::create_directories((target/path).parent_path());
            if(fs::exists(target/path)){
                fs::create_directories((backup/path).parent_path());
                fs::rename(target/path,backup/path);
                moved=true;
            }
            fs::rename(source/path,target/path);
            ++done;moved=false;
        }
    }catch(...){
        bool restored=true;
        auto restore=[&](const fs::path& from,const fs::path& to){
            std::error_code ec;
            fs::rename(from,to,ec);
            if(ec)restored=false;
        };
        if(moved)restore(backup/files[done],target/files[done]);
        while(done){
            const auto& path=files[--done];
            restore(target/path,source/path);
            std::error_code ec;
            if(fs::exists(backup/path,ec))restore(backup/path,target/path);
            if(ec)restored=false;
        }
        if(!restored)throw Problem("无法完整恢复程序，请保留备份并重新解压便携版。备份位置\n"+utf8(backup.native()));
        throw Problem("文件被占用或无法写入，已恢复原有程序。请关闭其他实例后重试。");
    }
}
void applyPortable(DWORD parent,const fs::path& target){
    auto self=image(),work=self.parent_path();
    if(!parent||!target.is_absolute()||self.filename()!=L"AlphaUpdate.exe"||
       !work.filename().native().starts_with(L"AlphaRAW-{")||modeAt(target,installation())!=Mode::Portable)
        throw Problem("便携版更新位置不正确。");
    Handle previous(OpenProcess(SYNCHRONIZE,FALSE,parent),CloseHandle);
    if(!previous&&GetLastError()!=ERROR_INVALID_PARAMETER)throw Problem("无法确定原程序是否已退出。");
    auto r=verifiedRelease(work);
    auto zip=work/r.portable.name;
    Pinned file(zip);
    verify(r.portable,file.bytes);
    auto exe=target/L"AlphaRawViewer.exe";
    if(Pinned(exe).bytes!=Pinned(self).bytes)throw Problem("当前程序已变化，请重新检查更新。");
    auto stage=target/(L"."+work.filename().native());
    if(!fs::create_directory(stage))throw Problem("便携版目录不可写，请将程序复制到可写目录后再更新。");
    wchar_t system[MAX_PATH]{};
    if(!GetSystemDirectoryW(system,MAX_PATH))throw Problem("找不到 Windows 系统目录。");
    fs::path tar=fs::path(system)/L"tar.exe";
    if(!fs::is_regular_file(tar))throw Problem("系统缺少 tar.exe，请从官网下载并解压便携版。");
    auto extract=start(tar,L"-xf "+quoted(zip)+L" -C "+quoted(stage),work);
    DWORD code=1;
    if(WaitForSingleObject(extract.get(),INFINITE)!=WAIT_OBJECT_0||
       !GetExitCodeProcess(extract.get(),&code)||code!=0)throw Problem("无法解压便携版，原有程序未更改。");
    if(previous && WaitForSingleObject(previous.get(),120000)!=WAIT_OBJECT_0)
        throw Problem("等待原程序退出超时，未替换任何文件。");
    if(modeAt(target,installation())!=Mode::Portable || Pinned(exe).bytes!=Pinned(self).bytes)
        throw Problem("程序目录已变化，已取消更新。");
    auto source=stage/fs::path(r.portable.name).stem();
    replacePortable(source,target,stage/L"backup");
    start(exe,L"",target);
}
} // namespace c2::update
