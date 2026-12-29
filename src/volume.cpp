#include "library.hpp"
#include <winioctl.h>
#include <cwchar>

namespace c2 {
namespace {
bool extension(std::wstring_view name,bool jpeg) {
    const size_t dot=name.find_last_of(L'.');
    if(dot==std::wstring_view::npos) return false;
    auto ext=name.substr(dot);
    auto eq=[ext](const wchar_t* s){return CompareStringOrdinal(ext.data(),int(ext.size()),s,-1,TRUE)==CSTR_EQUAL;};
    return jpeg ? eq(L".jpg")||eq(L".jpeg") : rawExtension(ext);
}
bool skipRootFolder(std::wstring_view s) {
    return s==L"." || s==L".." || s==L"$Recycle.Bin" || s==L"$RECYCLE.BIN" || s==L"System Volume Information";
}
FileHit entry(fs::path p,DWORD hi,DWORD lo,FILETIME write,FILETIME created) {
    return {std::move(p),(uint64_t(hi)<<32)|lo,ticks(write),ticks(created)};
}
struct DirectoryName { uint64_t parent;std::wstring name; };
struct Candidate { uint64_t parent;std::wstring name; };
struct FindCloser {void operator()(void* p) const {FindClose(p);}};
using FindPtr=std::unique_ptr<void,FindCloser>;

// Only accept documented v2 records. A truncated, v3 or unfamiliar record switches
// the entire volume back to ordinary enumeration. No raw volume data is read.
template<typename F> bool records(View bytes,F consume) {
    size_t i=sizeof(uint64_t);
    while(i<bytes.size()) {
        if(bytes.size()-i < offsetof(USN_RECORD_V2,FileName) || i%8) return false;
        auto r=reinterpret_cast<const USN_RECORD_V2*>(bytes.data()+i);
        if(r->MajorVersion!=2 || r->RecordLength>bytes.size()-i ||
           r->FileNameOffset<offsetof(USN_RECORD_V2,FileName) || r->FileNameOffset%2 ||
           r->FileNameLength%2 || unsigned(r->FileNameOffset)+r->FileNameLength>r->RecordLength) return false;
        std::wstring_view name(reinterpret_cast<const wchar_t*>(bytes.data()+i+r->FileNameOffset),r->FileNameLength/2);
        if(!consume(*r,name)) return false;
        i+=r->RecordLength;
    }
    return true;
}
bool cleanJournal(HANDLE volume,Journal previous,const USN_JOURNAL_DATA_V0& journal,const Cancel& cancel) {
    if(!previous.valid() || previous.id!=journal.UsnJournalID || previous.next<journal.FirstUsn ||
       previous.next>journal.NextUsn) return false;
    READ_USN_JOURNAL_DATA_V0 request{};
    request.StartUsn=previous.next;
    request.UsnJournalID=journal.UsnJournalID;
    request.ReasonMask=USN_REASON_FILE_CREATE|USN_REASON_FILE_DELETE|USN_REASON_RENAME_NEW_NAME|
        USN_REASON_RENAME_OLD_NAME|USN_REASON_DATA_OVERWRITE|USN_REASON_DATA_EXTEND|USN_REASON_DATA_TRUNCATION|
        USN_REASON_BASIC_INFO_CHANGE|USN_REASON_HARD_LINK_CHANGE|USN_REASON_SECURITY_CHANGE;
    Bytes block(256*1024);
    for(int batch=0;request.StartUsn<journal.NextUsn && batch<64;++batch) {
        checkpoint(cancel);
        DWORD read=0;
        if(!DeviceIoControl(volume,FSCTL_READ_USN_JOURNAL,&request,sizeof request,block.data(),DWORD(block.size()),
            &read,nullptr) || read<sizeof(USN)) return false;
        USN next=0;memcpy(&next,block.data(),sizeof next);
        if(next<=request.StartUsn) return false;
        if(!records(View(block).first(read),[](auto& r,std::wstring_view name){
            if((r.FileAttributes&FILE_ATTRIBUTE_DIRECTORY) && (r.Reason&(USN_REASON_RENAME_OLD_NAME|
                USN_REASON_RENAME_NEW_NAME|USN_REASON_SECURITY_CHANGE|USN_REASON_FILE_DELETE))) return false;
            return !extension(name,false)&&!extension(name,true);
        })) return false;
        request.StartUsn=next;
    }
    return request.StartUsn>=journal.NextUsn;
}
} // namespace

std::vector<fs::path> localVolumes() {
    std::vector<fs::path> out;
    const DWORD drives=GetLogicalDrives();
    for(int n=0;n<26;n++) if(drives & (1u<<n)) {
        wchar_t root[]{wchar_t(L'A'+n),L':',L'\\',0};
        auto kind=GetDriveTypeW(root);
        if(kind==DRIVE_FIXED || kind==DRIVE_REMOVABLE || kind==DRIVE_RAMDISK) out.emplace_back(root);
    }
    return out;
}
void enumerateDirectory(const fs::path& root,bool recursive,bool jpeg,const Cancel& cancel,
                        const Found& found,const Pulse& pulse,ScanInfo& info) {
    std::vector<fs::path> stack{root};
    while(!stack.empty()) {
        checkpoint(cancel);
        auto dir=std::move(stack.back());stack.pop_back();
        ++info.directories;
        if((info.directories&127)==0) pulse();
        WIN32_FIND_DATAW d{};
        auto h=FindFirstFileExW(extendedPath(dir/L"*").c_str(),FindExInfoBasic,&d,FindExSearchNameMatch,
                            nullptr,FIND_FIRST_EX_LARGE_FETCH);
        if(h==INVALID_HANDLE_VALUE) {
            auto err=GetLastError();
            if(err!=ERROR_FILE_NOT_FOUND) ++info.unreadable;
            continue;
        }
        FindPtr closer(h);
        // Yield the first ARW immediately. For the rest, use filenames already
        // returned by FindNextFile rather than probing two missing files per RAW.
        bool direct=true,collectPairs=!recursive&&!jpeg;
        std::unordered_map<std::wstring,fs::path> companions;
        std::vector<FileHit> buffered;
        do {
            if((++info.files&1023)==0){checkpoint(cancel);pulse();}
            if(skipAttributes(d.dwFileAttributes)) continue;
            if(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) {
                if(recursive && !skipRootFolder(d.cFileName)) stack.emplace_back(dir/d.cFileName);
                continue;
            }
            if(!extension(d.cFileName,jpeg)){
                if(collectPairs&&extension(d.cFileName,true)){
                    fs::path name=d.cFileName;
                    auto [it,inserted]=companions.emplace(lower(name.stem().native()),dir/name);
                    if(!inserted)it->second.clear();
                }
                continue;
            }
            auto hit=entry(dir/d.cFileName,d.nFileSizeHigh,d.nFileSizeLow,d.ftLastWriteTime,d.ftCreationTime);
            if(!collectPairs||direct){direct=false;found(std::move(hit));}
            else buffered.emplace_back(std::move(hit));
        } while(FindNextFileW(h,&d));
        bool complete=GetLastError()==ERROR_NO_MORE_FILES;
        if(!complete)++info.unreadable;
        for(auto& hit:buffered){
            checkpoint(cancel);
            if(complete){
                hit.companion.emplace();
                if(!companions.empty()){
                    auto it=companions.find(lower(hit.path.stem().native()));
                    if(it!=companions.end())*hit.companion=it->second;
                }
            }
            found(std::move(hit));
        }
    }
}

VolumeScan fastVolume(const fs::path& root,Journal previous,const Cancel& cancel,const Found& found,const Pulse& pulse) {
    VolumeScan result;
    if(root!=root.root_path() || root.root_name().native().size()!=2) return result;
    wchar_t type[32]{};
    if(!GetVolumeInformationW(root.c_str(),nullptr,0,nullptr,nullptr,nullptr,type,32) || _wcsicmp(type,L"NTFS")) return result;
    const auto volumeName=L"\\\\.\\"+root.root_name().native();
    Handle volume(CreateFileW(volumeName.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,0,nullptr));
    if(!volume) return result; // No UAC prompt, service, driver or USN configuration.
    USN_JOURNAL_DATA_V0 journal{};
    DWORD read=0;
    if(!DeviceIoControl(volume.get(),FSCTL_QUERY_USN_JOURNAL,nullptr,0,&journal,sizeof journal,&read,nullptr)) return result;
    result.cursor={journal.UsnJournalID,journal.NextUsn};
    if(cleanJournal(volume.get(),previous,journal,cancel)){result.unchanged=true;return result;}
    MFT_ENUM_DATA_V0 request{};
    request.HighUsn=std::numeric_limits<USN>::max();
    Bytes buf(MiB);
    std::unordered_map<uint64_t,DirectoryName> dirs;
    std::vector<Candidate> hits;
    for(;;) {
        checkpoint(cancel);pulse();
        if(!DeviceIoControl(volume.get(),FSCTL_ENUM_USN_DATA,&request,sizeof request,buf.data(),DWORD(buf.size()),&read,nullptr)){
            if(GetLastError()==ERROR_HANDLE_EOF) break;
            return {};
        }
        uint64_t next=0;
        if(read<sizeof next) return {};
        memcpy(&next,buf.data(),sizeof next);
        if(next<=request.StartFileReferenceNumber) return {};
        request.StartFileReferenceNumber=next;
        if(!records(View(buf).first(read),[&](auto& r,std::wstring_view name){
            if(skipAttributes(r.FileAttributes)) return true;
            if(r.FileAttributes&FILE_ATTRIBUTE_DIRECTORY) {
                if(r.FileReferenceNumber==r.ParentFileReferenceNumber)
                    dirs.emplace(r.FileReferenceNumber,DirectoryName{0,{}});
                else if(!skipRootFolder(name))
                    dirs.emplace(r.FileReferenceNumber,DirectoryName{r.ParentFileReferenceNumber,std::wstring(name)});
            } else if(extension(name,false)) hits.push_back({r.ParentFileReferenceNumber,std::wstring(name)});
            return dirs.size()<3000000 && hits.size()<2000000;
        })) return {};
    }
    for(auto& hit:hits) {
        checkpoint(cancel);
        auto parent=hit.parent;
        std::vector<const std::wstring*> path;
        for (int depth=0;parent && depth<512;++depth) {
            auto it=dirs.find(parent);
            if(it==dirs.end()) {
                // FSCTL_ENUM_USN_DATA can omit the NTFS root directory itself.
                if((parent&0x0000ffffffffffffULL)==5) parent=0;
                break;
            }
            if(!it->second.name.empty()) path.push_back(&it->second.name);
            parent=it->second.parent;
        }
        if(parent) continue;
        fs::path file=root;
        for(auto it=path.rbegin();it!=path.rend();++it) file/=**it;
        file/=hit.name;
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if(GetFileAttributesExW(extendedPath(file).c_str(),GetFileExInfoStandard,&data) && !skipAttributes(data.dwFileAttributes))
            found(entry(file,data.nFileSizeHigh,data.nFileSizeLow,data.ftLastWriteTime,data.ftCreationTime));
    }
    result.mft=true;
    return result;
}
} // namespace c2
