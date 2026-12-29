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

void Native::choose(Command kind) {
    ComPtr<IFileOpenDialog> dialog;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))
        throw Problem("无法打开文件选择器");
    FILEOPENDIALOGOPTIONS flags=0;dialog->GetOptions(&flags);
    flags|=FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_DONTADDTORECENT|FOS_NOCHANGEDIR;
    if(kind==Command::OpenFolder) {
        flags|=FOS_PICKFOLDERS;
        dialog->SetTitle(L"选择照片文件夹");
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
    if(kind==Command::Restore)location=model_->data/L"backups";
    else if(!model_->recentFolders().empty())location=model_->recentFolders().front().path;
    if(!location.empty()) {
        ComPtr<IShellItem> item;
        if(SUCCEEDED(SHCreateItemFromParsingName(location.c_str(),nullptr,IID_PPV_ARGS(&item))))
            dialog->SetDefaultFolder(item.Get());
    }
    dialog->SetOptions(flags);
    if(dialog->Show(window_)!=S_OK)return;
    ComPtr<IShellItem> chosen;
    PWSTR value=nullptr;
    if(FAILED(dialog->GetResult(&chosen))||FAILED(chosen->GetDisplayName(SIGDN_FILESYSPATH,&value)))return;
    fs::path path(value);CoTaskMemFree(value);
    if(kind==Command::Restore) {
        model_->restore(path);
    }else if(kind==Command::LoadCube)model_->loadCube(path);
    else open(path);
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
    case Command::OpenFile:case Command::OpenFolder:case Command::Restore:case Command::LoadCube:choose(a.id);break;
    case Command::Close:PostMessageW(window_,WM_CLOSE,0,0);return;
    case Command::Menu:menu();break;
    case Command::Maximize:if(ui_->fullscreen)fullScreen();else ShowWindow(window_,IsZoomed(window_)?SW_RESTORE:SW_MAXIMIZE);break;
    case Command::Minimize:ShowWindow(window_,SW_MINIMIZE);break;
    case Command::Fullscreen:fullScreen();break;
    case Command::Reveal:if(auto p=model_->display())systemFolder(window_,p->path,true);break;
    case Command::DataFolder:systemFolder(window_,model_->data,false);break;
    case Command::MoveReveal:if(!model_->lastMove.empty())systemFolder(window_,model_->lastMove,false);break;
    case Command::CopyTarget:copyPath(window_,ui_->targetPath());break;
    case Command::CopyName:if(auto p=model_->display()){copyPath(window_,p->path.native());model_->feedback(L"已复制照片路径");}break;
    default:break;
    }
    drawSoon();
}
void Native::menu(){
    auto popup=CreatePopupMenu();
    if(!popup)return;
    auto& m=*model_;
    std::vector<Action> actions;
    auto add=[&](Command command,const wchar_t* label,bool enable=true,bool checked=false){
        actions.push_back({command});
        AppendMenuW(popup,MF_STRING|(enable?0:MF_GRAYED)|(checked?MF_CHECKED:0),actions.size(),label);
    };
    auto divider=[&]{AppendMenuW(popup,MF_SEPARATOR,0,nullptr);};
    add(Command::OpenFolder,L"打开文件夹\tCtrl+O");
    add(Command::OpenFile,L"打开照片\tCtrl+Shift+O");
    bool classic=m.state.classic;
    add(Command::Library,classic?L"搜索所有本地磁盘的 RAW\tCtrl+Alt+Shift+F":L"搜索所有本地磁盘的 RAW\tCtrl+Shift+F");
    add(m.scanning?Command::Stop:Command::Refresh,m.scanning?L"停止扫描":L"重新扫描\tF5",m.source==Source::Library||!m.browse.location.empty());
    divider();
    add(Command::Reveal,classic?L"在资源管理器中定位\tCtrl+R":L"在资源管理器中定位\tCtrl+E",m.selected()!=nullptr);
    add(Command::CopyName,L"复制照片路径\tCtrl+C",m.selected()!=nullptr);
    if(m.raw())add(Command::StackSettings,L"连拍与分组…");
    if(!m.lastMove.empty())add(Command::MoveReveal,L"打开上次移动的文件夹");
    add(Command::MoveRecover,L"检查并恢复中断的移动");
    divider();
    add(Command::Grid,L"网格视图\tG",m.total()>0,m.state.grid);
    add(Command::Single,L"单张视图\tE",m.selected()!=nullptr,!m.state.grid && !m.split()&&!m.state.survey);
    add(Command::SideBySide,L"对比视图\tC",m.count()>=2,m.split());
    add(Command::Survey,classic?L"筛选视图\tN":L"筛选视图",m.pickedCount()>1,m.state.survey);
    add(Command::QuickShow,classic?L"当前来源的快速收藏\tCtrl+B":L"当前来源的快速收藏",m.total()>0,m.filter.quick);
    add(Command::PinZoom,L"切图保留缩放与位置\tK",true,m.state.keepZoom);
    add(Command::Sidebar,classic?L"信息面板\tF8":L"信息面板\tI",true,m.state.panel);
    add(Command::Strip,classic?L"胶片带\tF6":L"胶片带\tB",true,m.state.grid&&classic?m.state.gridStrip:m.state.strip);
    add(Command::Fullscreen,L"全屏\tF11",true,ui_->fullscreen);
    divider();
    add(Command::LoadCube,classic?L"加载 .cube 预览滤镜\tCtrl+Alt+U":L"加载 .cube 预览滤镜\tCtrl+L",m.selected()!=nullptr);
    add(Command::Backup,classic?L"备份标记缓存\tCtrl+Alt+Shift+B":L"备份标记缓存\tCtrl+B");
    add(Command::Restore,L"导入旧版标记…",!m.state.locked);
    add(Command::DataFolder,L"打开本地数据目录");
    divider();
    add(Command::KeyLayout,L"使用 Lightroom Classic 键位",true,classic);
    add(Command::Help,L"快捷键与操作\tF1");
    add(Command::Close,L"退出\tAlt+F4");
    POINT p{};GetCursorPos(&p);
    if(auto menu=ui_->find({Command::Menu})){
        POINT client=p;ScreenToClient(window_,&client);
        auto b=menu->box;
        if(b.contains(client.x*96.f/dpi_,client.y*96.f/dpi_)){
            p={LONG(std::round(b.x*dpi_/96)),LONG(std::round((b.y+b.h+5)*dpi_/96))};
            ClientToScreen(window_,&p);
        }
    }
    int id=TrackPopupMenuEx(popup,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,p.x,p.y,window_,nullptr);
    DestroyMenu(popup);
    if(id>0&&id<=int(actions.size()))ui_->action(actions[id-1]);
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
