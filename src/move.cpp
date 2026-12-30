#include "move.hpp"
namespace c2 {
namespace {
class Guard {
    Handle gate_;
public:
    Guard():gate_(CreateMutexW(nullptr,FALSE,L"Local\\AlphaRawViewer.PhotoMove")){
        DWORD rc=WaitForSingleObject(gate_.get(),0);
        if(rc!=WAIT_OBJECT_0 && rc!=WAIT_ABANDONED)throw Problem("另一个窗口正在整理文件，请稍后重试");
    }
    ~Guard(){ReleaseMutex(gate_.get());}
};
constexpr char schema[]=R"(PRAGMA synchronous=FULL;
CREATE TABLE IF NOT EXISTS pending(src TEXT PRIMARY KEY,dst TEXT,id TEXT,size INTEGER,modified INTEGER,created INTEGER,created_dir INTEGER);
CREATE TABLE IF NOT EXISTS move_dirs(src TEXT,dst TEXT,src_id TEXT,dst_id TEXT);)";
void clearJournal(Db& db){
    Transaction tx(db);
    db.sql("DELETE FROM pending;DELETE FROM move_dirs;");
    tx.commit();
}
void error(const fs::path& file,std::wstring_view action){
    auto msg=errorText(GetLastError());
    throw Problem(utf8(std::wstring(action)+L" · "+file.filename().native()+L" · "+msg));
}
bool present(const fs::path& file){
    if(GetFileAttributesW(extendedPath(file).c_str())!=INVALID_FILE_ATTRIBUTES)return true;
    auto rc=GetLastError();
    if(rc==ERROR_FILE_NOT_FOUND||rc==ERROR_PATH_NOT_FOUND)return false;
    error(file,L"无法检查路径");return true;
}
Handle directory(const fs::path& dir,DWORD access){
    auto path=extendedPath(dir);
    Handle h(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES|access,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
        OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!h)error(dir,L"目录权限不足或正在使用");
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(h.get(),&info)||!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||
        skipAttributes(info.dwFileAttributes))throw Problem("目录无效、脱机或为重解析点");
    return h;
}
// Keep the selected directory pinned during the rename. Revalidate its
// identity on commit, undo, redo and recovery, even if its path still exists.
std::string directoryKey(HANDLE h){
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(h,&info))throw Problem("无法核对文件夹标识");
    return std::format("{:08x}.{:08x}{:08x}.{:016x}",info.dwVolumeSerialNumber,
        info.nFileIndexHigh,info.nFileIndexLow,ticks(info.ftCreationTime));
}
void checkDirectories(const std::string& from,const std::string& to){
    if(from==to)throw Problem("目标与原文件夹相同，请选择其他文件夹");
    if(from.substr(0,8)!=to.substr(0,8))throw Problem("不支持跨卷移动，请选择与原片同一磁盘卷的文件夹");
}
FileVersion heldVersion(HANDLE h,const fs::path& file){
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(h,&info))error(file,L"无法核对文件标识");
    if(skipAttributes(info.dwFileAttributes)||
        info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_READONLY)||
        info.nNumberOfLinks!=1)
        throw Problem("文件只读、脱机或为链接 · "+utf8(file.filename().native()));
    auto v=fileVersion(info,file);
    if(v.id.starts_with("p:"))throw Problem("存储设备未提供文件标识 · "+utf8(file.filename().native()));
    return v;
}
Handle reserve(const fs::path& file,const FileVersion& expected){
    Handle h(CreateFileW(extendedPath(file).c_str(),DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!h)error(file,L"文件被占用或没有移动权限");
    if(heldVersion(h.get(),file)!=expected)
        throw Problem("锁定前文件发生变化，请重新预览 · "+utf8(file.filename().native()));
    return h;
}
// Only the same handle, held without write/delete sharing across the rename,
// can attest to an ID change. A different ID at the source is never accepted.
void recordRename(Db& db,HANDLE h,const fs::path& source,const fs::path& path,FileVersion& known){
    auto now=heldVersion(h,path);
    if(now==known)return;
    if(now.size!=known.size||now.created!=known.created||now.write!=known.write||
       now.id.substr(0,8)!=known.id.substr(0,8))
        throw Problem("移动期间文件属性发生变化 · "+utf8(path.filename().native()));
    Statement update(db,"UPDATE pending SET id=? WHERE src=?");
    update.bind(1,now.id);update.bind(2,source.native());update.run();
    known=std::move(now);
}
bool relocate(HANDLE h,const fs::path& target){
    auto dest=extendedPath(target);
    DWORD length=DWORD(dest.size()*sizeof(wchar_t));
    Bytes buffer(sizeof(FILE_RENAME_INFO)+length);
    auto info=reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    info->ReplaceIfExists=FALSE;
    info->FileNameLength=length;
    memcpy(info->FileName,dest.data(),length);
    return SetFileInformationByHandle(h,FileRenameInfo,info,DWORD(buffer.size()))!=FALSE;
}
bool associated(const fs::path& name,const std::unordered_set<std::wstring>& stems){
    auto stem=name.stem();auto ext=lower(name.extension().native());
    if(rawExtension(ext) || ext==L".jpg" || ext==L".jpeg")return stems.contains(lower(stem.native()));
    static const std::unordered_set<std::wstring> related{
        L".xmp",L".acr",L".dop",L".pp3",L".cos",L".on1",L".xml",L".thm",L".wav",L".aae"};
    if(!related.contains(ext))return false;
    if(isRaw(stem)||isJpeg(stem))stem=stem.stem();
    return stems.contains(lower(stem.native()));
}
bool sameOriginal(const FileVersion& a,const FileVersion& b){
    return a.id==b.id && a.created==b.created && a.size==b.size && !a.id.starts_with("p:");
}
// A timestamp touch (sync software, camera cards) should not force an F5.
// Re-inspect only affected originals. Keep all other version checks strict.
void verifyOriginal(const fs::path& path,const Photo& p,const FileVersion& disk){
    if(disk==p.file)return;
    if(!sameOriginal(p.file,disk))throw Problem("原片身份或大小已变化，请刷新 · "+utf8(path.filename().native()));
    auto fresh=inspect(path,p.meta.raw&&p.meta.previews.empty());
    if(fresh->file!=disk||fresh->meta!=p.meta)
        throw Problem("原片拍摄信息或文件版本已变化，请刷新 · "+utf8(path.filename().native()));
}
std::vector<MoveFileEntry> inventory(const fs::path& dir,const std::vector<Item>& items,bool requireComplete=true){
    std::unordered_set<std::wstring> stems;
    for(auto& item:items)stems.insert(lower(item.photo->path.stem().native()));
    std::vector<MoveFileEntry> entries;
    std::unordered_set<std::wstring> rawStems;
    std::error_code ec;
    for(fs::directory_iterator it(fs::path(extendedPath(dir)),ec);!ec && it!=fs::directory_iterator{};it.increment(ec)){
        auto name=it->path().filename();
        if(!associated(name,stems))continue;
        if(isRaw(name) && !rawStems.insert(lower(name.stem().native())).second)
            throw Problem("存在同名的多种 RAW，无法确定关联文件 · "+utf8(name.native()));
        auto path=dir/name;
        auto attrs=GetFileAttributesW(extendedPath(path).c_str());
        if(skipAttributes(attrs)||attrs&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))
            throw Problem("关联文件不可访问或为链接 · "+utf8(name.native()));
        entries.push_back({name,Input(path).version()});
    }
    if(ec)throw Problem("无法列出关联文件，请检查目录权限");
    std::sort(entries.begin(),entries.end(),[](auto& a,auto& b){return a.name<b.name;});
    if(!requireComplete)return entries;
    // A file may vanish or be replaced between the first read and enumeration.
    // No preview or replay can accept a partial group.
    std::unordered_map<std::wstring,const FileVersion*> versions;
    for(auto& f:entries)if(!versions.emplace(lower(f.name.native()),&f.version).second)
        throw Problem("存在仅大小写不同的同名文件，已停止移动");
    for(auto& item:items){
        auto name=item.photo->path.filename().native();
        auto it=versions.find(lower(name));
        if(it==versions.end())throw Problem("原片已移走，请刷新 · "+utf8(name));
        verifyOriginal(dir/name,*item.photo,*it->second);
        if(!item.companion.empty()&&!versions.contains(lower(item.companion.filename().native())))
            throw Problem("配对 JPEG 已变化，请刷新");
    }
    return entries;
}
std::wstring defaultName(const std::vector<Item>& items){
    auto& p=*items.front().photo;
    auto t=p.meta.when;
    std::erase_if(t,[](auto c){return c<L'0'||c>L'9';});
    if(t.size()<14){
        ULARGE_INTEGER ft{};ft.QuadPart=p.file.write;
        FILETIME time{ft.LowPart,ft.HighPart},local{};SYSTEMTIME st{};
        FileTimeToLocalFileTime(&time,&local);FileTimeToSystemTime(&local,&st);
        t=std::format(L"{:04}{:02}{:02}{:02}{:02}{:02}",st.wYear,st.wMonth,st.wDay,st.wHour,st.wMinute,st.wSecond);
    }
    if(items.size()==1)return t.substr(0,8)+L"_"+p.path.stem().native().substr(0,100);
    auto first=fileNumber(p.path),last=first;
    for(auto& item:items){
        auto n=fileNumber(item.photo->path);
        if(first.number<0||n.number<0||lower(first.prefix)!=lower(n.prefix)){
            return t.substr(0,8)+L"_"+t.substr(8,6)+L"_"+p.path.stem().native().substr(0,60)+L"-"+items.back().photo->path.stem().native().substr(0,60);
        }
        if(n.number<first.number)first=n;
        if(n.number>last.number)last=n;
    }
    return t.substr(0,8)+L"_"+t.substr(8,6)+L"_"+first.prefix+first.digits+L"-"+last.digits;
}
}
bool validFolder(std::wstring_view name){
    if(name.empty()||name.size()>200||name.back()==L'.'||name.back()==L' '||name.front()==L' '||
       name.find_first_of(L"<>:\"/\\|?*")!=name.npos)return false;
    for(auto c:name)if(c<32)return false;
    auto base=lower(std::wstring(name.substr(0,name.find(L'.'))));
    while(!base.empty()&&base.back()==L' ')base.pop_back();
    if(base==L"con"||base==L"prn"||base==L"aux"||base==L"nul"||base==L"conin$"||base==L"conout$")return false;
    return !(base.size()==4 && (base.starts_with(L"com")||base.starts_with(L"lpt")) &&
        std::wstring_view(L"0123456789¹²³").find(base[3])!=name.npos);
}
MovePlan planMove(std::vector<Item> items){
    if(items.empty())throw Problem("请选择要移动的照片");
    orderPhotos(items);
    MovePlan plan;
    plan.parent=items.front().photo->path.parent_path();
    bool raw=items.front().photo->meta.raw;
    std::unordered_set<std::wstring> originals;
    auto hold=directory(plan.parent,FILE_LIST_DIRECTORY);
    for(auto& i:items){
        if(!samePath(i.photo->path.parent_path(),plan.parent))throw Problem("所选照片来自不同目录，请按目录分别移动");
        if(i.photo->meta.raw!=raw || !originals.insert(lower(i.photo->path.filename().native())).second)
            throw Problem("所选原片类型不一致或重复，请刷新");
        if(!i.companion.empty()&&!present(i.companion))throw Problem("配对 JPEG 已移动，请刷新");
    }
    plan.files=inventory(plan.parent,items);
    // A same-stem JPEG is a candidate only. Use the browser's unique pairing
    // and EXIF checks before showing it as part of the move. The commit must
    // then match exactly these file versions.
    std::unordered_map<std::wstring,const Photo*> companions;
    for(auto& item:items)if(!item.companion.empty())
        companions.emplace(lower(item.companion.filename().native()),item.photo.get());
    for(auto& file:plan.files){
        plan.bytes+=file.version.size;
        if(!raw) {
            if(isRaw(file.name))throw Problem("同名 RAW 存在，请从 RAW 视图移动配对照片");
            if(isJpeg(file.name)&&!originals.contains(lower(file.name.native())))
                throw Problem("存在未选中的同名 JPEG，请检查选择范围");
            continue;
        }
        if(!isJpeg(file.name))continue;
        auto match=companions.find(lower(file.name.native()));
        if(match==companions.end())
            throw Problem("同名 JPEG 配对不明确，请检查文件后刷新 · "+utf8(file.name.native()));
        auto jpeg=inspect(plan.parent/file.name);
        if(jpeg->file!=file.version || !matchesPair(*match->second,*jpeg))
            throw Problem("同名 JPEG 已变化或与原片拍摄信息不符 · "+utf8(file.name.native()));
    }
    plan.folder=defaultName(items);plan.photos=std::move(items);
    return plan;
}
void MovePlan::useExisting(const fs::path& destination){
    if(destination.empty()||!destination.is_absolute())throw Problem("请选择已有文件夹");
    auto path=absolutePath(destination);
    if(path!=path.root_path()&&path.filename().empty())path=path.parent_path();
    auto src=directory(parent,FILE_LIST_DIRECTORY),dst=directory(path,FILE_ADD_FILE|FILE_LIST_DIRECTORY);
    auto origin=directoryKey(src.get()),key=directoryKey(dst.get());
    checkDirectories(origin,key);
    auto conflicts=inventory(path,photos,false);
    if(!conflicts.empty())throw Problem("目标中已有同名照片或关联文件 · "+utf8(conflicts.front().name.native()));
    existing=std::move(path);parentId=std::move(origin);existingId=std::move(key);
}
void Moves::execute(MovePlan& plan,bool reverse,bool history,const std::function<void(size_t)>& progress){
    const bool existing=!plan.existing.empty(),create=!reverse&&!existing;
    if((!existing&&!validFolder(plan.folder))||plan.photos.empty() || !plan.parent.is_absolute())
        throw Problem("请输入有效的子文件夹名称");
    if(existing&&(!plan.existing.is_absolute()||plan.existingId.empty()))throw Problem("请重新选择目标文件夹");
    Guard gate;
    Db db(db_);db.sql(schema);
    {Statement q(db,"SELECT 1 FROM pending LIMIT 1");if(q.row())throw Problem("存在未恢复的移动记录，请先重试恢复");}
    auto from=reverse?plan.target():plan.parent,to=reverse?plan.parent:plan.target();
    auto src=directory(from,FILE_LIST_DIRECTORY|(create?FILE_ADD_SUBDIRECTORY:0));
    Handle dst;
    std::string srcId,dstId;
    if(create){
        if(present(to))throw Problem("目标目录已存在，请换一个名称");
    }else dst=directory(to,FILE_ADD_FILE|FILE_LIST_DIRECTORY);
    if(existing){
        srcId=directoryKey(src.get());dstId=directoryKey(dst.get());
        checkDirectories(srcId,dstId);
        if((reverse?srcId:dstId)!=plan.existingId||(reverse?dstId:srcId)!=plan.parentId)
            throw Problem("原文件夹或目标文件夹已改变，请重新选择");
    }
    auto photos=plan.photos;
    auto current=inventory(from,photos);
    // Adobe and our own rating writer replace XMP atomically. On replay only
    // sidecars can have changed identity. Never accept a substituted photograph.
    if(current!=plan.files){
        std::unordered_set<std::wstring> originals;
        for(auto& item:photos)originals.insert(lower(item.photo->path.filename().native()));
        std::unordered_map<std::wstring,const MoveFileEntry*> remaining;
        remaining.reserve(current.size());
        for(auto& f:current)remaining.emplace(f.name.native(),&f);
        for(auto& f:plan.files){
            auto match=remaining.find(f.name.native());
            if(match==remaining.end())throw Problem("文件已移走，请重新预览 · "+utf8(f.name.native()));
            const auto& actual=*match->second;
            if(actual!=f && !(history&&lower(f.name.extension().native())==L".xmp") &&
               !(originals.contains(lower(f.name.native()))&&sameOriginal(f.version,actual.version)))
                throw Problem("文件清单或容量已变化，请重新预览 · "+utf8(f.name.native()));
            remaining.erase(match);
        }
        for(auto& [_,f]:remaining)if(!history||lower(f->name.extension().native())!=L".xmp")
            throw Problem("出现新的关联文件，请重新预览");
    }
    if(!create && !inventory(to,plan.photos,false).empty())
        throw Problem(reverse?"原目录已有同名文件或关联文件，无法撤销":"目标中已有同名照片或关联文件，请重新选择");
    std::vector<Handle> files;
    for(auto& f:current){
        if(present(to/f.name))throw Problem("目标已存在同名文件");
        files.push_back(reserve(from/f.name,f.version));
    }
    {
        Transaction tx(db);
        if(existing){
            Statement dirs(db,"INSERT INTO move_dirs VALUES(?,?,?,?)");
            dirs.bind(1,from.native());dirs.bind(2,to.native());dirs.bind(3,srcId);dirs.bind(4,dstId);dirs.run();
        }
        Statement insert(db,"INSERT INTO pending VALUES(?,?,?,?,?,?,?)");
        for(auto& f:current){
            insert.bind(1,(from/f.name).native());insert.bind(2,(to/f.name).native());insert.bind(3,f.version.id);
            insert.bind(4,f.version.size);insert.bind(5,f.version.write);insert.bind(6,f.version.created);
            insert.bind(7,create);insert.run();
        }
        tx.commit();
    }
    size_t done=0;
    bool created=false;
    try{
        if(create){
            if(!CreateDirectoryW(extendedPath(to).c_str(),nullptr))error(to,L"无法新建目录");
            created=true;dst=directory(to,FILE_ADD_FILE|FILE_LIST_DIRECTORY);
        }
        while(done<files.size()){
            auto& name=current[done].name;
            if(!relocate(files[done].get(),to/name))error(name,L"移动失败");
            ++done;
            recordRename(db,files[done-1].get(),from/name,to/name,current[done-1].version);
            if(progress)progress(done);
        }
        // Check every destination path against its still-reserved handle,
        // including JPEG and sidecars. Never compare it to a stale source ID.
        if(inventory(to,photos,false)!=current || !inventory(from,photos,false).empty())
            throw Problem("移动期间关联文件发生变化");
        std::unordered_map<std::wstring,const FileVersion*> versions;
        for(auto& f:current)versions.emplace(lower(f.name.native()),&f.version);
        for(auto& item:photos){
            auto p=std::make_shared<Photo>(*item.photo);
            p->path=to/p->path.filename();
            p->file=*versions.at(lower(p->path.filename().native()));
            p->prepare();item.photo=p;
            if(!item.companion.empty())item.companion=to/item.companion.filename();
        }
        clearJournal(db);
    }catch(...){
        bool ok=true;
        while(done){
            --done;
            auto file=from/current[done].name;
            if(!relocate(files[done].get(),file)){ok=false;continue;}
            try{recordRename(db,files[done].get(),file,file,current[done].version);}
            catch(...){ok=false;}
        }
        files.clear();dst.reset();
        if(created && ok)RemoveDirectoryW(extendedPath(to).c_str());
        if(!ok)throw Problem("移动中断，恢复日志已保留。解除占用或冲突后重试恢复");
        clearJournal(db);throw;
    }
    files.clear();src.reset();
    if(reverse&&!existing)RemoveDirectoryW(extendedPath(from).c_str()); // only our own empty folder
    plan.files=std::move(current);plan.photos=std::move(photos);
}
std::wstring Moves::recover(){
    try{
        Guard gate;
        if(!present(db_))return {};
        Db db(db_);db.sql(schema);
        fs::path created;
        fs::path original,destination;
        Handle fromDir,toDir;
        {
            Statement dirs(db,"SELECT src,dst,src_id,dst_id FROM move_dirs");
            if(dirs.row()){
                original=dirs.text(0);destination=dirs.text(1);
                if(!original.is_absolute()||!destination.is_absolute())throw Problem("移动记录路径异常");
                fromDir=directory(original,FILE_ADD_FILE|FILE_LIST_DIRECTORY);
                toDir=directory(destination,FILE_LIST_DIRECTORY);
                if(directoryKey(fromDir.get())!=dirs.string(2)||directoryKey(toDir.get())!=dirs.string(3))
                    throw Problem("恢复目标文件夹已改变");
            }
        }
        bool pending=false;
        {
            Statement q(db,"SELECT * FROM pending ORDER BY src DESC");
            while(q.row()){
                pending=true;
                fs::path from=q.text(0),to=q.text(1);
                auto a=from.parent_path(),b=to.parent_path();
                bool expected=original.empty()?(q.number(6)?b.parent_path()==a:a.parent_path()==b):
                    !q.number(6)&&a==original&&b==destination;
                if(!expected||!from.is_absolute()||!to.is_absolute()||from.filename()!=to.filename()||
                    from.lexically_normal()!=from||to.lexically_normal()!=to)
                    throw Problem("移动记录路径异常");
                if(q.number(6))created=b;
                FileVersion version{uint64_t(q.number(3)),uint64_t(q.number(4)),uint64_t(q.number(5)),q.string(2)};
                if(present(from)){
                    if(Input(from).version()!=version || present(to))throw Problem("恢复路径冲突 · "+utf8(from.native()));
                    continue;
                }
                auto src=directory(b,FILE_LIST_DIRECTORY),dst=directory(a,FILE_ADD_FILE);
                auto hold=reserve(to,version);
                if(!relocate(hold.get(),from))error(from,L"恢复失败");
                recordRename(db,hold.get(),from,from,version);
            }
        }
        if(!pending)return {};
        clearJournal(db);
        if(!created.empty())RemoveDirectoryW(extendedPath(created).c_str());
        return L"已自动恢复上次中断的文件移动";
    }catch(const std::exception& e){return L"移动记录待恢复 · "+wide(e.what());}
}
}
