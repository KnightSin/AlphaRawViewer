#include "xmp.hpp"
#include <objbase.h>
namespace c2 {
fs::path sidecar(fs::path raw){return raw.replace_extension(L".xmp");}
namespace {
// This database only caches observations. In-flight changes have a separate crash journal.
constexpr char schema[]=R"(PRAGMA journal_mode=WAL;PRAGMA synchronous=NORMAL;
CREATE TABLE IF NOT EXISTS snapshots(id TEXT PRIMARY KEY,stamp TEXT,data TEXT) WITHOUT ROWID;)";
std::string fingerprint(const fs::path& path) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if(!GetFileAttributesExW(extendedPath(path).c_str(),GetFileExInfoStandard,&a)){
        if(GetLastError()==ERROR_FILE_NOT_FOUND)return "-";
        throw Problem("无法检查 XMP，请确认目录权限");
    }
    if(skipAttributes(a.dwFileAttributes)||(a.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||
       a.nFileSizeHigh || a.nFileSizeLow>64*MiB || !a.nFileSizeLow)
        throw Problem("XMP 为空、过大、离线或为链接，已停止同步");
    return std::format("{}-{}-{}",ticks(a.ftCreationTime),ticks(a.ftLastWriteTime),a.nFileSizeLow);
}
std::string xmlText(const fs::path& path){
    Input in(path);
    if(!in.version().size || in.version().size>64*MiB)throw Problem("XMP 大小异常");
    auto bytes=in.read(0,size_t(in.version().size));
    if(!in.unchanged())throw Problem("读取时 XMP 已改变，请重试");
    return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}
struct XmpChanged : std::runtime_error {using std::runtime_error::runtime_error;};
void saveAtomic(const fs::path& path,const std::string& stamp,const std::string& original,
                const std::string& content,const fs::path& recovery){
    GUID guid{};if(FAILED(CoCreateGuid(&guid)))throw Problem("无法创建 XMP 临时文件");
    wchar_t name[48]{};StringFromGUID2(guid,name,48);
    auto temp=path.parent_path()/(std::wstring(name)+L".tmp"),backup=temp;
    backup.replace_extension(L".bak");
    auto file=extendedPath(path),out=extendedPath(temp),bak=extendedPath(backup);
    Handle stream(CreateFileW(out.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(!stream)throw Problem("无法创建 XMP，请检查写权限与剩余空间");
    try{
        DWORD n=0;
        if(!WriteFile(stream.get(),content.data(),DWORD(content.size()),&n,nullptr)||
           n!=content.size()||!FlushFileBuffers(stream.get()))throw Problem("XMP 写入失败，原文件未变");
        stream.reset();
        bool fresh=stamp=="-";
        Handle guard;
        if(!fresh){
            guard.reset(CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
                FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
            BY_HANDLE_FILE_INFORMATION info{};
            if(!guard || !GetFileInformationByHandle(guard.get(),&info) || info.nNumberOfLinks!=1 ||
                info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_READONLY))
                throw Problem("XMP 正在使用、只读或有多个链接");
        }
        if(!fresh&&!recovery.empty()){
            // Only a same-field collision needs a recovery copy. Keep it out
            // of the photo directory and never replace a previous backup.
            fs::create_directories(recovery);
            auto copy=recovery/(path.stem().native().substr(0,64)+L"-"+name+L".xmp");
            if(!CopyFileW(file.c_str(),extendedPath(copy).c_str(),TRUE))
                throw Problem("无法备份外部 XMP，原文件保持不变");
        }
        if(fingerprint(path)!=stamp || (!fresh && xmlText(path)!=original))
            throw XmpChanged("XMP 正在被其他程序修改");
        if(fresh){
            if(!MoveFileExW(out.c_str(),file.c_str(),MOVEFILE_WRITE_THROUGH)){
                if(GetLastError()==ERROR_ALREADY_EXISTS||GetLastError()==ERROR_FILE_EXISTS)
                    throw XmpChanged("其他程序已创建 XMP");
                throw Problem("无法创建 XMP，检查目录权限");
            }
        }else{
            if(!ReplaceFileW(file.c_str(),out.c_str(),bak.c_str(),0,nullptr,nullptr)){
                if(GetFileAttributesW(bak.c_str())!=INVALID_FILE_ATTRIBUTES)
                    MoveFileExW(bak.c_str(),file.c_str(),MOVEFILE_WRITE_THROUGH);
                throw Problem("无法原子替换 XMP，请检查占用和权限 · "+utf8(backup.filename().native()));
            }
            guard.reset();
            // ReplaceFile permits a concurrent rename. Retain its exact displaced
            // version instead of discarding another editor's work.
            if(xmlText(backup)!=original)
                throw Problem("XMP 并发替换，外部版本已保留为 "+utf8(backup.filename().native()));
            DeleteFileW(bak.c_str());
        }
    }catch(...){stream.reset();DeleteFileW(out.c_str());throw;}
}
}
XmpSync::XmpSync(const fs::path& dir,std::function<void()> wake):
    database_(dir/L"xmp.sqlite3"),journal_(dir/L"pending-xmp.sqlite3"),wake_(std::move(wake)){
    journal_.sql(R"(PRAGMA journal_mode=WAL;PRAGMA synchronous=NORMAL;
        CREATE TABLE IF NOT EXISTS pending(id TEXT PRIMARY KEY,base TEXT,data TEXT,bits INTEGER,
            blocked INTEGER,version TEXT) WITHOUT ROWID;)");
    journal_.sql("PRAGMA wal_autocheckpoint=16384;");
    intentWrite_=std::make_unique<Statement>(journal_,"INSERT OR REPLACE INTO pending VALUES(?,?,?,?,?,?)");
    intentErase_=std::make_unique<Statement>(journal_,"DELETE FROM pending WHERE id=?");
    Statement q(journal_,"SELECT id,base,data,bits,blocked,version FROM pending");
    while(q.row()){
        auto& w=intents_[q.string(0)];
        w.base=Metadata::unpack(q.string(1));w.local=Metadata::unpack(q.string(2));
        w.fields=unsigned(q.number(3));w.failed=q.number(4)!=0;w.version=q.string(5);
    }
    {Db db(database_);db.sql(schema);}
    for(auto& lane:lanes_)lane.thread=std::thread([this,&lane]{loop(lane);});
}
XmpSync::~XmpSync(){
    {std::lock_guard l(lock_);stop_=true;for(auto& lane:lanes_)lane.checks.clear();}
    for(auto& lane:lanes_)lane.signal.notify_one();
    for(auto& lane:lanes_)lane.thread.join();
}
void XmpSync::persist(const std::string& id,const Work& w){
    auto& put=*intentWrite_;put.reset();
    put.bind(1,id);put.bind(2,w.base.pack());put.bind(3,w.local.pack());
    put.bind(4,w.fields);put.bind(5,w.failed);put.bind(6,w.photo->cache);put.run();
}
void XmpSync::enqueue(PhotoPtr photo,int local,SyncOp op,int before){
    submit(photo,Metadata{local},op,Metadata{before},op==SyncOp::Edit?Rating:0u);
}
bool XmpSync::submit(PhotoPtr p,Metadata local,SyncOp op,Metadata base,unsigned fields){
    if(!p||!p->meta.raw)return false;
    auto& id=p->file.id;
    auto& lane=lanes_[std::hash<std::string>{}(id)%lanes_.size()];
    std::unique_lock l(lock_);
    auto existing=intents_.find(id);
    const bool inspecting=op==SyncOp::Check||op==SyncOp::Watch;
    if(inspecting && existing==intents_.end()){
        bool wake=lane.checks.empty();
        if(op==SyncOp::Watch&&!wake&&lane.checks.front().op==SyncOp::Watch&&lane.checks.front().photo==p)return false;
        Check check{std::move(p),{},serial_,op};
        if(!local.empty())check.local=std::make_unique<Metadata>(std::move(local));
        if(op==SyncOp::Check)lane.checks.push_back(std::move(check));
        else lane.checks.push_front(std::move(check));
        if(wake)lane.signal.notify_one();
        return false;
    }
    Work w{p,std::move(local),std::move(base),fields,op,{},{},serial_};
    if(existing!=intents_.end()){
        const auto& prior=existing->second;
        auto& version=prior.photo?prior.photo->cache:prior.version;
        if(version!=p->cache){
            // A pending operation belongs to exactly one original version.
            // A new explicit edit starts from scratch on the new version.
            if(op!=SyncOp::Edit){
                bool notify=replies_.empty();
                replies_.push_back({p,L"原片版本已变化，已跳过旧的 XMP 写入"});
                l.unlock();if(notify&&wake_)wake_();
                return false;
            }
        }else{
            if(inspecting&&prior.photo&&!prior.failed)return false;
            // A queued explicit edit beats a one-time import. Later edits
            // override just their own fields, including explicit clears.
            auto keep=op==SyncOp::Migrate?prior.fields:prior.fields&~fields;
            w.local.overlay(prior.local,keep);
            w.base.overlay(prior.base,prior.fields);
            if(keep&Framing){
                w.base.orientation=prior.base.orientation;
                w.base.geometry=prior.base.geometry;
            }
            w.fields|=prior.fields;
            w.op=SyncOp::Edit;
        }
    }
    w.serial=++serial_;w.due=Clock::now()+(op==SyncOp::Edit?110ms:0ms);
    persist(id,w);intents_[id]=w;
    // A watch notification can arrive just before the UI consumes a failed
    // write. Only an explicit new edit supersedes that diagnostic.
    if(op==SyncOp::Edit||op==SyncOp::Migrate)
        std::erase_if(replies_,[&](auto& r){return r.photo->file.id==id;});
    latest_[id]=w.serial;
    if(!lane.edits.contains(id)){lane.order.push_back(id);++pending;}
    lane.edits[id]=std::move(w);
    lane.signal.notify_one();
    return true;
}
void XmpSync::cancelChecks(){
    std::lock_guard l(lock_);for(auto& lane:lanes_)lane.checks.clear();idle_.notify_all();
}
bool XmpSync::checking(const std::unordered_map<std::string,PhotoPtr>& photos){
    std::lock_guard l(lock_);
    for(const auto& lane:lanes_){
        if(lane.checking && photos.contains(lane.checking->cache))return true;
        for(const auto& w:lane.checks)if(photos.contains(w.photo->cache))return true;
    }
    return false;
}
void XmpSync::flush(bool all){
    std::unique_lock l(lock_);flush_=true;for(auto& lane:lanes_)lane.signal.notify_one();
    idle_.wait(l,[&]{
        if(busy_||pending)return false;
        if(all)for(auto& lane:lanes_)if(!lane.checks.empty())return false;
        return true;
    });flush_=false;
}
std::vector<RatingResult> XmpSync::take(){
    std::lock_guard l(lock_);return std::exchange(replies_,{});
}
void XmpSync::loop(Lane& lane){
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    auto co=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    std::unique_ptr<Db> db;
    std::unique_ptr<Statement> lookup,upsert;
    std::unique_lock l(lock_);
    for(;;){
        lane.signal.wait(l,[&]{return stop_||!lane.checks.empty()||!lane.order.empty();});
        if(stop_&&lane.order.empty())break;
        Work w;
        if(!lane.order.empty()){
            auto it=lane.edits.find(lane.order.front());
            if(stop_||flush_||Clock::now()>=it->second.due){
                w=std::move(it->second);lane.edits.erase(it);lane.order.pop_front();
            }else if(lane.checks.empty()){
                auto due=it->second.due;lane.signal.wait_until(l,due);continue;
            }
        }
        bool editing=bool(w.photo);
        if(!editing){
            auto check=std::move(lane.checks.front());lane.checks.pop_front();
            w.photo=std::move(check.photo);w.op=check.op;w.serial=check.serial;
            if(check.local)w.local=std::move(*check.local);
            auto last=latest_.find(w.photo->file.id);
            if(last!=latest_.end()&&last->second>w.serial){idle_.notify_all();continue;}
            lane.checking=w.photo;
        }
        ++busy_;l.unlock();
        RatingResult r{w.photo};
        r.local=w.local;r.fields=w.fields;
        try{
            if(!upsert){
                db=std::make_unique<Db>(database_);db->sql("PRAGMA synchronous=NORMAL");
                lookup=std::make_unique<Statement>(*db,"SELECT data FROM snapshots WHERE id=? AND stamp=?");
                upsert=std::make_unique<Statement>(*db,"INSERT OR REPLACE INTO snapshots VALUES(?,?,?)");
            }
            for(int attempt=0;;++attempt){
                try{r=process(*lookup,*upsert,w);break;}
                catch(const XmpChanged&){if(attempt>=2)throw;}
            }
        }catch(const std::exception& e){r.problem=wide(e.what());}
        l.lock();
        auto& id=w.photo->file.id;
        auto newer=lane.edits.find(id);
        if(editing){
            --pending;
            try{
                if(newer!=lane.edits.end()){
                    if(r.problem.empty()){
                        auto& next=newer->second;
                        next.base.overlay(r.external,w.fields);
                        persist(id,next);intents_[id]=next;
                    }
                }else if(r.problem.empty()){
                    intentErase_->reset();intentErase_->bind(1,id);intentErase_->run();
                    intents_.erase(id);
                }else if(auto it=intents_.find(id);it!=intents_.end()){
                    it->second.failed=true;it->second.photo=w.photo;persist(id,it->second);
                }
            }catch(const std::exception& e){r.problem=wide(e.what());}
        }
        bool send=newer==lane.edits.end()&&(editing||w.op!=SyncOp::Check||!r.problem.empty()||
            !w.local.empty()||!r.external.empty());
        bool notify=send&&replies_.empty();
        if(send)replies_.push_back(std::move(r));
        lane.checking.reset();--busy_;idle_.notify_all();
        if(notify&&wake_){l.unlock();wake_();l.lock();}
    }
    if(SUCCEEDED(co))CoUninitialize();
}
RatingResult XmpSync::process(Statement& q,Statement& put,const Work& w){
    auto& p=*w.photo;
    auto file=sidecar(p.path);
    RatingResult r{w.photo};
    r.local=w.local;r.fields=w.fields;
    auto stamp=fingerprint(file);
    std::string xml;
    bool hit=false;
    if(stamp!="-"&&w.op==SyncOp::Check){
        q.reset();
        q.bind(1,p.file.id);q.bind(2,stamp);
        if(q.row())try{r.external=Metadata::unpack(q.string(0));hit=true;++hits;}catch(const Problem&){}
        q.reset();
    }
    auto& disk=r.external;
    if(!hit&&stamp!="-"){
        xml=xmlText(file);++parsed;disk=readMetadata(xml);
        if(fingerprint(file)!=stamp)throw XmpChanged("XMP 正在更新");
    }
    auto delta=w.base.diff(disk);
    auto dirty=w.local.diff(disk)&w.fields;
    if((w.base.rating==-2||!w.base.rating)&&(disk.rating==-2||!disk.rating))delta&=~Rating;
    bool geometry=w.base.orientation!=disk.orientation||w.base.geometry!=disk.geometry;
    if((geometry||disk.warped)&&(dirty&Framing)){
        // The original coordinate system no longer applies. Keep the disk
        // crop and still commit any independent marks in the same request.
        dirty&=~Framing;
        r.skippedCrop=true;
    }
    if(dirty&&(w.op==SyncOp::Edit||w.op==SyncOp::Migrate)){
        if(Input(p.path).version()!=p.file)throw Problem("原片已移动或被替换，未写入 XMP");
        for(auto suffix:rawExtensions){
            auto other=p.path;other.replace_extension(suffix);
            if(!samePath(other,p.path) && GetFileAttributesW(extendedPath(other).c_str())!=INVALID_FILE_ATTRIBUTES)
                throw Problem("存在同名的多种 RAW，无法确定 XMP 归属，未写入");
        }
        // Always patch the most recent packet. A pending local field wins
        // over the same field on disk. All other Lightroom values survive.
        auto content=patchMetadata(xml,w.local,dirty);
        auto recovery=(delta&dirty)?database_.parent_path()/L"backups"/L"xmp":fs::path{};
        saveAtomic(file,stamp,xml,content,recovery);++writes;
        stamp=fingerprint(file);
        if(xmlText(file)!=content)throw XmpChanged("XMP 正在被外部程序修改");
        disk=readMetadata(content);
    }
    if(!hit&&stamp!="-"){
        put.reset();
        put.bind(1,p.file.id);put.bind(2,stamp);put.bind(3,disk.pack());put.run();
    }
    return r;
}
}
