#pragma once
#include "core.hpp"
#include <sqlite3.h>
#include <condition_variable>
#include <deque>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace c2 {
class Db {
    sqlite3* handle_=nullptr;
public:
    explicit Db(const fs::path& file,bool readOnly=false);
    Db(const Db&)=delete;
    Db& operator=(const Db&)=delete;
    ~Db();
    void sql(const char* statement);
    void check(int code) const;
    sqlite3* handle() const {return handle_;}
};
class Statement {
    Db& db_;
    sqlite3_stmt* stmt_=nullptr;
public:
    Statement(Db& database,const char* sql);
    Statement(const Statement&)=delete;
    ~Statement();
    void bind(int i,const std::string& s);
    void bind(int i,const std::wstring& s);
    void bind(int i,int64_t number);
    void real(int i,double number);
    bool row();
    void run();
    void reset();
    int64_t number(int col) const;
    double decimal(int col) const;
    std::string string(int col) const;
    std::wstring text(int col) const;
};
class Transaction {
    Db& db_;
    bool done_=false;
public:
    explicit Transaction(Db& db) : db_(db) {db_.sql("BEGIN IMMEDIATE");}
    ~Transaction(){ if(!done_) sqlite3_exec(db_.handle(),"ROLLBACK",nullptr,nullptr,nullptr); }
    void commit(){db_.sql("COMMIT");done_=true;}
};

// The UI owns the current selection state. A single writer owns all disk changes.
class MarkStore {
    struct Change {
        std::string id;
        std::wstring path;
        Mark mark;
        uint64_t bytes=0, write=0;
        bool acknowledge=false;
    };
    fs::path dir_;
    Db db_;
    Db prefs_;
    std::unordered_set<std::string> quick_;
    std::unique_ptr<Db> migrationWriter_;
    std::unordered_map<std::string,Mark> legacy_;
    std::unordered_map<std::string,Mark> marks_;
    std::unordered_map<std::string,std::wstring> settings_;
    mutable std::mutex lock_;
    std::condition_variable wake_,drained_;
    bool done_=false, busy_=false;
    std::deque<Change> pending_;
    std::wstring problem_;
    std::function<void()> notify_;
    std::thread worker_;
    void loop();
    void load();
    void batch(std::span<const Change> changes);
public:
    explicit MarkStore(const fs::path& dir,std::function<void()> notify={});
    ~MarkStore();
    Mark get(const Photo& p) const;
    void set(const Photo& p,Mark m);
    bool flush(bool retry=false);
    bool saving() const;
    std::wstring problem() const;
    std::wstring setting(const std::string& key) const;
    bool inQuick(const Photo& p) const {return quick_.contains(p.cache);}
    void setQuick(const std::vector<std::string>& ids,bool add);
    void setting(std::string key,std::wstring value);
    fs::path backup();
    void prepareMigration();
    std::optional<Mark> legacy(const Photo&) const;
    void migrated(const std::string& id);
    size_t restore(const fs::path& path);
    size_t count() const {return marks_.size();}
};
} // namespace c2
