#pragma once
#include "loader.hpp"
#include "ratings.hpp"
#include <deque>

namespace alpha {
using namespace c2;

// Logical points, top-left origin. A 1:1 zoom maps one photo pixel to one
// display pixel even if a smaller preview is still supplying the texture.
struct Viewport {
    double w=0,h=0,scale=1;
    int pixelsW=0,pixelsH=0;
    double zoom=0,cx=.5,cy=.5;
    // AppKit places split surfaces just inside the active outline. The
    // release projection already includes that border in its fit margins.
    double surfaceInset=0,peerWidth=0;
    void fit(){zoom=0;cx=cy=.5;}
    bool ready() const {return w>16 && h>10 && pixelsW>0 && pixelsH>0;}
    double fitZoom() const;
    Box rect() const;
    void actual(double x,double y);
    void magnify(double x,double y,double factor);
    void pan(double dx,double dy);
};

// Grid coordinates are relative to the canvas, in logical points.
struct GridLayout {
    double width=0,height=0,size=194,pad=12,col=204,row=170,caption=23,scroll=0,limit=0;
    int columns=1,style=1,count=0;
    double hostPad=0; // supplied by the shared whole-window layout
    void arrange(double w,double h,int n);
    void reveal(int index);
    int first() const;
    int end() const; // exclusive
    int hit(double x,double y) const;
    Box tile(int index) const;
    Box thumb() const;
};
enum class Mode {Single,Grid,Pair};
enum class Pick {Toggle,Range,AddRange,Extend,All,None,Only,Flagged,KeepFlagged};

class Browser {
    std::vector<PhotoPtr> all_,items_;
    std::unordered_map<const Photo*,Review> reviews_;
    std::unordered_map<const Photo*,PhotoPtr> companions_;
    PhotoPtr jpeg_;
    fs::path refreshPath_;
    bool refreshJpeg_=false;
    // Browser-only steps retain a photo identity, not a potentially stale
    // sorted index. They never enter the XMP writer.
    struct Position {
        PhotoPtr photo,peer;
        Mode mode;
        bool left,jpeg;
        double zoom,cx,cy;
    };
    struct Step {
        Changes mark;
        Position before{},after{};
    };
    std::deque<Step> undo_,redo_;
    Position position() const;
    void remember(Step step);
    std::optional<Filter> paused_;
    Filter filter_;
    bool filmBatch_=false,reverse_=false;
    mutable std::optional<Mark> common_;
    void project(PhotoPtr target={},bool first=false);
    bool accepts(const PhotoPtr& p) const;
    void apply(const Action& action,bool advance,PhotoPtr target={});
    void autoStep();
    int index_=-1,direction_=1,first_=0,slots_=0;
    bool detail_=false,requestedRaw_=false,peerRaw_=false,activeLeft_=false;
    Mode mode_=Mode::Single;
    int other_=-1,rangeEnd_=-1;
    // Distinguish directory entries even if they share a file ID. Pointers
    // belong to items_ and stay stable across the final chronological sort.
    std::unordered_set<const Photo*> picks_;
    void activate(int next);
    void refresh();
    static void dimensions(Viewport& v,const PhotoPtr& p);
    bool needsRaw(const PhotoPtr& p) const;
    void reveal();
    void demand();
public:
    int total() const {return int(all_.size());}
    ColorNames colors;
    bool locked=false;
    bool reversed() const {return reverse_;}
    const Filter& filter() const {return filter_;}
    bool paused() const {return paused_.has_value();}
    const Review& record(const Photo* p) const;
    const Review& review(const PhotoPtr& p) const{return record(p.get());}
    void load(const PhotoPtr& p,Review entry);
    bool paired(const PhotoPtr& p) const {return companions_.contains(p.get());}
    bool hasCompanions() const {return !companions_.empty();}
    bool showingJpeg() const {return bool(jpeg_);}
    PhotoPtr display() const {return jpeg_?jpeg_:current();}
    bool toggleCompanion();
    Mark commonMark() const;
    bool batch() const {return !split() && selectedCount()>1 && (inGrid() || filmBatch_);}
    void scope(bool all){filmBatch_=all;common_.reset();}
    bool canEdit() const;
    void filter(Filter next);
    void pauseFilter();
    void reverse();
    Changes edit(Field field,int value,bool step=false,bool advance=false);
    bool navigate(int index,bool repeat=false);
    bool navigationStep(bool redo) const;
    bool replayNavigation(bool redo);
    bool canUndo(bool redo) const {
        const auto& stack=redo?redo_:undo_;
        return !stack.empty() && (!locked || !stack.back().mark);
    }
    Changes history(bool redo);
    void complete(const Action& action,const std::vector<Outcome>& results);

    Viewport view;
    GridLayout grid;
    bool inGrid() const {return mode_==Mode::Grid;}
    bool split() const {return mode_==Mode::Pair;}
    bool activeLeft() const {return activeLeft_;}
    int other() const {return other_;}
    int left() const {return activeLeft_?index_:other_;}
    int right() const {return activeLeft_?other_:index_;}
    int cursor() const {return rangeEnd_>=0?rangeEnd_:index_;}
    int selectedCount() const {return int(picks_.size());}
    bool picked(int i) const {return i>=0 && i<count() && picks_.contains(items_[i].get());}
    bool mode(Mode next,int pairWith=-1);
    void pick(Pick how,int pos=-1);
    int stepTo(int target,int direction) const;
    void swapSides();
    void promote();
    Viewport otherView() const;
    void sizeGrid(double w,double h,double pad=0);
    void adjustGrid(int steps,int style=-1,double x=-1,double y=-1);
    void scrollGrid(double offset);
    bool keepZoom=false,raw=false;
    ImagePool images;
    explicit Browser(std::function<void()> changed):images(std::move(changed)){}
    int index() const {return index_;}
    int count() const {return int(items_.size());}
    int first() const {return first_;}
    int slots() const {return slots_;}
    PhotoPtr at(int i) const {return i>=0 && i<count()?items_[i]:PhotoPtr{};}
    PhotoPtr current() const {return at(index_);}
    void reset(bool refresh=false);
    void append(std::vector<PhotoPtr> batch);
    void finishScan(bool preferJpeg=false);
    bool select(int position);
    void strip(int slots);
    void scrollStrip(int steps);
    void detail(bool value);
    void setRaw(bool value);
    bool wantsRaw() const;
    Loaded visible(bool peer=false);
};
} // namespace alpha
