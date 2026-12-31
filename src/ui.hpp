#pragma once
#include "graphics.hpp"
#include "workspace.hpp"

namespace c2 {
namespace theme {
constexpr Ink canvas=0x090b0e, top=0x12151a, panel=0x15181e, control=0x1d222b, hover=0x252c38,
    active=0x26354d, border=0x2a303b, high=0xe6eaf0, mid=0x9faabd, low=0x778396, green=0x43d38b,
    red=0xf06a70, amber=0xf4bb52, blue=0x5798ff, accent=0x96c0ff, purple=0xad85ff, black=0x080a0d;
constexpr std::array<Ink,6> labels{low,0xe75d60,0xe6b03c,0x43bd83,0x5798ff,0xa47be9};
struct FlagOption {
    int value;
    std::wstring_view label,key,tip,filterTip;
    Ink tint,background;
};
constexpr FlagOption flagOptions[]{
    { 1,L"留用",  L"P",L"留用照片   P",L"筛选留用照片 · 可多选，再次单击取消",green,0x18342b},
    { 0,L"无旗标",L"U",L"清除旗标   U   ·   保留星级和颜色",L"筛选无旗标照片 · 可多选，再次单击取消",mid,active},
    {-1,L"排除",  L"X",L"标为排除   X   ·   保留原片",L"筛选已排除的照片 · 可多选，再次单击取消",red,0x432329}
};
inline Box inset(Box r,float dx,float dy){return {r.x+dx,r.y+dy,r.w-dx*2,r.h-dy*2};}
inline Box inset(Box r,float size){return inset(r,size,size);}
inline Box intersection(Box a,Box b){
    auto x=std::max(a.x,b.x),y=std::max(a.y,b.y);
    return {x,y,std::min(a.x+a.w,b.x+b.w)-x,std::min(a.y+a.h,b.y+b.h)-y};
}
}
enum class Icon {
    None,Logo,Menu,Folder,OpenFolder,Photo,Refresh,Grid,Single,Split,Survey,Info,Strip,Crop,CropFrame,Move,Focus,Lock,Unlock,Help,
    Minimize,Maximize,Restore,Close,Down,Up,Left,Right,Check,Unchecked,Star,Search,Undo,Redo,Pin,Sort,Disk,Plus,Less,More,Flip
};
struct Hit {
    Box box;
    Action action;
    std::wstring tip;
    bool enabled=true;
};
struct Layout {
    Box all,bar,tools,canvas,sidebar,filters,film,bottom,image,previewGap,angleTag;
    // image contains the levelled canvas, photo is the actual rotated source.
    RegionFrame photo{{},0};
    Box region(Box normalized) const;
    Box viewport,otherViewport,otherImage,gridBar;
    float titleH=38,pad=12,tileW=120,tileH=80,colW=0,rowH=0,gridMax=0,captionH=0;
    bool narrowDetails=false;
    int columns=1,first=0,last=-1,filmFirst=-1,filmLast=-1;
    bool compactSize=false,big=false;
    void arrange(Box bounds,const Workspace& model,float gridSize);
};

class PhotoView {
    Workspace& m;
    Graphics* gr_=nullptr;
    float scale_=1;
    Graphics& g(){return *gr_;}
    std::vector<Hit> hits_;
    float px_=-100,py_=-100;
    float scroll_=0,scrollMax_=0,gridScroll_=0,gridSize_=194;
    int stripStart_=0,lastIndex_=-1,previousCount_=0,histMode_=0;
    bool lastGrid_=false;
    enum class Drag { Idle, Roi, MiddlePress, Pan, Scroll, GridScroll };
    Drag drag_=Drag::Idle;
    Action down_{};
    float startX_=0,startY_=0,startCX_=0,startCY_=0;
    RegionDrag regionDrag_{};
    std::string regionPhoto_;
    uint64_t regionGeometry_=0;
    bool symmetric_=false;
    struct CropPopup {
        Command menu=Command::None;
        bool open() const {return menu!=Command::None;}
        bool all=true;
        int guideRow=-1;
        int field=-1,caret=0;
        Box bounds{};
        std::array<std::wstring,2> text;
        std::optional<Aspect> parsed() const {return parseRatio(text[0],text[1]);}
    } cropPopup_;
    struct FolderPopup {
        // Freeze the displayed order while a background scan finishes.
        std::vector<RecentFolder> folders;
        int focus=-1;
        Box bounds{};
    };
    std::optional<FolderPopup> folderPopup_;
    struct MainMenu {
        int page=-1;
        Command focus=Command::None;
        Box bounds{};
        bool atPointer=false;
    } menu_;
    struct MenuRow {
        Command id;
        std::wstring_view label;
        Icon glyph=Icon::None;
        bool enabled=true,checked=false;
    };
    std::vector<MenuRow> menuRows() const;
    void drawMainMenu();
    void menuKey(unsigned key,bool shift,bool repeat);
    void popupSurface(Box bounds);
    void menuRow(Box,Action,Icon,std::wstring_view,bool enabled,Ink tint,bool checked=false,bool focused=false);
    void drawFolderMenu();
    void folderKey(unsigned key);
    struct OrganizePanel {
        Command mode=Command::None;
        int pos=-1,caret=0;
        size_t selected=0,groupSize=0;
        std::string groupKey;
        bool wholeGroup=false;
        bool select=true;
        StackMode stackMode=StackMode::Burst;
        int stackInterval=0;
        bool edited=false;
        std::wstring text,error;
        PhotoPtr photo;
        std::optional<MovePlan> plan;
        bool occupied=false;
        bool copied=false;
        float x=0,y=0;
        Box bounds{};
    } panel_;
    void drawOrganize();
    int helpPage_=0,infoLast_=1;
    bool autoAdvance_=false;
    Command returnView_=Command::None;
    int returnOther_=-1;
    bool returnLeft_=false;
    PhotoPtr returnFixed_;
    void screen(Command);
    void drawSurvey(bool images);
    void drawInfo();
    void dimSurroundings();
    void classicHelp(Box);
    bool classicKey(unsigned,bool,bool,bool,bool);
    void organizeAction(Action);
    void panelInput(std::wstring_view);
    void verifyMoveName();
    bool panelKey(unsigned,bool,bool);
    uint64_t histRevision_=1,histFrame_=0,histGrade_=0;
    int histStep_=1;
    Box histArea_{};
    Projection histProjection_;
    std::optional<Histogram> hist_;
    bool histWaiting_=false,hoverReady_=false;
    Clock::time_point tipTime_{};
    struct Reclaim {
        Clock::time_point at{};
        bool started=false;
    } idleTrim_,gridTrim_;
    void reclaim(Graphics&,bool keepThumbs);
    std::wstring searchInput_;
    bool selectAll_=false;
    int caret_=0;
    void arrange();
    void updateImage();
    void plot(int mode,Box r);
    void updateHistogram(bool wait);
    void hit(Box,Action,std::wstring_view tip={},bool enabled=true);
    bool hot(Action) const;
    void icon(Icon name,float x,float y,float size,Ink color,float alpha=1,bool filled=false);
    void keycap(Box box,std::wstring_view key,float alpha=1);
    void button(Box,Action,std::wstring_view label,Icon icon=Icon::None,bool active=false,bool enabled=true,
        std::wstring_view tip={},Ink tint=theme::accent,float font=12,bool quiet=false);
    void segmentedPair(Box,Action,Action,std::wstring_view left,std::wstring_view right,
        bool activeL,bool activeR,bool enL=true,bool enR=true,
        std::wstring_view hintL={},std::wstring_view hintR={},Icon i=Icon::None,Icon j=Icon::None);
    void toggleSwitch(Box,Action,std::wstring_view label,bool on,bool enabled=true,
        std::wstring_view tip={},Align align=Align::Middle);
    void header();
    void empty();
    void overlay();
    void splitOverlay();
    void drawFocus(Box f,Box r,const PhotoPtr& photo);
    Box focusFrame(bool other=false) const;
    void regionControls();
    void drawRegion(Box focus);
    void drawRatioMenu();
    void drawGuideMenu();
    void ratioField(int index);
    void ratioAction(Action);
    void ratioInput(std::wstring_view);
    bool ratioKey(unsigned key,bool ctrl,bool shift);
    Grip gripAt(float x,float y) const;
    bool sameRegionPhoto() const;
    void filmstrip(bool grid);
    void filterBar();
    void footer();
    void sidebar();
    void infoPanel(Box r);
    void markPanel(Box r);
    void tonePanel(Box r);
    void metaPanel(Box r);
    void drawHelp();
    void previewTip(const Hit& hit);
    void drawTip();
    void tile(int pos,Box r,bool grid);
    void visibility(bool force=false);
    void editQuery();
    void startSearch();
    void zoom(float sx,float sy,float target);
    void showHint();
public:
    Layout layout;
    bool maximized=false,fullscreen=false,autoUpdate=true,downloading=false;
    CubePtr monitor;
    std::wstring profile;
    std::function<void(Action)> external;
    std::function<fs::path(const fs::path&)> pickMoveFolder;
    explicit PhotoView(Workspace& model):m(model){}
    void render(Graphics&,bool sync=false);
    bool firstFrame(HWND,int width,int height,float scale);
    void invalidateDevice();
    void action(Action);
    std::optional<Hit> at(float x,float y) const;
    std::optional<Hit> find(Action) const;
    bool pointer(float x,float y,bool left,bool shift=false);
    bool press(float x,float y,bool doubleClick=false,bool middle=false,bool shift=false,bool ctrl=false);
    bool organizing() const {return panel_.mode!=Command::None;}
    std::wstring targetPath() const;
    bool release(float x,float y,bool shift=false);
    bool modifier(bool shift);
    bool ratioOpen() const {return cropPopup_.menu==Command::RatioMenu;}
    void dismissCropMenu() {cropPopup_.menu=Command::None;}
    void dismissFolderMenu() {folderPopup_.reset();}
    bool menuOpen() const {return menu_.page>=0;}
    void dismissMainMenu() {menu_={};}
    LPCWSTR regionCursor(float x,float y) const;
    void cancelDrag();
    void right(float x,float y);
    void wheel(float x,float y,float delta,bool control,bool shift=false);
    bool key(unsigned key,bool ctrl,bool shift,bool repeated=false,bool alt=false,bool caps=false);
    void capsState(bool enabled){autoAdvance_=m.state.classic&&enabled;}
    void input(std::wstring_view);
    bool tick(Graphics* timerDevice=nullptr);
    int timer() const;
    bool dragging() const {return drag_!=Drag::Idle;}
    bool resizingBar() const {return drag_==Drag::Scroll;}
    bool handCursor(float x,float y) const;
    const auto& hits() const {return hits_;}
    const auto& histogram() const {return hist_;}
    const auto& query() const {return searchInput_;}
    float scrollMax() const {return scrollMax_;}
    void resetPosition();
};
} // namespace c2
