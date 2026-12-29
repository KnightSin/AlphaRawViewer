#include "db.hpp"

namespace c2 {
Db::Db(const fs::path& path,bool ro) {
    auto name=utf8(path.native());
    int flags=ro ? SQLITE_OPEN_READONLY : (SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE);
    auto rc=sqlite3_open_v2(name.c_str(),&handle_,flags|SQLITE_OPEN_FULLMUTEX,nullptr);
    if(rc!=SQLITE_OK) {
        std::string msg=sqlite3_errmsg(handle_);sqlite3_close(handle_);handle_=nullptr;
        throw Problem("无法打开本地数据库 · "+msg);
    }
    sqlite3_busy_timeout(handle_,1800);
    sqlite3_db_config(handle_,SQLITE_DBCONFIG_TRUSTED_SCHEMA,0,nullptr);
    sqlite3_db_config(handle_,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr);
}
Db::~Db(){sqlite3_close_v2(handle_);}
void Db::check(int code) const {
    if(code!=SQLITE_OK) throw Problem(std::string("本地数据库 · ")+sqlite3_errmsg(handle_));
}
void Db::sql(const char* query){check(sqlite3_exec(handle_,query,nullptr,nullptr,nullptr));}
Statement::Statement(Db& db,const char* s):db_(db){db_.check(sqlite3_prepare_v2(db.handle(),s,-1,&stmt_,nullptr));}
Statement::~Statement(){sqlite3_finalize(stmt_);}
void Statement::bind(int i,const std::string& s){db_.check(sqlite3_bind_text(stmt_,i,s.data(),int(s.size()),SQLITE_TRANSIENT));}
void Statement::bind(int i,const std::wstring& s){bind(i,utf8(s));}
void Statement::bind(int i,int64_t n){db_.check(sqlite3_bind_int64(stmt_,i,n));}
void Statement::real(int i,double n){db_.check(sqlite3_bind_double(stmt_,i,n));}
bool Statement::row(){
    int rc=sqlite3_step(stmt_);
    if(rc==SQLITE_ROW) return true;
    if(rc!=SQLITE_DONE) db_.check(rc);
    return false;
}
void Statement::run(){if(row()) throw Problem("意外的数据库返回值");reset();}
void Statement::reset(){db_.check(sqlite3_reset(stmt_));sqlite3_clear_bindings(stmt_);}
int64_t Statement::number(int i) const {return sqlite3_column_int64(stmt_,i);}
double Statement::decimal(int i) const {return sqlite3_column_double(stmt_,i);}
std::string Statement::string(int i) const {
    auto s=reinterpret_cast<const char*>(sqlite3_column_text(stmt_,i));
    return s ? std::string(s,sqlite3_column_bytes(stmt_,i)) : std::string{};
}
std::wstring Statement::text(int i) const {return wide(string(i));}

namespace {
fs::path marksPath(const fs::path& dir) {fs::create_directories(dir);return dir/L"marks.sqlite3";}
constexpr char schema[]=R"SQL(
PRAGMA journal_mode=WAL;
PRAGMA synchronous=NORMAL;
CREATE TABLE IF NOT EXISTS marks(
 id TEXT PRIMARY KEY, path TEXT NOT NULL, bytes INTEGER NOT NULL, modified INTEGER NOT NULL,
 stars INTEGER NOT NULL CHECK(stars BETWEEN 0 AND 5),
 color INTEGER NOT NULL CHECK(color BETWEEN 0 AND 5),
 flag INTEGER NOT NULL CHECK(flag BETWEEN -1 AND 1),
 changed INTEGER NOT NULL DEFAULT(unixepoch())
) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS settings(name TEXT PRIMARY KEY, value TEXT NOT NULL) WITHOUT ROWID;
PRAGMA application_id=1127371341;
)SQL";
}
MarkStore::MarkStore(const fs::path& dir,std::function<void()> notify)
    :dir_(dir),db_(marksPath(dir)),prefs_(dir/L"preferences.sqlite3"),notify_(std::move(notify)) {
    db_.sql(schema);
    prefs_.sql("PRAGMA journal_mode=WAL;PRAGMA synchronous=FULL;"
        "CREATE TABLE IF NOT EXISTS settings(name TEXT PRIMARY KEY,value TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS migration(id TEXT PRIMARY KEY,stars INTEGER,color INTEGER,flag INTEGER);"
        "CREATE TABLE IF NOT EXISTS quick(id TEXT PRIMARY KEY) WITHOUT ROWID;");
    Statement quick(prefs_,"SELECT id FROM quick");
    while(quick.row())quick_.insert(quick.string(0));
    Statement prior(db_,"SELECT name,value FROM settings");
    while(prior.row()){
        Statement put(prefs_,"INSERT OR IGNORE INTO settings VALUES(?,?)");
        put.bind(1,prior.string(0));put.bind(2,prior.string(1));put.run();
    }
    load();
    worker_=std::thread([this]{loop();});
}
void MarkStore::setQuick(const std::vector<std::string>& ids,bool add){
    Transaction tx(prefs_);
    Statement change(prefs_,add?"INSERT OR IGNORE INTO quick VALUES(?)":"DELETE FROM quick WHERE id=?");
    for(const auto& id:ids){
        change.bind(1,id);change.run();change.reset();
    }
    tx.commit();
    for(const auto& id:ids){
        if(add)quick_.insert(id);else quick_.erase(id);
    }
}
MarkStore::~MarkStore(){
    flush();
    {
        std::lock_guard l(lock_);done_=true;
    }
    wake_.notify_one();
    worker_.join();
}
void MarkStore::load(){
    marks_.clear();
    Statement rows(db_,"SELECT id,stars,color,flag FROM marks");
    while(rows.row()) marks_.emplace(rows.string(0), Mark{int(rows.number(1)),int(rows.number(2)),int(rows.number(3))});
    Statement st(prefs_,"SELECT name,value FROM settings");
    while(st.row()) settings_[st.string(0)]=st.text(1);
}
void MarkStore::prepareMigration(){
    auto version=[&]{Statement q(db_,"PRAGMA user_version");q.row();return q.number(0);}();
    if(version<2){
        if(!marks_.empty()){
            auto copy=backup();
            Db check(copy,true);
            Statement count(check,"SELECT count(*) FROM marks");
            if(!count.row()||count.number(0)!=int64_t(marks_.size()))throw Problem("旧版标记备份核对失败");
            Transaction tx(prefs_);
            Statement put(prefs_,"INSERT OR IGNORE INTO migration VALUES(?,?,?,?)");
            for(auto& [id,m]:marks_){
                put.bind(1,id);put.bind(2,m.stars);put.bind(3,m.color);put.bind(4,m.flag);put.run();
            }
            tx.commit();
        }
        db_.sql("PRAGMA user_version=2");
    }
    Statement q(prefs_,"SELECT id,stars,color,flag FROM migration");
    while(q.row())legacy_[q.string(0)]={int(q.number(1)),int(q.number(2)),int(q.number(3))};
}
std::optional<Mark> MarkStore::legacy(const Photo& p) const {
    if(legacy_.empty())return {};
    auto it=legacy_.find(p.file.id);
    if(it==legacy_.end())return {};
    return it->second;
}
void MarkStore::migrated(const std::string& id){
    if(!legacy_.contains(id))return;
    // A matched legacy row can be discarded. Queue the deletion on the cache
    // writer too, so opening an already synchronized library incurs no UI fsync.
    {std::lock_guard l(lock_);pending_.push_back({id,{},{},0,0,true});}
    legacy_.erase(id);wake_.notify_one();
}
Mark MarkStore::get(const Photo& p) const {
    if(!p.meta.raw) return {};
    auto it=marks_.find(p.file.id);
    return it==marks_.end()? Mark{}:it->second;
}
void MarkStore::set(const Photo& p,Mark m){
    if(!p.meta.raw || !m.valid() || p.file.id.empty()) throw Problem("仅可标记有效的 RAW");
    if(m==Mark{}) marks_.erase(p.file.id); else marks_[p.file.id]=m;
    {
        std::lock_guard l(lock_);
        pending_.push_back({p.file.id,p.path.native(),m,p.file.size,p.file.write});
    }
    wake_.notify_one();
}
void MarkStore::batch(std::span<const Change> changes) {
    Transaction tx(db_);
    Statement up(db_,"INSERT INTO marks(id,path,bytes,modified,stars,color,flag) VALUES(?,?,?,?,?,?,?)"
        " ON CONFLICT(id) DO UPDATE SET path=excluded.path,bytes=excluded.bytes,modified=excluded.modified,"
        "stars=excluded.stars,color=excluded.color,flag=excluded.flag,changed=unixepoch()");
    Statement del(db_,"DELETE FROM marks WHERE id=?");
    std::optional<Transaction> confirmed;
    std::unique_ptr<Statement> remove;
    for(const auto& c:changes) {
        if(c.acknowledge){
            if(!migrationWriter_)migrationWriter_=std::make_unique<Db>(dir_/L"preferences.sqlite3");
            if(!confirmed){
                confirmed.emplace(*migrationWriter_);
                remove=std::make_unique<Statement>(*migrationWriter_,"DELETE FROM migration WHERE id=?");
            }
            remove->bind(1,c.id);remove->run();continue;
        }
        if(c.mark==Mark{}) {del.bind(1,c.id);del.run();continue;}
        up.bind(1,c.id);up.bind(2,c.path);up.bind(3,c.bytes);up.bind(4,c.write);
        up.bind(5,c.mark.stars);up.bind(6,c.mark.color);up.bind(7,c.mark.flag);up.run();
    }
    tx.commit();
    if(confirmed)confirmed->commit();
}
void MarkStore::loop() {
    std::unique_lock l(lock_);
    while(true) {
        wake_.wait(l,[&]{return done_||(!pending_.empty() && problem_.empty());});
        if(done_) break;
        busy_=true;
        size_t count=std::min<size_t>(512,pending_.size());
        std::vector<Change> jobs(pending_.begin(),pending_.begin()+count);
        l.unlock();
        std::wstring failure;
        try { batch(jobs); } catch(const std::exception& e) {failure=wide(e.what());}
        l.lock();
        problem_=std::move(failure);
        if(problem_.empty()) pending_.erase(pending_.begin(),pending_.begin()+count);
        busy_=false;
        drained_.notify_all();
        l.unlock(); if(notify_) notify_(); l.lock();
    }
}
bool MarkStore::flush(bool retry) {
    std::unique_lock l(lock_);
    if(retry) {problem_.clear();wake_.notify_one();}
    drained_.wait(l,[&]{return (!busy_&&pending_.empty())||!problem_.empty();});
    return problem_.empty();
}
bool MarkStore::saving() const {std::lock_guard l(lock_);return busy_||!pending_.empty();}
std::wstring MarkStore::problem() const {std::lock_guard l(lock_);return problem_;}
std::wstring MarkStore::setting(const std::string& name) const {
    auto it=settings_.find(name);return it==settings_.end()?L"":it->second;
}
void MarkStore::setting(std::string name,std::wstring val) {
    if(setting(name)==val) return;
    Statement s(prefs_,"INSERT OR REPLACE INTO settings(name,value) VALUES(?,?)");
    s.bind(1,name);s.bind(2,val);s.run();
    settings_[name]=std::move(val);
}
fs::path MarkStore::backup() {
    if(!flush()) throw Problem(utf8(problem()));
    auto dir=dir_/L"backups";fs::create_directories(dir);
    SYSTEMTIME now;GetLocalTime(&now);
    auto path=dir/std::format(L"marks-{:04}{:02}{:02}-{:02}{:02}{:02}-{:03}-{}.sqlite3",
        now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,GetCurrentProcessId());
    for(size_t suffix=1;fs::exists(path);++suffix)
        path=dir/std::format(L"marks-{}-{}-{}.sqlite3",GetTickCount64(),GetCurrentProcessId(),suffix);
    Db dest(path);
    auto copy=sqlite3_backup_init(dest.handle(),"main",db_.handle(),"main");
    if(!copy) throw Problem("无法初始化标记备份");
    int rc=sqlite3_backup_step(copy,-1);
    int last=sqlite3_backup_finish(copy);
    if(rc!=SQLITE_DONE) throw Problem("标记备份未完成");
    dest.check(last);
    return path;
}
size_t MarkStore::restore(const fs::path& path) {
    if(lower(path.extension().native())!=L".sqlite3" || !fs::is_regular_file(path) ||
        fs::equivalent(dir_/L"marks.sqlite3",path)) throw Problem("请选择其他 AlphaRawViewer 标记备份");
    Db src(path,true);
    src.sql("PRAGMA query_only=ON");
    Statement id(src,"PRAGMA application_id");
    if(!id.row()||id.number(0)!=1127371341) throw Problem("不是 AlphaRawViewer 标记备份");
    Statement rows(src,"SELECT id,path,bytes,modified,stars,color,flag FROM marks");
    std::vector<Change> jobs;
    while(rows.row()) {
        Change c{rows.string(0),rows.text(1),{int(rows.number(4)),int(rows.number(5)),int(rows.number(6))},
            uint64_t(rows.number(2)),uint64_t(rows.number(3))};
        if(c.id.empty() || c.id.size()>140000 || c.path.size()>32768 || !c.mark.valid()) throw Problem("备份数据无效");
        jobs.push_back(std::move(c));
    }
    if(!jobs.empty()) {
        backup(); // Recoverable merge: preserve all photos missing from the imported database.
        batch(jobs);
        Transaction tx(prefs_);
        Statement put(prefs_,"INSERT OR REPLACE INTO migration VALUES(?,?,?,?)");
        for(auto& j:jobs){
            put.bind(1,j.id);put.bind(2,j.mark.stars);put.bind(3,j.mark.color);put.bind(4,j.mark.flag);put.run();
            legacy_[j.id]=j.mark;
        }
        tx.commit();
        load();
    }
    return jobs.size();
}
} // namespace c2
