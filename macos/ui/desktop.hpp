#pragma once
#include "browser.hpp"
#include "selection.hpp"
#include "color.hpp"

// No AppKit, Win32 or GPU types in this layer. A host adapts the model,
// supplies the painter and dispatches the resulting Command hit regions.
namespace desktop {
using namespace c2;
using Ink=uint32_t;
struct Vec {float x,y;};
struct Workspace;
#include "release_types.inc"

struct Graphics {
    virtual ~Graphics()=default;
    // The default measurement pass gathers the same hit regions without
    // allocating a bitmap or touching a drawable.
    virtual void clip(Box){}
    virtual void unclip(){}
    virtual void fill(Box,Ink,float radius=0,float alpha=1){}
    virtual void stroke(Box,Ink,float width=1,float radius=0,float alpha=1){}
    virtual void line(float,float,float,float,Ink,float width=1,float alpha=1){}
    virtual void circle(float,float,float,Ink,float width=0,float alpha=1){}
    virtual void path(std::span<const Vec>,Ink,float width=0,float alpha=1,bool closed=false){}
    virtual void text(std::wstring_view,Box,float,Ink,Align=Align::Left,bool strong=false,float alpha=1){}
    virtual void thumb(const FramePtr&,Box,float){}
};

struct Workspace {
    alpha::Browser& browser;
    ViewState state;
    struct Location {fs::path location;bool includeSubfolders=false;} browse;
    enum class Source {Folder,Jpeg,Library};
    Source source=Source::Folder;
    struct Filter : alpha::Filter {
        bool flagSelected(int value) const{return selected(value);}
    } filter;
    struct {std::array<std::wstring,6> names;} labels;
    struct Marks {
        const alpha::Browser& browser;
        Mark get(const Photo& p) const;
    } marks;
    struct Item {PhotoPtr photo;std::wstring_view companion;};
    FramePtr frame,otherFrame;
    std::wstring issue,otherIssue,notice,failure,warning;
    struct Recent {fs::path path;};
    std::vector<Recent> recent;
    const auto& recentFolders() const{return recent;}
    bool interrupted=false;
    bool canToggleSubfolders() const{return false;}
    int skipped=0;
    size_t pending=0;
    bool scanning=false,metal=true,fullScreen=false,inspecting=false;
    explicit Workspace(alpha::Browser& b):browser(b),marks{b}{}
    void sync();
    int count() const{return browser.count();}
    int index() const{return browser.index();}
    int total() const{return browser.total();}
    bool split() const{return browser.split();}
    bool activeLeft() const{return browser.activeLeft();}
    const Photo* selected() const{return primary().get();}
    PhotoPtr primary() const{return browser.current();}
    PhotoPtr display() const{return browser.display();}
    int otherIndex() const{return browser.other();}
    PhotoPtr otherPhoto() const{return browser.at(otherIndex());}
    bool hasPair() const{return browser.paired(primary());}
    bool pairedView() const{return browser.showingJpeg();}
    bool raw() const{return primary()&&primary()->meta.raw;}
    bool quickCrop() const{return false;}
    bool canUseLocalHistogram() const{return false;}
    bool developing() const{return browser.wantsRaw();}
    bool developing(const PhotoPtr& p) const;
    bool editable() const{return !scanning && browser.canEdit() && (frame || browser.batch());}
    bool deselected() const{return !browser.selectedCount();}
    int pickedCount() const{return browser.selectedCount()>1?browser.selectedCount():0;}
    bool picked(int i) const{return pickedCount() && browser.picked(i);}
    bool batchMarks() const{return browser.batch();}
    Mark mark() const{return primary()?marks.get(*primary()):Mark{};}
    Mark commonMark() const{return browser.commonMark();}
    bool ratingProblem(int pos) const{return !browser.review(browser.at(pos)).problem.empty();}
    const alpha::Tags& metadata(const Photo& p) const{return browser.record(&p).tags;}
    std::optional<Item> item(int i) const;
    // Remember only the missing cells of the last visible page. Background
    // prefetches for other photographs have no effect on the drawn UI.
    std::array<std::vector<int>,2> pendingCells;
    bool paintingStrip=false;
    void beginCells(bool strip){paintingStrip=strip;pendingCells[strip].clear();}
    FramePtr thumb(int pos){
        auto t=browser.images.get(browser.at(pos),Quality::Thumb).frame;
        if(!t)pendingCells[paintingStrip].push_back(pos);
        return t;
    }
    bool thumbnailReady(){
        for(auto& list:pendingCells)for(int pos:list)
            if(browser.images.get(browser.at(pos),Quality::Thumb).frame)return true;
        return false;
    }
    const Meta& displayMeta(bool& fromRaw) const;
    std::optional<Box> focus(bool other=false) const;
    const fs::path& currentFolder() const{return browse.location;}
    std::wstring modeLabel() const;
    bool canUndo() const{return browser.canUndo(false);}
    bool canRedo() const{return browser.canUndo(true);}
    const wchar_t* historyHint(bool redo) const{
        if(browser.navigationStep(redo))return redo?L"前进到下一张访问的照片   ⇧⌘Z":L"返回之前浏览的照片   ⌘Z";
        if(!browser.canUndo(redo))return redo?L"前进   ⇧⌘Z":L"后退   ⌘Z";
        return redo?L"重做选片标记   ⇧⌘Z":L"撤销选片标记   ⌘Z";
    }
    bool adjusted() const{return state.hasGrade();}
    std::wstring gradeLabel() const;
    CubePtr grade(bool peer=false) const;
    void changeGrade(int look,int preset,CubePtr lut={},std::wstring name={});
};

class PhotoView {
    Graphics* painter_=nullptr;
    Graphics& g(){return *painter_;}
    std::vector<Hit> hits_,partialHits_;
    float px_=-1,py_=-1,gridScroll_=0,scroll_=0,scrollMax_=0;
    Action down_{};
    enum class Drag {Idle,GridScroll};
    Drag drag_=Drag::Idle;
    struct {Command mode=Command::None;} panel_;
    std::optional<fs::path> folderPopup_;
    const Histogram* hist_=nullptr;
    int histMode_=0;
    bool menuOpen() const{return panel_.mode==Command::Menu;}
    bool available(Action a) const;
    float windowTools(Box,float);
    float previewTools(Box);
    void pauseButton(Box);
    void status(Box,float);
    void hit(Box,Action,std::wstring_view tip={},bool enabled=true);
    bool hot(Action) const;
    void keycap(Box,std::wstring_view,float=1);
    void button(Box,Action,std::wstring_view,Icon=Icon::None,bool=false,bool=true,
                std::wstring_view={},Ink=theme::accent,float=12,bool=false);
    void segmentedPair(Box,Action,Action,std::wstring_view,std::wstring_view,
                       bool,bool,bool=true,bool=true,std::wstring_view={},std::wstring_view={},
                       Icon=Icon::None,Icon=Icon::None);
    void toggleSwitch(Box,Action,std::wstring_view,bool,bool=true,std::wstring_view={},Align=Align::Middle);
    void header();
    void regionControls();
    void empty();
    void welcomeActions(Box);
    Box focusFrame(bool) const;
    void drawFocus(Box,Box,const PhotoPtr&);
    void splitOverlay();
    void tile(int,Box,bool);
    void filmstrip(bool);
    void sidebar();
    void infoPanel(Box);
    void markPanel(Box);
    void tonePanel(Box);
    void metaPanel(Box);
    void plot(int,Box);
    void filterBar();
    void footer();
public:
    Workspace m;
    Layout layout;
    explicit PhotoView(alpha::Browser& b):m(b){}
    void arrange(float w,float h,bool panel,bool film,bool bar);
    void draw(Graphics& graphics,const Histogram* stats,Box dirty);
    void measure();
    void pointer(float x,float y,bool down=false);
    void scroll(float delta){scroll_=std::clamp(scroll_+delta,0.f,scrollMax_);}
    float scrollMax() const{return scrollMax_;}
    float offset() const{return scroll_;}
    void setDragging(bool on){drag_=on?Drag::GridScroll:Drag::Idle;}
    void channel(){histMode_=(histMode_+1)%5;}
    int channelIndex() const{return histMode_;}
    void menu(Command page);
    const auto& hits() const{return hits_;}
    const Hit* at(float x,float y) const;
    void icon(Icon,float,float,float,Ink,float=1,bool=false);
    void arrow(Graphics&,Box,bool left,bool hot);
    void focusOverlay(Graphics&,Box image,Box area,bool peer);
};
} // namespace desktop
