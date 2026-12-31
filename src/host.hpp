#pragma once
#include "ui.hpp"
#include "update.hpp"
#include <future>

namespace c2 {
inline constexpr wchar_t className[]=L"AlphaRawViewer.Main.1";
inline constexpr UINT wakeMessage=WM_APP+5;
inline constexpr ULONG_PTR fileMessage=0x43325256;
struct Launch {
    HINSTANCE instance=nullptr;
    fs::path data;
    Browse request;
    int show=SW_SHOWNORMAL;
    bool software=false;
    // The integration harness uses the same native dispatcher and swap chain.
    bool test=false;
    std::function<void(const char*)> trace;
    std::function<void(HWND,const Workspace&)> firstPhoto;
    std::function<void(HWND,Workspace&,PhotoView&,Graphics&)> presented;
};
int runWindow(Launch launch);
bool passFile(const fs::path& file);

class Native {
    Launch options_;
    HWND window_=nullptr;
    std::atomic<HWND> target_{nullptr};
    std::future<std::unique_ptr<Workspace>> starting_;
    HMONITOR screen_=nullptr;
    WINDOWPLACEMENT saved_{sizeof(WINDOWPLACEMENT)};
    LONG_PTR normalStyle_=WS_OVERLAPPEDWINDOW;
    std::unique_ptr<Graphics> gpu_;
    std::unique_ptr<Workspace> model_;
    std::unique_ptr<PhotoView> ui_;
    std::future<DeviceInit> prepared_;
    std::jthread initializer_;
    bool firstPhoto_=false;
    Clock::time_point waitingFrame_{};
    float dpi_=96;
    bool tracking_=false,quit_=false,redraw_=false,recover_=false,paintInProgress_=false;
    unsigned heldArrow_=0,heldButton_=0;
    std::wstring caption_,failure_;
    unsigned recoveryCount_=0;
    int frameWidth_=0,frameHeight_=0;
    void trace(const char* event) const {if(options_.trace)options_.trace(event);}
    void initialize();
    void startGraphics();
    void draw();
    void device(bool software);
    void drawSoon();
    void timer();
    void updateDisplay();
    void fullScreen();
    void command(Action);
    void open(const fs::path&);
    fs::path choose(Command kind,const fs::path& start={});
    static constexpr UINT autoTimer=6,updateTimer=7;
    update::Preferences updates_;
    struct Transfer {std::atomic<bool> cancelled=false;std::atomic<int> percent=0;};
    std::shared_ptr<Transfer> transfer_;
    std::future<update::Release> checking_;
    std::future<fs::path> downloading_;
    update::Mode edition_=update::Mode::Portable;
    bool manual_=false;
    void toggleUpdate();
    void checkUpdate(bool manual);
    void pollUpdate();
    void close(const fs::path& updateDir={});
    void ime();
    LRESULT hitTest(POINT);
    LRESULT message(UINT,WPARAM,LPARAM);
    static LRESULT CALLBACK proc(HWND,UINT,WPARAM,LPARAM);
public:
    explicit Native(Launch request):options_(std::move(request)){}
    int run();
};
} // namespace c2
