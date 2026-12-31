#include "host.hpp"
#include <shlobj.h>
#include <shellapi.h>
#include <imm.h>

namespace c2 {
namespace {
void systemFolder(HWND window,const fs::path& path,bool select) {
    if(select){
        PIDLIST_ABSOLUTE item=ILCreateFromPathW(path.c_str());
        if(!item)throw Problem("无法定位文件");
        HRESULT result=SHOpenFolderAndSelectItems(item,0,nullptr,0);
        ILFree(item);
        if(FAILED(result))throw Problem("无法打开所在文件夹");
    }else {
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(window,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
            throw Problem("无法打开本地数据目录");
    }
}
void copyPath(HWND window,const std::wstring& path) {
    size_t bytes=(path.size()+1)*sizeof(wchar_t);
    auto data=GlobalAlloc(GMEM_MOVEABLE,bytes);
    if(!data)throw Problem("无法复制路径");
    bool copied=false;
    if(auto dest=GlobalLock(data)){
        memcpy(dest,path.c_str(),bytes);
        GlobalUnlock(data);
        if(OpenClipboard(window)) {
            if(EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,data))copied=true;
            CloseClipboard();
        }
    }
    if(!copied){GlobalFree(data);throw Problem("剪贴板暂不可用");}
}
}

fs::path Native::choose(Command kind,const fs::path& start) {
    ComPtr<IFileOpenDialog> dialog;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))
        throw Problem("无法打开文件选择器");
    FILEOPENDIALOGOPTIONS flags=0;dialog->GetOptions(&flags);
    flags|=FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_DONTADDTORECENT|FOS_NOCHANGEDIR;
    if(kind==Command::OpenFolder||kind==Command::MoveExisting) {
        flags|=FOS_PICKFOLDERS;
        if(kind==Command::MoveExisting){
            dialog->SetTitle(L"选择已有文件夹 · 下一步确认移动");
            dialog->SetOkButtonLabel(L"选择此文件夹");
        }else dialog->SetTitle(L"选择照片文件夹");
    }else{
        flags|=FOS_FILEMUSTEXIST;
        if(kind==Command::Restore) {
            COMDLG_FILTERSPEC types[]{{L"AlphaRawViewer 标记备份",L"*.sqlite3"}};
            dialog->SetFileTypes(1,types);dialog->SetTitle(L"导入旧版标记并同步至 XMP");
            dialog->SetOkButtonLabel(L"导入并同步");
        }else if(kind==Command::LoadCube) {
            COMDLG_FILTERSPEC types[]{{L"3D LUT",L"*.cube"}};
            dialog->SetFileTypes(1,types);dialog->SetTitle(L"导入 .cube 预览滤镜");
        }else{
            std::wstring photos=L"*.jpg;*.jpeg";
            for(auto ext:rawExtensions){photos+=L";*";photos+=ext;}
            COMDLG_FILTERSPEC types[]{
                {L"照片",photos.c_str()},
                {L"Sony RAW",L"*.arw;*.sr2;*.srf"},{L"Nikon RAW",L"*.nef;*.nrw"},
                {L"Canon RAW",L"*.cr2;*.cr3"},{L"Fujifilm RAW",L"*.raf"},
                {L"LUMIX RAW",L"*.rw2"},{L"Leica RAW",L"*.dng;*.rwl"},
                {L"DNG",L"*.dng"},{L"Hasselblad / Phase One",L"*.3fr;*.fff;*.iiq"},
                {L"OM / Olympus / Pentax / Samsung",L"*.orf;*.pef;*.srw"},{L"JPEG",L"*.jpg;*.jpeg"}};
            dialog->SetFileTypes(UINT(std::size(types)),types);dialog->SetTitle(L"打开照片");
        }
    }
    fs::path location;
    if(!start.empty())location=start;
    else if(kind==Command::Restore)location=model_->data/L"backups";
    else if(!model_->recentFolders().empty())location=model_->recentFolders().front().path;
    if(!location.empty()) {
        ComPtr<IShellItem> item;
        if(SUCCEEDED(SHCreateItemFromParsingName(location.c_str(),nullptr,IID_PPV_ARGS(&item)))){
            if(kind==Command::MoveExisting)dialog->SetFolder(item.Get());
            else dialog->SetDefaultFolder(item.Get());
        }
    }
    dialog->SetOptions(flags);
    if(dialog->Show(window_)!=S_OK)return {};
    ComPtr<IShellItem> chosen;
    PWSTR value=nullptr;
    if(FAILED(dialog->GetResult(&chosen))||FAILED(chosen->GetDisplayName(SIGDN_FILESYSPATH,&value)))return {};
    fs::path path(value);CoTaskMemFree(value);
    return path;
}
void Native::open(const fs::path& path) {
    if(path.empty())return;
    if(lower(path.extension().native())==L".cube"){
        if(!model_->selected()){model_->feedback(L"请先打开照片");return;}
        model_->loadCube(path);
    }else{
        ui_->resetPosition();model_->open({path});
    }
    drawSoon();
}
void Native::command(Action a) {
    switch(a.id) {
    case Command::OpenFile:case Command::OpenFolder:case Command::Restore:case Command::LoadCube:{
        auto path=choose(a.id);
        if(path.empty())break;
        if(a.id==Command::Restore)model_->restore(path);
        else if(a.id==Command::LoadCube)model_->loadCube(path);
        else open(path);
        break;
    }
    case Command::Close:PostMessageW(window_,WM_CLOSE,0,0);return;
    case Command::Maximize:if(ui_->fullscreen)fullScreen();else ShowWindow(window_,IsZoomed(window_)?SW_RESTORE:SW_MAXIMIZE);break;
    case Command::Minimize:ShowWindow(window_,SW_MINIMIZE);break;
    case Command::Fullscreen:fullScreen();break;
    case Command::Reveal:if(auto p=model_->display())systemFolder(window_,p->path,true);break;
    case Command::CheckUpdate:checkUpdate(true);break;
    case Command::AutoUpdate:toggleUpdate();break;
    case Command::DataFolder:systemFolder(window_,model_->data,false);break;
    case Command::MoveReveal:if(!model_->lastMove.empty())systemFolder(window_,model_->lastMove,false);break;
    case Command::CopyTarget:copyPath(window_,ui_->targetPath());break;
    case Command::CopyName:if(auto p=model_->display()){copyPath(window_,p->path.native());model_->feedback(L"已复制照片路径");}break;
    default:break;
    }
    drawSoon();
}
void Native::ime() {
    HIMC context=ImmGetContext(window_);
    if(!context)return;
    if(auto target=ui_->find({ui_->organizing()?Command::PanelEdit:Command::Search})) {
        auto b=target->box;
        POINT pt{LONG((b.x+23)*dpi_/96),LONG((b.y+3)*dpi_/96)};
        COMPOSITIONFORM placement{};placement.dwStyle=CFS_POINT;placement.ptCurrentPos=pt;
        ImmSetCompositionWindow(context,&placement);
        CANDIDATEFORM suggestion{};suggestion.dwStyle=CFS_CANDIDATEPOS;
        suggestion.ptCurrentPos={pt.x,pt.y+LONG(b.h*dpi_/96)};
        ImmSetCandidateWindow(context,&suggestion);
    }
    ImmReleaseContext(window_,context);
}
} // namespace c2
