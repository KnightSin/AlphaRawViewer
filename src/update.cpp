#include "update.hpp"
#include "update_key.hpp"
#include <bcrypt.h>
#include <objbase.h>
#include <winhttp.h>
#include <sqlite3.h>
#include <charconv>
#include <fstream>

namespace c2::update {
namespace {
constexpr size_t maxManifest=32*1024,maxPackage=64*MiB;
void require(bool ok) { if(!ok)throw Problem("更新清单格式不正确，请稍后重试。"); }

std::array<unsigned,3> version(std::string_view s) {
    std::array<unsigned,3> parts{};
    for(size_t i=0;i<parts.size();++i){
        auto dot=s.find('.');
        auto token=s.substr(0,dot);
        require(!token.empty() && token.size()<=5 && (token.size()==1 || token.front()!='0'));
        auto [end,ec]=std::from_chars(token.data(),token.data()+token.size(),parts[i]);
        require(ec==std::errc{} && end==token.data()+token.size() && parts[i]<=65535);
        if(i==2)require(dot==s.npos);
        else {require(dot!=s.npos);s.remove_prefix(dot+1);}
    }
    return parts;
}
Bytes decode(std::string_view hex,size_t length) {
    require(hex.size()==2*length);
    Bytes bytes(length);
    for(size_t i=0;i<length;++i){
        auto p=hex.data()+2*i;
        auto [end,ec]=std::from_chars(p,p+2,bytes[i],16);
        require(ec==std::errc{} && end==p+2);
    }
    return bytes;
}
struct Algorithm {
    BCRYPT_ALG_HANDLE handle=nullptr;
    explicit Algorithm(LPCWSTR id){
        if(BCryptOpenAlgorithmProvider(&handle,id,nullptr,0)<0)throw Problem("无法初始化更新验证。");
    }
    ~Algorithm(){BCryptCloseAlgorithmProvider(handle,0);}
};
Bytes digest(std::string_view bytes) {
    Algorithm alg(BCRYPT_SHA256_ALGORITHM);
    Bytes out(32);
    if(bytes.size()>maxPackage || BCryptHash(alg.handle,nullptr,0,
        (PUCHAR)bytes.data(),ULONG(bytes.size()),out.data(),ULONG(out.size()))<0)
        throw Problem("无法计算 SHA-256。");
    return out;
}
void authenticate(std::string_view body,std::string_view signature) {
    auto sig=decode(signature,64),key=decode(publicKey,72),sha=digest(body);
    Algorithm alg(BCRYPT_ECDSA_P256_ALGORITHM);
    BCRYPT_KEY_HANDLE h=nullptr;
    if(BCryptImportKeyPair(alg.handle,nullptr,BCRYPT_ECCPUBLIC_BLOB,&h,key.data(),ULONG(key.size()),0)<0)
        throw Problem("无法加载更新公钥。");
    auto status=BCryptVerifySignature(h,nullptr,sha.data(),ULONG(sha.size()),sig.data(),ULONG(sig.size()),0);
    BCryptDestroyKey(h);
    if(status<0)throw Problem("更新清单签名验证失败，已停止更新。");
}

using Http=std::unique_ptr<void,decltype(&WinHttpCloseHandle)>;
Http opened(HINTERNET h){
    if(!h)throw Problem("无法连接更新服务器，请检查网络连接。");
    return Http(h,WinHttpCloseHandle);
}
std::string get(const wchar_t* path,size_t limit,const Cancel& cancel={},std::atomic<int>* progress=nullptr) {
    auto session=opened(WinHttpOpen(L"AlphaRawViewer Update",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    WinHttpSetTimeouts(session.get(),4000,5000,5000,8000);
    auto conn=opened(WinHttpConnect(session.get(),L"www.letmeseesee.cn",INTERNET_DEFAULT_HTTPS_PORT,0));
    auto request=opened(WinHttpOpenRequest(conn.get(),L"GET",path,nullptr,WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH));
    DWORD disabled=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES;
    if(!WinHttpSetOption(request.get(),WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled))||
       !WinHttpSendRequest(request.get(),L"Cache-Control: no-cache\r\n",DWORD(-1),nullptr,0,0,0)||
       !WinHttpReceiveResponse(request.get(),nullptr))
        throw Problem("无法连接更新服务器，请检查网络连接后重试。");
    DWORD status=0,n=sizeof(status);
    if(!WinHttpQueryHeaders(request.get(),WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
        nullptr,&status,&n,nullptr)||status!=200)throw Problem("更新服务器暂时无法提供该文件，请稍后重试。");
    std::string bytes;
    std::array<char,32768> block;
    auto deadline=Clock::now()+120s;
    for(;;){
        checkpoint(cancel);
        DWORD received=0;
        if(Clock::now()>deadline || !WinHttpReadData(request.get(),block.data(),DWORD(block.size()),&received))
            throw Problem("下载中断，请检查网络后重试。");
        if(!received)break;
        if(bytes.size()+received>limit)throw Problem("更新文件大小异常，已停止下载。");
        bytes.append(block.data(),received);
        if(progress)*progress=int(bytes.size()*100/limit);
    }
    return bytes;
}
}
const char* current(){return ALPHA_RELEASE;}
bool newer(std::string_view candidate,std::string_view installed){return version(candidate)>version(installed);}
std::string hash(std::string_view bytes){
    std::string hex;
    for(auto v:digest(bytes))hex+=std::format("{:02x}",v);
    return hex;
}
Release parse(std::string document) {
    // Verify the original bytes before decoding JSON. No reserialization or text normalization.
    constexpr std::string_view prefix=R"({"signature":")",middle=R"(","release":)";
    std::string_view s=document;
    require(s.size()<=maxManifest && s.starts_with(prefix) && s.ends_with("}}"));
    s.remove_prefix(prefix.size());
    require(s.size()>128+middle.size() && s.substr(128).starts_with(middle));
    auto body=s.substr(128+middle.size());
    body.remove_suffix(1);
    authenticate(body,s.substr(0,128));

    // Use the JSON support of the already linked SQLite, never the user's catalog.
    sqlite3* raw=nullptr;
    int result=sqlite3_open(":memory:",&raw);
    std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db(raw,sqlite3_close);
    require(result==SQLITE_OK);
    sqlite3_stmt* stmt=nullptr;
    constexpr char query[]=R"(SELECT json_extract(?1,'$.product'),json_extract(?1,'$.version'),
        json_extract(?1,'$.notes'),json_extract(?1,'$.portable.size'),json_extract(?1,'$.portable.sha256'),
        json_extract(?1,'$.installer.size'),json_extract(?1,'$.installer.sha256'))";
    require(sqlite3_prepare_v2(raw,query,-1,&stmt,nullptr)==SQLITE_OK);
    std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)> release(stmt,sqlite3_finalize);
    require(sqlite3_bind_text(stmt,1,body.data(),int(body.size()),SQLITE_STATIC)==SQLITE_OK &&
            sqlite3_step(stmt)==SQLITE_ROW);
    auto text=[&](int col){
        require(sqlite3_column_type(stmt,col)==SQLITE_TEXT);
        auto value=reinterpret_cast<const char*>(sqlite3_column_text(stmt,col));
        require(value && int(strlen(value))==sqlite3_column_bytes(stmt,col));
        return std::string(value);
    };
    require(text(0)=="AlphaRawViewer-win-x64");
    Release r;
    r.version=text(1);version(r.version);
    r.notes=wide(text(2));
    require(!r.notes.empty() && r.notes.size()<=1000);
    auto asset=[&](int i,const wchar_t* suffix){
        auto size=sqlite3_column_int64(stmt,i);
        require(sqlite3_column_type(stmt,i)==SQLITE_INTEGER && size>0 && size<=int64_t(maxPackage));
        auto sha=text(i+1);
        decode(sha,32);
        return Package{L"AlphaRawViewer-"+wide(r.version)+L"-win-x64"+suffix,size_t(size),sha};
    };
    r.portable=asset(3,L".zip");
    r.installer=asset(5,L"-Setup.exe");
    r.document=std::move(document);
    return r;
}
Release check(){return parse(get(L"/alpharawviewer/latest.json",maxManifest));}
void verify(const Package& p,std::string_view bytes) {
    if(bytes.size()!=p.size || hash(bytes)!=p.sha256)
        throw Problem("下载文件大小或 SHA-256 不符，已停止更新。请重新下载。");
}
fs::path download(const Release& r,Mode mode,const Cancel& cancel,std::atomic<int>& percent) {
    const auto& p=r.package(mode);
    auto bytes=get((L"/downloads/alpharawviewer/"+p.name).c_str(),p.size,cancel,&percent);
    verify(p,bytes);
    checkpoint(cancel);
    GUID id{};
    if(FAILED(CoCreateGuid(&id)))throw Problem("无法准备更新目录。");
    wchar_t token[40];StringFromGUID2(id,token,40);
    auto dir=fs::temp_directory_path()/(std::wstring(L"AlphaRAW-")+token);
    if(!fs::create_directory(dir))throw Problem("无法创建更新目录。");
    auto write=[&](const fs::path& path,const std::string& data){
        std::ofstream file(path,std::ios::binary);
        file.write(data.data(),data.size());file.close();
        if(!file)throw Problem("无法保存更新文件，请检查可用磁盘空间。");
    };
    write(dir/p.name,bytes);
    write(dir/L"latest.json",r.document);
    return dir;
}

Preferences load(const fs::path& data) {
    Preferences p;
    auto path=data/L"updates.ini";
    p.automatic=GetPrivateProfileIntW(L"update",L"automatic",1,path.c_str())!=0;
    wchar_t value[64]{};
    GetPrivateProfileStringW(L"update",L"last",L"0",value,64,path.c_str());
    p.last=_wtoi64(value);
    GetPrivateProfileStringW(L"update",L"skip",L"",value,64,path.c_str());
    p.skipped=utf8(value);
    return p;
}
bool save(const fs::path& data,const Preferences& p) {
    auto path=data/L"updates.ini";
    return WritePrivateProfileStringW(L"update",L"automatic",p.automatic?L"1":L"0",path.c_str()) &&
        WritePrivateProfileStringW(L"update",L"last",std::to_wstring(p.last).c_str(),path.c_str()) &&
        WritePrivateProfileStringW(L"update",L"skip",wide(p.skipped).c_str(),path.c_str());
}
} // namespace c2::update
