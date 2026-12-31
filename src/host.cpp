#include "host.hpp"
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <imm.h>

namespace c2 {
namespace {
constexpr UINT workTimer=1,monitorTimer=2,guardTimer=3,deviceTimer=4,frameTimer=5;
RECT monitorRect(HWND wnd,bool work) {
    MONITORINFO info{sizeof(MONITORINFO)};
    GetMonitorInfoW(MonitorFromWindow(wnd,MONITOR_DEFAULTTONEAREST),&info);
    return work?info.rcWork:info.rcMonitor;
}
bool pressed(int key){return (GetKeyState(key)&0x8000)!=0;}
}
bool passFile(const fs::path& file) {
    auto previous=FindWindowW(className,nullptr);
    if(!previous)return false;
    std::wstring path=file.empty()?L"":absolutePath(file).native();
    COPYDATASTRUCT data{fileMessage,DWORD((path.size()+1)*sizeof(wchar_t)),path.data()};
    DWORD_PTR result=0;
    if(!SendMessageTimeoutW(previous,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&data),
        SMTO_ABORTIFHUNG|SMTO_BLOCK,1000,&result) || !result)return false;
    if(IsIconic(previous))ShowWindowAsync(previous,SW_RESTORE);
    SetForegroundWindow(previous);
    return true;
}
void Native::initialize() {
    trace("create");
    dpi_=float(GetDpiForWindow(window_));
    trace("frame");
    target_=window_;
    model_=starting_.get();
    trace("model");
    ui_=std::make_unique<PhotoView>(*model_);
    model_->prepareDetails=[this](const FramePtr& current,const FramePtr& other){
        return gpu_?gpu_->prepareDetails(current,other):std::array<bool,2>{true,true};
    };
    ui_->external=[this](Action action){command(action);};
    ui_->pickMoveFolder=[this](const fs::path& start){return choose(Command::MoveExisting,start);};
    // Avoid serializing JPEG workers behind the driver's DLL loader lock.
    if(options_.request.location.empty())startGraphics();
    else SetTimer(window_,deviceTimer,80,nullptr);
    SetTimer(window_,monitorTimer,180,nullptr);
    if(options_.test)SetTimer(window_,guardTimer,20000,nullptr);
    else {
        updates_=update::load(model_->data);
        ui_->autoUpdate=updates_.automatic;
        if(updates_.automatic)SetTimer(window_,autoTimer,8000,nullptr);
    }
}
void Native::startGraphics() {
    KillTimer(window_,deviceTimer);
    if(gpu_||prepared_.valid()||initializer_.joinable())return;
    std::promise<DeviceInit> ready;
    prepared_=ready.get_future();
    initializer_=std::jthread([wnd=window_,software=options_.software,promise=std::move(ready)]() mutable {
        auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        try {promise.set_value(prepareGraphics(software));}
        catch(...){promise.set_exception(std::current_exception());}
        PostMessageW(wnd,WM_APP+8,0,0);
        if(SUCCEEDED(hr))CoUninitialize();
    });
    BOOL dark=TRUE;DwmSetWindowAttribute(window_,20,&dark,sizeof dark);
    MARGINS frame{0,0,1,0};DwmExtendFrameIntoClientArea(window_,&frame);
    DragAcceptFiles(window_,TRUE);
    SetWindowPos(window_,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
}
void Native::device(bool software) {
    if(gpu_) {
        ui_->invalidateDevice();
        gpu_.reset();
    }
    RECT r{};GetClientRect(window_,&r);
    frameWidth_=std::max(1L,r.right);frameHeight_=std::max(1L,r.bottom);
    if(prepared_.valid())gpu_=std::make_unique<Graphics>(window_,frameWidth_,frameHeight_,dpi_,prepared_.get());
    else gpu_=std::make_unique<Graphics>(window_,frameWidth_,frameHeight_,dpi_,software);
    gpu_->enableBackgroundUploads([this]{if(auto h=target_.load())PostMessageW(h,wakeMessage,0,0);});
}
void Native::timer() {
    if(!ui_||quit_)return;
    int ms=ui_->timer();
    if(ms)SetTimer(window_,workTimer,UINT(std::clamp(ms,10,5000)),nullptr);
    else KillTimer(window_,workTimer);
}
void Native::drawSoon(){
    if(quit_||!ui_)return;
    if(options_.test) {
        if(!redraw_) {redraw_=true;PostMessageW(window_,WM_APP+9,0,0);}
    }else InvalidateRect(window_,nullptr,FALSE);
}
void Native::draw(){
    if(!ui_ || quit_ || paintInProgress_ || IsIconic(window_))return;
    paintInProgress_=true;
    struct Reset {bool& b;~Reset(){b=false;}}reset{paintInProgress_};
    try {
        RECT r{};GetClientRect(window_,&r);
        if(!r.right||!r.bottom)return;
        ui_->tick();
        // Avoid a black intermediate frame on short cache misses. The workspace
        // has already revoked marking until the newly selected image is shown.
        if(gpu_ && firstPhoto_ && !model_->frame && model_->selected() && model_->issue.empty() &&
            !model_->state.grid && !model_->split() && !model_->state.help && !model_->state.searching &&
            frameWidth_==r.right && frameHeight_==r.bottom) {
            if(waitingFrame_==Clock::time_point{})waitingFrame_=Clock::now();
            if(Clock::now()-waitingFrame_<25ms) {
                SetTimer(window_,frameTimer,25,nullptr);return;
            }
        }
        if(waitingFrame_!=Clock::time_point{}){KillTimer(window_,frameTimer);waitingFrame_={};}
        auto first=[&]{
            if(!firstPhoto_ && model_->frame) {
                firstPhoto_=true;
                if(options_.firstPhoto)options_.firstPhoto(window_,*model_);
            }
        };
        if(!gpu_ && !initializer_.joinable()){
            trace(model_->frame?"picture":"empty");
            if(ui_->firstFrame(window_,r.right,r.bottom,dpi_/96))first();
            trace("blit");
            if(firstPhoto_ || (!model_->scanning&&!model_->selected()) || !model_->issue.empty())startGraphics();
            timer();return;
        }
        if(!gpu_ && prepared_.valid() && prepared_.wait_for(0ms)!=std::future_status::ready) {
            if(ui_->firstFrame(window_,r.right,r.bottom,dpi_/96))first();
            timer();return;
        }
        if(!gpu_) device(options_.software||recover_);
        gpu_->resize(r.right,r.bottom,dpi_);
        frameWidth_=r.right;frameHeight_=r.bottom;
        ui_->maximized=IsZoomed(window_)!=FALSE;
        ui_->tick();
        auto p=model_->display();
        std::wstring title=p?p->path.filename().native()+L"   ·   Alpha RAW Viewer":L"Alpha RAW Viewer";
        if(title!=caption_){SetWindowTextW(window_,title.c_str());caption_=title;}
        ui_->render(*gpu_);
        first();
        recoveryCount_=0;
        timer();
        if(options_.presented)options_.presented(window_,*model_,*ui_,*gpu_);
    }catch(const GraphicsFailure& e) {
        if(++recoveryCount_>2) {
            failure_=L"无法初始化图形设备\n"+wide(e.what());PostMessageW(window_,WM_CLOSE,0,0);return;
        }
        recover_=recoveryCount_>1;
        gpu_.reset();ui_->invalidateDevice();
        model_->feedback(recover_?L"已切换到软件渲染":L"正在恢复图形设备");
        drawSoon();
    }
}
void Native::updateDisplay() {
    auto screen=MonitorFromWindow(window_,MONITOR_DEFAULTTONEAREST);
    if(!ui_||screen==screen_)return;
    screen_=screen;
    MONITORINFOEXW info{};info.cbSize=sizeof(info);
    if(!GetMonitorInfoW(screen,&info))return;
    HDC dc=CreateDCW(L"DISPLAY",info.szDevice,nullptr,nullptr);
    if(!dc)return;
    wchar_t path[1024]{};DWORD n=DWORD(std::size(path));
    if(!GetICMProfileW(dc,&n,path))path[0]=0;
    DeleteDC(dc);
    if(ui_->profile==path)return;
    ui_->profile=path;ui_->monitor.reset();
    if(path[0]) {
        try{ui_->monitor=monitorTransform(path);}
        catch(const std::exception&){ui_->monitor.reset();}
    }
    drawSoon();
}
void Native::fullScreen() {
    if(!ui_->fullscreen) {
        GetWindowPlacement(window_,&saved_);
        normalStyle_=GetWindowLongPtrW(window_,GWL_STYLE);
        auto r=monitorRect(window_,false);
        ui_->fullscreen=true;
        SetWindowLongPtrW(window_,GWL_STYLE,(normalStyle_&~(WS_OVERLAPPEDWINDOW|WS_MAXIMIZE))|WS_POPUP);
        SetWindowPos(window_,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_FRAMECHANGED|SWP_NOOWNERZORDER);
    }else{
        ui_->fullscreen=false;
        SetWindowLongPtrW(window_,GWL_STYLE,normalStyle_);
        SetWindowPlacement(window_,&saved_);
        SetWindowPos(window_,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED|SWP_NOOWNERZORDER);
    }
}
void Native::close(const fs::path& updateDir) {
    if(quit_)return;
    if(model_&&!model_->marks.flush(true)) {
        if(!updateDir.empty())throw Problem("本地标记尚未保存，请解决缓存问题后再更新。");
        auto message=L"本地筛选缓存无法更新。\n"+model_->marks.problem()+L"\n\n退出后会从 XMP 重建缓存。仍要退出吗？";
        if(!options_.test && MessageBoxW(window_,message.c_str(),L"Alpha RAW Viewer",MB_ICONWARNING|MB_YESNO|MB_DEFBUTTON2)!=IDYES)
            return;
        if(options_.test)failure_=message;
    }
    if(!updateDir.empty()){
        model_->xmp.flush();
        update::launch(updateDir,edition_);
    }
    if(transfer_)transfer_->cancelled=true;
    quit_=true;
    target_=nullptr;
    ShowWindow(window_,SW_HIDE);
    if(model_)model_->shutdown();
    DestroyWindow(window_);
}
LRESULT Native::hitTest(POINT p) {
    ScreenToClient(window_,&p);
    RECT b{};GetClientRect(window_,&b);
    if(!IsZoomed(window_)&&(!ui_||!ui_->fullscreen)){
        int border=std::max(4,int(std::round(5*dpi_/96)));
        bool l=p.x<border,r=p.x>=b.right-border,t=p.y<border,d=p.y>=b.bottom-border;
        if(t&&l)return HTTOPLEFT;if(t&&r)return HTTOPRIGHT;
        if(d&&l)return HTBOTTOMLEFT;if(d&&r)return HTBOTTOMRIGHT;
        if(l)return HTLEFT;if(r)return HTRIGHT;if(t)return HTTOP;if(d)return HTBOTTOM;
    }
    if(!ui_||ui_->fullscreen||ui_->dragging()||ui_->menuOpen()||model_->state.help)return HTCLIENT;
    float x=p.x*96/dpi_,y=p.y*96/dpi_;
    if(y<ui_->layout.bar.h){
        auto h=ui_->at(x,y);
        if(!h)return HTCAPTION;
        if(h->action.id==Command::Maximize)return HTMAXBUTTON;
    }
    return HTCLIENT;
}
LRESULT CALLBACK Native::proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l) {
    Native* self=reinterpret_cast<Native*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE) {
        self=static_cast<Native*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        self->trace("nc");
        self->window_=hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
    }
    if(!self)return DefWindowProcW(hwnd,msg,w,l);
    try{return self->message(msg,w,l);}
    catch(const std::exception& e){
        if(msg==WM_CREATE){self->failure_=wide(e.what());return -1;}
        if(msg==WM_PAINT || msg==WM_APP+9) {
            self->failure_=wide(e.what());PostMessageW(hwnd,WM_CLOSE,0,0);
        }else if(self->model_){
            self->model_->feedback(wide(e.what()),3800);
            self->drawSoon();
        }
        return 0;
    }
}
LRESULT Native::message(UINT msg,WPARAM w,LPARAM l) {
    const auto hwnd=window_;
    switch(msg){
    case WM_NCCALCSIZE:
        if(!ui_)trace(w?"calc":"calc0");
        if(w) {
            if(IsZoomed(hwnd)&&(!ui_||!ui_->fullscreen))reinterpret_cast<NCCALCSIZE_PARAMS*>(l)->rgrc[0]=monitorRect(hwnd,true);
            return 0;
        }
        return 0;
    case WM_NCHITTEST:return hitTest({GET_X_LPARAM(l),GET_Y_LPARAM(l)});
    case WM_GETMINMAXINFO:{
        auto limits=reinterpret_cast<MINMAXINFO*>(l);
        auto area=monitorRect(hwnd,true);
        auto dpi=GetDpiForWindow(hwnd);
        limits->ptMinTrackSize={std::min<LONG>(area.right-area.left,MulDiv(900,dpi,96)),
            std::min<LONG>(area.bottom-area.top,MulDiv(580,dpi,96))};return 0;
    }
    case WM_CREATE:initialize();return 0;
    case WM_CLOSE:close();return 0;
    case WM_ERASEBKGND:return 1;
    case WM_DESTROY:PostQuitMessage(0);return 0;
    case WM_NCDESTROY:SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);break;
    case WM_PAINT:{
        PAINTSTRUCT ps{};BeginPaint(hwnd,&ps);EndPaint(hwnd,&ps);
        if(!options_.test)draw();return 0;
    }
    case WM_APP+8:drawSoon();return 0;
    case WM_APP+9:if(options_.test) {redraw_=false;draw();}return 0;
    case WM_SIZE:if(w!=SIZE_MINIMIZED)drawSoon();return 0;
    case WM_DPICHANGED:{
        dpi_=float(HIWORD(w));
        auto r=reinterpret_cast<RECT*>(l);
        SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);
        drawSoon();return 0;
    }
    case WM_DISPLAYCHANGE:case WM_SETTINGCHANGE:screen_=nullptr;[[fallthrough]];
    case WM_MOVE:
        if(ui_&&MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST)!=screen_)SetTimer(hwnd,monitorTimer,180,nullptr);
        break;
    case WM_QUERYENDSESSION:
        if(model_)model_->xmp.flush();
        return !model_||model_->marks.flush(true);
    case WM_ENDSESSION:if(w)close();return 0;
    default:break;
    }
    if(!ui_||quit_)return DefWindowProcW(hwnd,msg,w,l);
    auto& view=*ui_;
    float x=GET_X_LPARAM(l)*96.f/dpi_,y=GET_Y_LPARAM(l)*96.f/dpi_;
    switch(msg) {
    case WM_COPYDATA:{
        auto d=reinterpret_cast<COPYDATASTRUCT*>(l);
        if(!d||d->dwData!=fileMessage||d->cbData<2||d->cbData>65536||d->cbData%2||!d->lpData)return FALSE;
        auto text=static_cast<const wchar_t*>(d->lpData);
        if(text[d->cbData/2-1])return FALSE;
        if(*text)open(std::wstring(text,d->cbData/2-1));
        return TRUE;
    }
    case WM_DROPFILES:{
        HDROP drop=reinterpret_cast<HDROP>(w);
        UINT size=DragQueryFileW(drop,0,nullptr,0);
        std::wstring file(size+1,L'\0');
        auto n=DragQueryFileW(drop,0,file.data(),size+1);
        DragFinish(drop);file.resize(n);
        open(file);return 0;
    }
    case WM_TIMER:
        KillTimer(hwnd,w);
        if(w==autoTimer){checkUpdate(false);return 0;}
        if(w==updateTimer){pollUpdate();return 0;}
        if(w==guardTimer&&options_.test){failure_=L"原生窗口测试超时";close();return 0;}
        if(w==deviceTimer){startGraphics();return 0;}
        if(w==frameTimer){drawSoon();return 0;}
        if(w==monitorTimer)updateDisplay();
        else if(w==workTimer) {if(view.tick(gpu_.get()))drawSoon();timer();}
        return 0;
    case wakeMessage:
        if(view.tick())drawSoon();
        timer();return 0;
    case WM_NCLBUTTONDBLCLK:
        if(w==HTCAPTION){
            command({Command::Maximize});
            return 0;
        }
        [[fallthrough]];
    case WM_NCLBUTTONDOWN:case WM_NCLBUTTONUP:
        // HTMAXBUTTON enables Windows' Snap flyout. Our caption is entirely
        // custom, so route the actual click through the normal capture path.
        // While captured Windows usually sends a client WM_LBUTTONUP.
        if(w==HTMAXBUTTON){
            POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            ScreenToClient(hwnd,&p);
            if(msg!=WM_NCLBUTTONUP || GetCapture()==hwnd)
                return SendMessageW(hwnd,msg==WM_NCLBUTTONUP?WM_LBUTTONUP:WM_LBUTTONDOWN,
                    msg==WM_NCLBUTTONUP?0:MK_LBUTTON,MAKELPARAM(p.x,p.y));
            return 0;
        }
        break;
    case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:case WM_MBUTTONDOWN:case WM_MBUTTONDBLCLK:
        // Only the button that started the gesture may move or finish it.
        if(heldButton_)return 0;
        SetFocus(hwnd);SetCapture(hwnd);
        heldButton_=(msg==WM_MBUTTONDOWN || msg==WM_MBUTTONDBLCLK)?MK_MBUTTON:MK_LBUTTON;
        view.capsState(!options_.test&&(GetKeyState(VK_CAPITAL)&1)!=0);
        view.press(x,y,msg==WM_LBUTTONDBLCLK,heldButton_==MK_MBUTTON,
            (w&MK_SHIFT)!=0||(model_->state.classic&&model_->quickCrop()&&pressed(VK_MENU)),(w&MK_CONTROL)!=0);
        drawSoon();return 0;
    case WM_MBUTTONUP:case WM_LBUTTONUP:
        if(heldButton_!=unsigned(msg==WM_MBUTTONUP?MK_MBUTTON:MK_LBUTTON))return 0;
        heldButton_=0;
        view.release(x,y,(w&MK_SHIFT)!=0||(model_->state.classic&&model_->quickCrop()&&pressed(VK_MENU)));
        if(GetCapture()==hwnd)ReleaseCapture();
        drawSoon();return 0;
    case WM_RBUTTONUP:if(!heldButton_){view.right(x,y);drawSoon();}return 0;
    case WM_NCMOUSEMOVE: {
        POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ScreenToClient(hwnd,&p);
        if(view.pointer(p.x*96.f/dpi_,p.y*96.f/dpi_,false))drawSoon();
        break;
    }
    case WM_MOUSEMOVE:
        if(!tracking_) {
            TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT),TME_LEAVE,hwnd,0};
            tracking_=TrackMouseEvent(&track)!=FALSE;
        }
        if(view.pointer(x,y,(w&heldButton_)!=0,
            (w&MK_SHIFT)!=0||(model_->state.classic&&model_->quickCrop()&&pressed(VK_MENU))))drawSoon();
        return 0;
    case WM_MOUSELEAVE:tracking_=false;if(view.pointer(-100,-100,false))drawSoon();return 0;
    case WM_MOUSEWHEEL:{
        POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ScreenToClient(hwnd,&p);
        view.wheel(p.x*96.f/dpi_,p.y*96.f/dpi_,float(GET_WHEEL_DELTA_WPARAM(w))/WHEEL_DELTA,(w&MK_CONTROL)!=0,(w&MK_SHIFT)!=0);
        drawSoon();return 0;
    }
    case WM_SETCURSOR:
        if(LOWORD(l)==HTCLIENT){
            POINT p{};GetCursorPos(&p);ScreenToClient(hwnd,&p);
            x=p.x*96.f/dpi_;y=p.y*96.f/dpi_;
            auto hit=view.at(x,y);
            LPCWSTR cursor=IDC_ARROW;
            if(view.resizingBar())cursor=IDC_SIZENS;
            else if(hit&&(hit->action.id==Command::Search || hit->action.id==Command::RatioField || hit->action.id==Command::PanelEdit))cursor=IDC_IBEAM;
            else if(view.handCursor(x,y))cursor=IDC_HAND;
            else if(!hit)cursor=view.regionCursor(x,y);
            SetCursor(LoadCursorW(nullptr,cursor));return TRUE;
        }
        break;
    case WM_CANCELMODE:
        view.dismissMainMenu();
        if(GetCapture()==hwnd)ReleaseCapture();
        [[fallthrough]];
    case WM_CAPTURECHANGED:
        heldButton_=0;
        view.cancelDrag();drawSoon();return 0;
    case WM_SETFOCUS:
        view.capsState(!options_.test&&(GetKeyState(VK_CAPITAL)&1)!=0);drawSoon();return 0;
    case WM_KILLFOCUS:
        heldArrow_=heldButton_=0;
        if(GetCapture()==hwnd)ReleaseCapture();
        view.cancelDrag();view.dismissCropMenu();view.dismissFolderMenu();view.dismissMainMenu();
        if(model_->state.compare)view.action({Command::Compare});
        drawSoon();return 0;
    case WM_SYSKEYDOWN:
        if(w!=VK_F10||pressed(VK_MENU))break;
        [[fallthrough]];
    case WM_KEYDOWN:{
        int before=model_->index();
        bool repeat=(l&(1u<<30))!=0;
        if(view.key(unsigned(w),pressed(VK_CONTROL),pressed(VK_SHIFT),repeat,pressed(VK_MENU),
                    !options_.test&&(GetKeyState(VK_CAPITAL)&1)!=0)) {
            if(repeat && (w==VK_LEFT||w==VK_RIGHT) && model_->index()!=before)heldArrow_=unsigned(w);
            drawSoon();return 0;
        }
        break;
    }
    case WM_KEYUP:
        // Releasing a held arrow gives a precise stop signal. Separate taps
        // and the mouse wheel still use the repeat-interval timer.
        if(heldArrow_ && w==heldArrow_){
            heldArrow_=0;
            if(model_->rapidNavigation() && (model_->state.zoom>0 || model_->developing())){
                model_->askFull();drawSoon();
            }
            return 0;
        }
        if((w==VK_SHIFT || w==VK_LSHIFT || w==VK_RSHIFT) && view.modifier(false)){drawSoon();return 0;}
        if(w==VK_OEM_5 && !model_->state.classic && model_->state.compare){view.action({Command::Compare});drawSoon();return 0;}break;
    case WM_CHAR:
        if((model_->state.searching || view.ratioOpen() || view.organizing()) && w>=32 && w!=127 && !pressed(VK_CONTROL)) {
            wchar_t ch=wchar_t(w);view.input(std::wstring_view(&ch,1));drawSoon();
        }
        return 0;
    case WM_IME_STARTCOMPOSITION:if(model_->state.searching || view.organizing())ime();break;
    case WM_IME_COMPOSITION:
        if((model_->state.searching || view.ratioOpen() || view.organizing()) && (l&GCS_RESULTSTR)){
            HIMC ctx=ImmGetContext(hwnd);
            if(ctx) {
                LONG n=ImmGetCompositionStringW(ctx,GCS_RESULTSTR,nullptr,0);
                if(n>0&&n<=65536) {
                    std::wstring result(n/2,L'\0');
                    if(ImmGetCompositionStringW(ctx,GCS_RESULTSTR,result.data(),n)==n)view.input(result);
                }
                ImmReleaseContext(hwnd,ctx);drawSoon();return 0;
            }
        }
        break;
    case WM_DEVICECHANGE:
        if(model_->source==Source::Library && !model_->scanning && (w==0x8000||w==0x8004))
            view.action({Command::Refresh});
        break;
    default:break;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}
int Native::run() {
    trace("run");
    // Catalog setup and the first embedded JPEG run while Windows builds
    // the non-client area. No HWND is accessed from the worker.
    starting_=std::async(std::launch::async,[this]{
        auto model=std::make_unique<Workspace>(options_.data,[this]{
            if(auto hwnd=target_.load())PostMessageW(hwnd,wakeMessage,0,0);
        });
        if(!options_.request.location.empty()||options_.request.source==Source::Library)
            model->open(options_.request);
        return model;
    });
    trace("launch");
    WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
    wc.style=CS_DBLCLKS;wc.lpfnWndProc=proc;wc.hInstance=options_.instance;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hIcon=LoadIconW(options_.instance,MAKEINTRESOURCEW(101));
    if(!wc.hIcon)wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
    wc.hIconSm=wc.hIcon;
    wc.lpszClassName=options_.test?L"AlphaRawViewer.Test.1":className;
    if(!RegisterClassExW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)throw Problem("注册窗口失败");
    trace("class");
    RECT r{};SystemParametersInfoW(SPI_GETWORKAREA,0,&r,0);
    UINT dpi=GetDpiForSystem();
    int w=std::min<int>(r.right-r.left,MulDiv(1520,dpi,96));
    int h=std::min<int>(r.bottom-r.top,MulDiv(960,dpi,96));
    if(options_.test){w=1366;h=768;}
    trace("rect");
    auto window=CreateWindowExW(0,wc.lpszClassName,L"Alpha RAW Viewer",
        WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,r.left+(r.right-r.left-w)/2,r.top+(r.bottom-r.top-h)/2,
        w,h,nullptr,nullptr,wc.hInstance,this);
    if(!window)throw Problem(failure_.empty()?utf8(errorText(GetLastError())):utf8(failure_));
    trace("created");
    if(!options_.test)ShowWindow(window,options_.show);
    trace("shown");
    drawSoon();
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0) {
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    if(!failure_.empty())throw Problem(utf8(failure_));
    return int(msg.wParam);
}
int runWindow(Launch launch){
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    Native app(std::move(launch));return app.run();
}
} // namespace c2
