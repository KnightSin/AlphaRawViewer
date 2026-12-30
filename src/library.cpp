#include "stacks.hpp"
#include <map>

namespace c2 {
namespace {
using Items=std::vector<Item>;
using Prior=std::unordered_map<std::wstring,Item>;
using Roots=std::vector<fs::path>;
constexpr char schema[]=R"SQL(
PRAGMA journal_mode=WAL;
PRAGMA synchronous=NORMAL;
CREATE TABLE IF NOT EXISTS photos(
  path TEXT PRIMARY KEY, root TEXT, id TEXT, bytes INTEGER, written INTEGER, created INTEGER,
  stamp TEXT, subseconds TEXT, lens TEXT, style TEXT, white TEXT,
  orientation INTEGER,width INTEGER,height INTEGER,iso INTEGER,kind INTEGER,space INTEGER,
  exposure REAL,aperture REAL,focal REAL,ev REAL,has_ev INTEGER,
  fw INTEGER,fh INTEGER,fx INTEGER,fy INTEGER,bw INTEGER,bh INTEGER,af INTEGER,box INTEGER, pair TEXT,
  model TEXT, previewKind INTEGER, make TEXT, burstId INTEGER
) WITHOUT ROWID;
CREATE INDEX IF NOT EXISTS photosByRoot ON photos(root);
CREATE INDEX IF NOT EXISTS photosByDate ON photos(stamp);
CREATE TABLE IF NOT EXISTS burstInfo(id TEXT PRIMARY KEY, seq INTEGER, serial TEXT, modified INTEGER) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS volumes(root TEXT PRIMARY KEY,journal INTEGER,cursor INTEGER) WITHOUT ROWID;
)SQL";

class Index {
    Db db_;
public:
    explicit Index(const fs::path& file):db_(file) {
        db_.sql(schema);
        // Re-inspect only legacy Insta360 entries missing IFD0 exposure fields.
        // The existing -2 sentinel forces a refresh even on unchanged volumes.
        Statement revision(db_,"PRAGMA user_version");
        if(!revision.row())return;
        auto version=revision.number(0);
        revision.reset();
        if(version<2){
            Transaction tx(db_);
            if(version==0)db_.sql("UPDATE burstInfo SET seq=-2 WHERE id IN (SELECT id FROM photos "
                    "WHERE make COLLATE NOCASE IN ('Arashi Vision','Arashi Vision Inc.','Insta360') "
                    "AND (iso=0 OR has_ev=0 OR white=''));");
            // Re-read ReleaseMode only for Sony originals without a frame number.
            db_.sql("UPDATE burstInfo SET seq=-2 WHERE seq=-1 AND id IN "
                    "(SELECT id FROM photos WHERE make='SONY');PRAGMA user_version=2;");
            tx.commit();
        }
    }
    Journal load(const fs::path& root,Prior& entries,const Cancel& stop) {
        Statement st(db_,"SELECT p.*,coalesce(b.seq,-2),b.serial FROM photos p LEFT JOIN burstInfo b ON b.id=p.id AND b.modified=p.written WHERE root=?");
        bool legacy=false;
        st.bind(1,root.native());
        while(st.row()) {
            if((entries.size()&511)==0) checkpoint(stop);
            auto p=std::make_shared<Photo>();
            p->path=st.text(0);p->file.id=st.string(2);
            p->file.size=st.number(3);p->file.write=st.number(4);p->file.created=st.number(5);
            auto& m=p->meta;
            m.sequence=int(st.number(35));m.cameraSerial=st.text(36);
            if(m.sequence==-2)legacy=true;
            m.format=rawFormat(p->path.extension().native());
            m.make=st.text(33);m.burstId=int(st.number(34));m.model=st.text(31);m.raw=true;
            m.fullPreview=st.number(32)==1;m.rawPreviewOnly=st.number(32)==-1;
            m.when=st.text(6);m.subSecond=st.text(7);m.lens=st.text(8);m.style=st.text(9);m.whiteBalance=st.text(10);
            m.orientation=int(st.number(11));m.width=int(st.number(12));m.height=int(st.number(13));
            m.iso=int(st.number(14));m.rawType=int(st.number(15));m.colorSpace=int(st.number(16));
            m.exposure=st.decimal(17);m.aperture=st.decimal(18);m.focal=st.decimal(19);
            m.ev=st.decimal(20);m.hasEV=st.number(21)!=0;
            m.focus={int(st.number(22)),int(st.number(23)),int(st.number(24)),int(st.number(25)),
                int(st.number(26)),int(st.number(27)),int(st.number(28)),st.number(29)!=0};
            p->prepare();
            entries.emplace(p->path.native(),Item{p,st.text(30)});
        }
        if(legacy)return {};
        Statement cursor(db_,"SELECT journal,cursor FROM volumes WHERE root=?");
        cursor.bind(1,root.native());
        if(cursor.row()) return {uint64_t(cursor.number(0)),cursor.number(1)};
        return {};
    }
    void update(const fs::path& root,std::span<const Item> items,Prior& old,Journal cursor,const Cancel& cancel) {
        Transaction tx(db_);
        Statement put(db_,R"SQL(INSERT OR REPLACE INTO photos VALUES (
            ?,?,?,?,?,?, ?,?,?,?,?, ?,?,?,?,?,?, ?,?,?,?,?, ?,?,?,?,?,?,?,?,?, ?,?,?,?))SQL");
        Statement burst(db_,"INSERT OR REPLACE INTO burstInfo VALUES(?,?,?,?)");
        size_t index=0;
        for(auto& item:items) {
            if((index++&255)==0) checkpoint(cancel);
            auto& p=*item.photo;
            auto it=old.find(p.path.native());
            if(it!=old.end()) {
                bool same=it->second.photo==item.photo && it->second.companion==item.companion;
                old.erase(it);if(same) continue;
            }
            auto& m=p.meta;
            put.bind(1,p.path.native());put.bind(2,root.native());put.bind(3,p.file.id);
            put.bind(4,p.file.size);put.bind(5,p.file.write);put.bind(6,p.file.created);
            put.bind(7,m.when);put.bind(8,m.subSecond);put.bind(9,m.lens);
            put.bind(10,m.style);put.bind(11,m.whiteBalance);
            put.bind(12,m.orientation);put.bind(13,m.width);put.bind(14,m.height);
            put.bind(15,m.iso);put.bind(16,m.rawType);put.bind(17,m.colorSpace);
            put.real(18,m.exposure);put.real(19,m.aperture);put.real(20,m.focal);put.real(21,m.ev);
            put.bind(22,m.hasEV);
            auto& f=m.focus;
            put.bind(23,f.width);put.bind(24,f.height);put.bind(25,f.x);put.bind(26,f.y);
            put.bind(27,f.frameW);put.bind(28,f.frameH);put.bind(29,f.mode);put.bind(30,f.validFrame);
            put.bind(31,item.companion.native());put.bind(32,m.model);put.bind(33,m.rawPreviewOnly?-1:int(m.fullPreview));put.bind(34,m.make);put.bind(35,m.burstId);put.run();
            burst.bind(1,p.file.id);burst.bind(2,m.sequence);burst.bind(3,m.cameraSerial);burst.bind(4,p.file.write);burst.run();
        }
        Statement del(db_,"DELETE FROM photos WHERE path=? AND root=?");
        for(auto& [path,_]:old) {
            if((index++&255)==0) checkpoint(cancel);
            del.bind(1,path);del.bind(2,root.native());del.run();
        }
        Statement v(db_,"INSERT OR REPLACE INTO volumes VALUES(?,?,?)");
        v.bind(1,root.native());v.bind(2,int64_t(cursor.id));v.bind(3,cursor.next);
        v.run();tx.commit();
    }
};

fs::path peer(const fs::path& path) {
    fs::path out;
    for(auto suffix:{L".JPG",L".JPEG"}) {
        auto candidate=path;candidate.replace_extension(suffix);
        DWORD attrs=GetFileAttributesW(extendedPath(candidate).c_str());
        if(!skipAttributes(attrs) && !(attrs&FILE_ATTRIBUTE_DIRECTORY)) {
            if(!out.empty()) return {}; // Ambiguous pair, never silently select either.
            out=std::move(candidate);
        }
    }
    return out;
}
Roots rootsOf(const Browse& b) {
    if(b.source==Source::Library) return b.roots.empty()?localVolumes():b.roots;
    if(GetFileAttributesW(extendedPath(b.location).c_str())&FILE_ATTRIBUTE_DIRECTORY) return {b.location};
    return {b.location.parent_path()};
}
// Linked moves stay in the session, but a recursive scan may already
// cover their new directory. Compare whole path components, not prefixes.
bool coversFolder(const fs::path& root,fs::path folder,bool recursive){
    auto base=root.has_relative_path()&&!root.has_filename()?root.parent_path():root;
    for(;;){
        if(samePath(base,folder))return true;
        if(!recursive||!folder.has_relative_path())return false;
        folder=folder.parent_path();
    }
}
struct Resolve {
    Item item;
    bool failed=false,cached=false;
};
struct Watch {
    Handle dir,notify;
    fs::path root;
    OVERLAPPED state{};
    alignas(8) std::array<uint8_t,48*1024> buffer{};
    bool armed=false,tree=false;
    bool arm() {
        state={}; state.hEvent=notify.get();
        ResetEvent(state.hEvent);
        armed=ReadDirectoryChangesW(dir.get(),buffer.data(),DWORD(buffer.size()),tree,
            FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_DIR_NAME|FILE_NOTIFY_CHANGE_SIZE|FILE_NOTIFY_CHANGE_LAST_WRITE,
            nullptr,&state,nullptr)!=FALSE;
        return armed;
    }
    ~Watch(){
        if(armed) {
            CancelIoEx(dir.get(),&state);
            DWORD n=0;GetOverlappedResult(dir.get(),&state,&n,TRUE);
        }
    }
    bool relevant(bool library,const std::unordered_set<std::wstring>& directories,std::vector<fs::path>& changed) {
        DWORD count=0;
        bool ok=GetOverlappedResult(dir.get(),&state,&count,FALSE)!=FALSE;
        armed=false;
        if(!ok || !count) return true;
        DWORD off=0;
        for(;;) {
            if(off+offsetof(FILE_NOTIFY_INFORMATION,FileName)>count) return true;
            auto event=reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(buffer.data()+off);
            if(event->FileNameLength>count-off-offsetof(FILE_NOTIFY_INFORMATION,FileName))return true;
            std::wstring_view name(event->FileName,event->FileNameLength/2);
            auto pos=name.find_last_of(L'.');
            if(pos!=std::wstring_view::npos && name.size()-pos<=5) {
                auto ext=lower(std::wstring(name.substr(pos)));
                if(ext==L".xmp")changed.push_back(root/name);
                if(rawExtension(ext))return true;
                if(ext==L".jpg"||ext==L".jpeg"){
                    if(!library)return true;
                    for(auto suffix:rawExtensions){
                        auto raw=root/name;raw.replace_extension(suffix);
                        auto attr=GetFileAttributesW(extendedPath(raw).c_str());
                        if(!skipAttributes(attr) && !(attr&FILE_ATTRIBUTE_DIRECTORY))return true;
                    }
                }
            }
            if(tree && (event->Action==FILE_ACTION_RENAMED_OLD_NAME||event->Action==FILE_ACTION_REMOVED) &&
                directories.contains(lower((root/name).native())))return true;
            if(tree && (event->Action==FILE_ACTION_RENAMED_NEW_NAME||event->Action==FILE_ACTION_ADDED)) {
                auto attr=GetFileAttributesW(extendedPath(root/name).c_str());
                if(!skipAttributes(attr) && (attr&FILE_ATTRIBUTE_DIRECTORY))return true;
            }
            if(!event->NextEntryOffset) break;
            if(event->NextEntryOffset>count-off)return true;
            off+=event->NextEntryOffset;
        }
        return false;
    }
};
} // namespace

bool Filter::match(const Item& item,Mark m) const {
    if(stars>m.stars || (color&&color!=m.color) || (paired&&item.companion.empty())) return false;
    if(restrictsFlags() && !flagSelected(m.flag))return false;
    return query.empty() || item.photo->search.find(query)!=std::wstring::npos;
}

void scan(const Browse& b,uint64_t seq,const fs::path& data,const Cancel& cancel,const Publish& send) {
    const bool library=b.source==Source::Library;
    Source source=b.source;
    ScanInfo info;
    Items all;
    auto post=[&](Update type,Items items=Items{}){
        checkpoint(cancel);
        send({seq,type,std::move(items),info,source});
    };
    auto last=Clock::now();
    auto status=[&]{if(Clock::now()-last>180ms) {post(Update::Progress);last=Clock::now();}};
    bool seed=false;
    if(!library) {
        auto attrs=GetFileAttributesW(extendedPath(b.location).c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES) throw Problem(utf8(errorText(GetLastError())));
        if(!(attrs&FILE_ATTRIBUTE_DIRECTORY)) {
            auto p=inspect(b.location);
            source=p->meta.raw ? Source::Folder:Source::Jpeg;
            post(Update::First,{{p,p->meta.raw?peer(p->path):fs::path{}}});
            seed=true;
        }
    }
    std::unique_ptr<Index> index;
    if(library) {
        try {fs::create_directories(data);index=std::make_unique<Index>(data/catalogFile);}
        catch(const std::exception& e){info.warning=L"索引不可用 · "+wide(e.what());}
    }
    auto roots=rootsOf(b);
    std::map<fs::path,Prior> prior;
    std::map<fs::path,Journal> cursors;
    bool cached=false;
    if(index) {
        Items snapshot;
        for(auto& dir:roots) {
            checkpoint(cancel);
            try {
                auto& old=prior[dir];
                cursors[dir]=index->load(dir,old,cancel);
                for(auto& [_,item]:old) snapshot.push_back(item);
            } catch(const Cancelled&){throw;}
              catch(const std::exception& e){info.warning=wide(e.what());index.reset();break;}
        }
        if(!snapshot.empty()) {
            orderPhotos(snapshot);
            post(Update::Cache,std::move(snapshot));cached=true;
        }
    }
    struct Part {
        const fs::path* root;
        Prior* old;
        Journal cursor;
        Items items;
        ScanInfo snapshot;
    };
    std::vector<Part> parts;
    for(auto& root:roots) if(!root.empty()) parts.push_back({&root,&prior[root],cursors[root]});
    std::mutex publishLock,writeLock;
    auto combine=[&](Part& part,const ScanInfo& snapshot) {
        part.snapshot=snapshot;
        auto warning=info.warning;
        info={};info.warning=std::move(warning);info.current=part.root->native();
        for(auto& other:parts) {
            auto& p=other.snapshot;
            info.candidates+=p.candidates;info.reused+=p.reused;
            info.directories+=p.directories;info.files+=p.files;
            info.unreadable+=p.unreadable;info.rejected+=p.rejected;
            info.mft+=p.mft;info.journal+=p.journal;
            if(!p.warning.empty())info.warning=p.warning;
        }
    };
    std::atomic_bool abort=false;
    std::exception_ptr failure;
    auto cancelled=[&]{return abort.load(std::memory_order_relaxed)||stopped(cancel);};
    auto scanOne=[&](Part& part) {
        const auto& root=*part.root;
        auto& old=*part.old;
        auto& local=part.items;
        ScanInfo snapshot;
        auto pulseTime=Clock::now();
        auto emit=[&](Items more={}) {
            std::lock_guard guard(publishLock);
            combine(part,snapshot);
            if(!more.empty())post(Update::More,std::move(more));
            else status();
        };
        auto pulse=[&]{
            auto time=Clock::now();
            if(time-pulseTime>150ms){pulseTime=time;emit();}
        };
        std::vector<FileHit> hits;
        auto resolve=[&] {
            if(hits.empty()) return;
            std::vector<Resolve> results(hits.size());
            std::atomic_size_t pos=0;
            auto resolveOne=[&]{
                SetThreadErrorMode(SEM_FAILCRITICALERRORS,nullptr);
                if(library)SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                for(;;){
                    size_t i=pos.fetch_add(1);
                    if(i>=hits.size() || cancelled())return;
                    auto& hit=hits[i];auto& out=results[i];
                    try {
                        auto found=std::as_const(old).find(hit.path.native());
                        if(found!=old.end()&&!b.refresh && found->second.photo->meta.sequence!=-2) {
                            auto& file=found->second.photo->file;
                            if(file.size==hit.bytes && file.write==hit.write && file.created==hit.created) {
                                out.item.photo=found->second.photo;out.cached=true;
                            }
                        }
                        if(!out.item.photo)out.item.photo=inspect(hit.path,library);
                        if(out.item.photo->meta.raw)out.item.companion=hit.companion?std::move(*hit.companion):peer(hit.path);
                    }catch(const std::exception&){out.failed=true;}
                }
            };
            {
                std::vector<std::jthread> pool;
                size_t limit=std::min<size_t>(parts.size()>1?3:6,1+hits.size()/12);
                for(size_t i=1;i<limit;++i)pool.emplace_back(resolveOne);
                resolveOne();
            }
            checkpoint(cancelled);
            Items more;
            for(auto& out:results) {
                if(out.failed){++snapshot.rejected;continue;}
                if(out.cached)++snapshot.reused;
                if(!cached || !old.contains(out.item.photo->path.native()))more.push_back(out.item);
                local.emplace_back(std::move(out.item));
            }
            hits.clear();
            emit(std::move(more));
        };
        auto found=[&](FileHit&& h){
            ++snapshot.candidates;
            hits.emplace_back(std::move(h));
            if(hits.size()>=(!seed&&local.empty()?1u:local.size()<128?64u:512u))resolve();
        };
        VolumeScan fast;
        if(library)fast=fastVolume(root,b.refresh?Journal{}:part.cursor,cancelled,found,pulse);
        if(fast.unchanged) {
            for(auto& [_,item]:old)local.push_back(item);
            snapshot.candidates+=old.size();snapshot.reused+=old.size();++snapshot.journal;
        }else{
            if(!fast.mft)enumerateDirectory(root,b.recursive(),source==Source::Jpeg,cancelled,found,pulse,snapshot);
            else ++snapshot.mft;
            resolve();
            if(!library && !seed && local.empty() && source==Source::Folder && b.linked.empty()) {
                source=Source::Jpeg;
                enumerateDirectory(root,b.recursive(),true,cancelled,found,pulse,snapshot);
                resolve();
            }
            if(index && GetFileAttributesW(extendedPath(root).c_str())!=INVALID_FILE_ATTRIBUTES) {
                std::lock_guard write(writeLock);
                checkpoint(cancelled);
                try{index->update(root,local,old,fast.cursor,cancelled);}
                catch(const Cancelled&){throw;}
                catch(const std::exception& e){snapshot.warning=wide(e.what());}
            }
        }
        emit();
    };
    std::atomic_size_t nextPart=0;
    auto process=[&]{
        SetThreadErrorMode(SEM_FAILCRITICALERRORS,nullptr);
        if(library)SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        try{
            while(!cancelled()) {
                size_t indexPart=nextPart.fetch_add(1);
                if(indexPart>=parts.size())break;
                scanOne(parts[indexPart]);
            }
        }catch(...){
            std::lock_guard guard(publishLock);
            if(!failure)failure=std::current_exception();
            abort=true;
        }
    };
    {
        // A slow system volume must not block first results from an SD card.
        std::vector<std::jthread> workers;
        for(size_t i=1;i<std::min<size_t>(parts.size(),4);i++)workers.emplace_back(process);
        process();
    }
    if(failure)std::rethrow_exception(failure);
    size_t total=0;for(auto& part:parts)total+=part.items.size();
    all.reserve(total);
    for(auto& part:parts)
        std::move(part.items.begin(),part.items.end(),std::back_inserter(all));
    if(!library)for(auto& path:b.linked){
        checkpoint(cancel);
        if(isRaw(path)!=(source==Source::Folder)||coversFolder(roots.front(),path.parent_path(),b.recursive()))continue;
        try{all.push_back({inspect(path),isRaw(path)?peer(path):fs::path{}});}catch(const Problem&){++info.unreadable;}
    }
    checkpoint(cancel);
    orderPhotos(all);
    if(b.sampleBursts)prepareBurstHashes(all,cancel);
    post(Update::Complete,std::move(all));
}

Browser::Browser(fs::path data,Publish send)
    :data_(std::move(data)),send_(std::move(send)),signal_(CreateEventW(nullptr,FALSE,FALSE,nullptr)) {
    if(!signal_) throw Problem("无法创建索引任务");
    worker_=std::thread([this]{run();});
}
Browser::~Browser(){stop();if(worker_.joinable()) worker_.join();}
uint64_t Browser::open(Browse request) {
    std::lock_guard l(lock_);
    next_=std::move(request);
    auto n=++sequence_;SetEvent(signal_.get());return n;
}
void Browser::stop(){closing_=true;cancel();}
void Browser::cancel(){
    std::lock_guard l(lock_);next_.reset();++sequence_;SetEvent(signal_.get());
}
void Browser::run() {
    SetThreadErrorMode(SEM_FAILCRITICALERRORS,nullptr);
    while(!closing_) {
        WaitForSingleObject(signal_.get(),INFINITE);
        std::optional<Browse> b;
        uint64_t seq=0;
        {
            std::lock_guard l(lock_);b=std::exchange(next_,{});seq=sequence_;
        }
        if(!b || closing_)continue;
        auto cancel=[this,seq]{return closing_ || seq!=sequence_;};
        try {
            SetThreadPriority(GetCurrentThread(),b->source==Source::Library?THREAD_PRIORITY_BELOW_NORMAL:THREAD_PRIORITY_NORMAL);
            std::unordered_set<std::wstring> parents;
            scan(*b,seq,data_,cancel,[&](Message&& msg){
                if(msg.type==Update::Complete && b->recursive() && b->live){
                    for(auto& item:msg.items){
                        checkpoint(cancel);
                        auto dir=item.photo->path.parent_path();
                        while(!dir.empty() && dir!=dir.root_path() && parents.insert(lower(dir.native())).second)
                            dir=dir.parent_path();
                    }
                }
                send_(std::move(msg));
            });
            if(b->live && !cancel()) watch(*b,seq,parents);
        }catch(const Cancelled&){}
        catch(const std::exception& e) {
            ScanInfo info;info.warning=wide(e.what());
            if(!cancel()) send_({seq,Update::Failed,{},std::move(info),b->source});
        }
    }
}
void Browser::watch(const Browse& b,uint64_t seq,const std::unordered_set<std::wstring>& parents) {
    std::vector<std::unique_ptr<Watch>> watched;
    std::vector<HANDLE> events{signal_.get()};
    auto roots=rootsOf(b);
    const auto rootCount=roots.size();
    if(b.source!=Source::Library)for(auto& path:b.linked){
        auto dir=path.parent_path();
        if(!coversFolder(roots.front(),dir,b.recursive())&&std::find(roots.begin(),roots.end(),dir)==roots.end())
            roots.push_back(dir);
    }
    for(size_t i=0;i<roots.size();++i) {
        auto& root=roots[i];
        if(events.size()>=MAXIMUM_WAIT_OBJECTS || closing_||seq!=sequence_) break;
        auto w=std::make_unique<Watch>();
        w->root=root;w->tree=b.recursive()&&i<rootCount;
        w->dir.reset(CreateFileW(extendedPath(root).c_str(),FILE_LIST_DIRECTORY,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OVERLAPPED,nullptr));
        if(!w->dir) continue;
        w->notify.reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));
        if(w->notify && w->arm()) {
            events.push_back(w->notify.get());watched.emplace_back(std::move(w));
        }
    }
    while(!closing_ && seq==sequence_) {
        auto rc=WaitForMultipleObjects(DWORD(events.size()),events.data(),FALSE,INFINITE);
        if(rc==WAIT_OBJECT_0) {
            // The auto-reset signal belongs to the next browse request.
            SetEvent(signal_.get());return;
        }
        if(rc>=events.size()) return;
        auto& w=*watched[rc-WAIT_OBJECT_0-1];
        std::vector<fs::path> changed;
        if(w.relevant(b.source==Source::Library,parents,changed) || !w.arm()) {
            send_({seq,Update::Changed,{},{},b.source});return;
        }
        for(auto& file:changed)send_({seq,Update::Sidecar,{},{},b.source,std::move(file)});
    }
}
} // namespace c2
