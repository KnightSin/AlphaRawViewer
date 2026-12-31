#include "ratings.hpp"
#include <cerrno>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <copyfile.h>

namespace alpha {
namespace {
struct File {
    int fd=-1;
    explicit File(int value):fd(value){}
    File(const File&)=delete;
    ~File(){if(fd>=0)::close(fd);}
};
bool same(const struct stat& a,const struct stat& b){
    return a.st_dev==b.st_dev && a.st_ino==b.st_ino && a.st_size==b.st_size &&
        a.st_mtimespec.tv_sec==b.st_mtimespec.tv_sec && a.st_mtimespec.tv_nsec==b.st_mtimespec.tv_nsec;
}
struct Snapshot {
    File file;
    struct stat info{};
    std::string bytes;

    Snapshot(const fs::path& path,bool writing):
        file(::open(path.c_str(),O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC)){
        int fd=file.fd;
        if(fd<0){
            if(errno==ENOENT)return;
            throw Problem("无法读取 XMP，请检查权限或符号链接");
        }
        if(::fstat(fd,&info) || !S_ISREG(info.st_mode) || info.st_nlink!=1 ||
           info.st_size<=0 || uint64_t(info.st_size)>64*MiB)
            throw Problem("XMP 为空、过大、不是普通文件或有多个链接");
        if(writing && (!(info.st_mode&0222) || ::access(path.c_str(),W_OK)))
            throw Problem("XMP 只读，已保留原文件");
        bytes.resize(size_t(info.st_size));
        for(size_t n=0;n<bytes.size();){
            auto amount=::read(fd,bytes.data()+n,bytes.size()-n);
            if(amount<0 && errno==EINTR)continue;
            if(amount<=0)throw Problem("XMP 读取不完整");
            n+=size_t(amount);
        }
        struct stat now{};
        if(::fstat(fd,&now) || !same(info,now))throw Problem("读取时 XMP 已改变，请刷新");
    }
};
struct Scratch {
    fs::path path;
    bool keep=false;
    ~Scratch(){if(!keep)::unlink(path.c_str());}
};
void commit(const Edit& e,const Snapshot& old,const std::string& bytes){
    const auto& path=e.sidecar;
    auto name=(path.parent_path()/".arv-xmp-XXXXXX").string();
    File dest(::mkstemp(name.data()));
    if(dest.fd<0)throw Problem("无法创建 XMP，请检查目录权限和剩余空间");
    Scratch temp{name};
    for(size_t n=0;n<bytes.size();){
        auto len=::write(dest.fd,bytes.data()+n,bytes.size()-n);
        if(len<0 && errno==EINTR)continue;
        if(len<=0)throw Problem("XMP 写入失败，原文件未变");
        n+=size_t(len);
    }
    if(old.file.fd>=0){
        if(::fchmod(dest.fd,old.info.st_mode&0777) ||
           ::fcopyfile(old.file.fd,dest.fd,nullptr,COPYFILE_XATTR|COPYFILE_ACL))
            throw Problem("无法保留原 XMP 的权限和扩展属性");
    }
    if(::fsync(dest.fd)!=0)throw Problem("XMP 写入未完成，原文件未变");
    if(Input(e.photo->path).version()!=e.photo->file)throw Problem("原片已改变，请先刷新");
    if(old.file.fd<0){
        if(::renamex_np(temp.path.c_str(),path.c_str(),RENAME_EXCL)!=0)
            throw Problem("无法新建 XMP 或其他程序已创建该文件，请刷新");
        temp.keep=true;
        return;
    }
    // Compare again before replacing. A concurrent rename between this check
    // and the swap cannot destroy the external editor's displaced version.
    {
        Snapshot now(path,true);
        if(!same(old.info,now.info) || old.bytes!=now.bytes)throw Problem("外部 XMP 已改变，请先刷新");
    }
    if(::renamex_np(temp.path.c_str(),path.c_str(),RENAME_SWAP)!=0)
        throw Problem("无法原子替换 XMP，请检查磁盘格式及写权限");
    temp.keep=true;
    try {
        Snapshot replaced(temp.path,false);
        if(same(old.info,replaced.info) && replaced.bytes==old.bytes){temp.keep=false;return;}
    }catch(const std::exception&){}
    throw Problem("并发修改，外部版本已保留在同目录的 "+temp.path.filename().string());
}
std::wstring stem(const fs::path& path){return lower(pathText(path.stem()));}
} // namespace

void Sidecars::add(const fs::path& name,bool xmp){
    auto& entry=entries_[stem(name)];
    if(xmp){
        if(!entry.xmp.empty())entry.duplicate=true;
        entry.xmp=name.filename();
    }else ++entry.raws;
}
Review Sidecars::read(const Photo& p) const {
    if(!p.meta.raw)return {};
    auto it=entries_.find(stem(p.path));
    if(it==entries_.end())return {{},"无法确认文件夹中的同名原片"};
    auto& entry=it->second;
    if(entry.raws!=1 || entry.duplicate)return {{},"存在同名原片或多个同名 XMP，已禁用标记"};
    if(entry.xmp.empty())return {};
    Review out;
    out.sidecar=p.path.parent_path()/entry.xmp;
    try {
        Snapshot snapshot(out.sidecar,false);
        if(snapshot.file.fd>=0)out.tags=readTags(snapshot.bytes);
    }catch(const std::exception& ex){out.problem=ex.what();}
    return out;
}
Outcome saveTags(const Edit& e,Field field){
    auto actual=e.before;
    try{
        if(!e.photo || !e.photo->meta.raw || !isRaw(e.photo->path) ||
           e.sidecar.parent_path()!=e.photo->path.parent_path() || stem(e.sidecar)!=stem(e.photo->path) ||
           lower(pathText(e.sidecar.extension()))!=L".xmp")throw Problem("只能修改 RAW 的同名 XMP");
        Snapshot current(e.sidecar,true);
        actual=current.file.fd<0?Tags{}:readTags(current.bytes);
        auto merged=actual;merged.copy(e.after,field);
        if(merged==actual)return {actual,{}};
        auto expected=actual;expected.copy(e.before,field);
        if(expected!=actual)throw Problem("其他程序修改了同一标记，已保留磁盘版本，请按 F5 刷新");
        auto bytes=patchTags(current.bytes,merged,field);
        commit(e,current,bytes);
        return {merged,{}};
    }catch(const std::exception& ex){
        return {actual,ex.what()};
    }
}
} // namespace alpha
