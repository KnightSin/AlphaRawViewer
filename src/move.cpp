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
CREATE TABLE IF NOT EXISTS pending(src TEXT PRIMARY KEY,dst TEXT,id TEXT,size INTEGER,modified INTEGER,created INTEGER,created_dir INTEGER);)";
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
Handle reserve(const fs::path& file,const FileVersion& expected){
    Handle h(CreateFileW(extendedPath(file).c_str(),DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!h)error(file,L"文件被占用或没有移动权限");
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(h.get(),&info)||skipAttributes(info.dwFileAttributes)||
        info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_READONLY)||
        info.nNumberOfLinks!=1||expected.id.starts_with("p:") || Input(file).version()!=expected)
        throw Problem("文件已变化、只读、为链接或无稳定文件标识 · "+utf8(file.filename().native()));
    return h;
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
    // No preview, replay or post-move verification can accept a partial group.
    std::unordered_map<std::wstring,const FileVersion*> versions;
    for(auto& f:entries)if(!versions.emplace(lower(f.name.native()),&f.version).second)
        throw Problem("存在仅大小写不同的同名文件，已停止移动");
    for(auto& item:items){
        auto name=item.photo->path.filename().native();
        auto it=versions.find(lower(name));
        if(it==versions.end() || *it->second!=item.photo->file)
            throw Problem("原片已变化，请刷新 · "+utf8(name));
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
    std::sort(items.begin(),items.end(),[](auto& a,auto& b){return earlier(a.photo,b.photo);});
    MovePlan plan;
    plan.parent=items.front().photo->path.parent_path();
    bool raw=items.front().photo->meta.raw;
    std::unordered_set<std::wstring> originals;
    auto hold=directory(plan.parent,FILE_ADD_SUBDIRECTORY|FILE_LIST_DIRECTORY);
    for(auto& i:items){
        if(!samePath(i.photo->path.parent_path(),plan.parent))throw Problem("所选照片来自不同目录，请按目录分别移动");
        if(i.photo->meta.raw!=raw || !originals.insert(lower(i.photo->path.filename().native())).second ||
           Input(i.photo->path).version()!=i.photo->file)throw Problem("所选原片已变化或重复，请刷新");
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
void Moves::execute(MovePlan& plan,bool reverse,bool history,const std::function<void(size_t)>& progress){
    if(!validFolder(plan.folder)||plan.photos.empty() || !plan.parent.is_absolute())
        throw Problem("请输入有效的子文件夹名称");
    Guard gate;
    Db db(db_);db.sql(schema);
    {Statement q(db,"SELECT 1 FROM pending LIMIT 1");if(q.row())throw Problem("存在未恢复的移动记录，请先重试恢复");}
    auto from=reverse?plan.target():plan.parent,to=reverse?plan.parent:plan.target();
    auto src=directory(from,FILE_LIST_DIRECTORY|(reverse?0:FILE_ADD_SUBDIRECTORY));
    Handle dst;
    if(!reverse){
        if(present(to))throw Problem("目标目录已存在，请换一个名称");
    }else dst=directory(to,FILE_ADD_FILE|FILE_LIST_DIRECTORY);
    auto current=inventory(from,plan.photos);
    if(!history && current!=plan.files)throw Problem("文件清单或容量已变化，请重新预览");
    // Adobe and our own rating writer replace XMP atomically. On replay only
    // sidecars can have changed identity. Never accept a substituted photograph.
    if(history){
        std::unordered_map<std::wstring,const MoveFileEntry*> remaining;
        remaining.reserve(current.size());
        for(auto& f:current)remaining.emplace(f.name.native(),&f);
        for(auto& f:plan.files){
            auto match=remaining.find(f.name.native());
            if(match==remaining.end() || (*match->second!=f && lower(f.name.extension().native())!=L".xmp"))
                throw Problem("文件已丢失或被替换 · "+utf8(f.name.native()));
            remaining.erase(match);
        }
        for(auto& [_,f]:remaining)if(lower(f->name.extension().native())!=L".xmp")
            throw Problem("出现新的关联文件，请重新预览");
    }
    if(reverse && !inventory(to,plan.photos,false).empty())throw Problem("原目录已有同名文件或关联文件，无法撤销");
    std::vector<Handle> files;
    for(auto& f:current){
        if(present(to/f.name))throw Problem("目标已存在同名文件");
        files.push_back(reserve(from/f.name,f.version));
    }
    {
        Transaction tx(db);
        Statement insert(db,"INSERT INTO pending VALUES(?,?,?,?,?,?,?)");
        for(auto& f:current){
            insert.bind(1,(from/f.name).native());insert.bind(2,(to/f.name).native());insert.bind(3,f.version.id);
            insert.bind(4,f.version.size);insert.bind(5,f.version.write);insert.bind(6,f.version.created);
            insert.bind(7,!reverse);insert.run();
        }
        tx.commit();
    }
    size_t done=0;
    bool created=false;
    try{
        if(!reverse){
            if(!CreateDirectoryW(extendedPath(to).c_str(),nullptr))error(to,L"无法新建目录");
            created=true;dst=directory(to,FILE_ADD_FILE|FILE_LIST_DIRECTORY);
        }
        while(done<files.size()){
            auto& name=current[done].name;
            if(!relocate(files[done].get(),to/name))error(name,L"移动失败");
            ++done;if(progress)progress(done);
        }
        if(inventory(to,plan.photos)!=current || !inventory(from,plan.photos,false).empty())
            throw Problem("移动期间关联文件发生变化");
        db.sql("DELETE FROM pending");
    }catch(...){
        bool ok=true;
        while(done){
            --done;
            if(!relocate(files[done].get(),from/current[done].name))ok=false;
        }
        files.clear();dst.reset();
        if(created && ok)RemoveDirectoryW(extendedPath(to).c_str());
        if(!ok)throw Problem("移动中断，恢复日志已保留。解除占用或冲突后重试恢复");
        db.sql("DELETE FROM pending");throw;
    }
    files.clear();src.reset();
    if(reverse)RemoveDirectoryW(extendedPath(from).c_str()); // only if still empty
    plan.files=std::move(current);
}
std::wstring Moves::recover(){
    try{
        Guard gate;
        if(!present(db_))return {};
        Db db(db_);db.sql(schema);
        fs::path created;
        bool pending=false;
        {
            Statement q(db,"SELECT * FROM pending ORDER BY src DESC");
            while(q.row()){
                pending=true;
                fs::path from=q.text(0),to=q.text(1);
                auto a=from.parent_path(),b=to.parent_path();
                if(!from.is_absolute() || from.filename()!=to.filename() || from.lexically_normal()!=from ||
                    to.lexically_normal()!=to || (q.number(6)?b.parent_path()!=a:a.parent_path()!=b))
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
            }
        }
        if(!pending)return {};
        db.sql("DELETE FROM pending");
        if(!created.empty())RemoveDirectoryW(extendedPath(created).c_str());
        return L"已自动恢复上次中断的文件移动";
    }catch(const std::exception& e){return L"移动记录待恢复 · "+wide(e.what());}
}
}
