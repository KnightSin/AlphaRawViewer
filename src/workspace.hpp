#pragma once
#include "library.hpp"
#include "loader.hpp"
#include "color.hpp"
#include "selection.hpp"
#include "move.hpp"
#include "xmp.hpp"

namespace c2 {
enum class Command {
    None,Menu,MenuTab,FolderMenu,Subfolders,OpenFolder,OpenFile,Recent,Library,Refresh,Stop,Retry,Help,Minimize,Maximize,Close,Fullscreen,
    Grid,Single,SideBySide,PairWith,SwitchSide,SwapSides,Promote,GridLarger,GridSmaller,Sidebar,Strip,Raw,Jpeg,Embedded,Develop,Fit,Actual,PinZoom,Area,Hand,Focus,Jump,Lock,
    Prev,Next,First,Last,Select,Enter,ClearArea,Search,ClearSearch,ResetFilter,FlagFilter,StarsFilter,ColorFilter,PairFilter,
    Flag,Stars,Color,StepStars,StepFlag,Undo,Redo,Look,Preset,LoadCube,ClearCube,ResetGrade,Compare,Backup,Restore,DataFolder,Reveal,
    Back,More,TogglePanel,Sort,HistChannel,CopyName,
    RatioLock,RatioMenu,RatioPreset,RatioFlip,RatioField,RatioApply,HistScope,ExitArea,CropPreview,CropFrame,
    GuideMenu,CropGuide,RotateCrop,StraightenPreview,
    CheckUpdate,AutoUpdate,KeyLayout,HelpPage,Survey,ToggleFilters,FilterBar,
    AllPanels,Toolbar,Lights,InfoOverlay,GridStyle,GridDetails,ScreenPreview,ScreenClean,ScreenNormal,
    StackMenu,StackSettings,StackToggle,StackAuto,StackMode,StackInterval,StackReset,StackExpand,StackCollapse,StackGroup,StackDissolve,
    StackCover,StackCompare,StackSelect,StackRange,StackAddRange,ExtendRange,StackClear,
    SelectAll,SelectNone,DropActive,SelectFlagged,KeepFlagged,
    MarkScope,SelectionMove,MoveExisting,MoveScope,MoveSuggested,MoveConfirm,MoveReveal,MoveRecover,
    XmpRetry,PanelEdit,PanelClose,CopyTarget
};
struct Action {
    Command id=Command::None;
    int value=0;
    bool repeat=false;
    bool advance=false;
    bool operator==(const Action&) const=default;
};
enum class Guide { Thirds, Golden, Grid, Off, Count };
enum class CropSync { Idle, Writing, Saved };
struct ViewState {
    bool classic=true,toolbar=true,filterBar=true,panelsHidden=false,immersive=false,survey=false,gridStrip=false;
    int lights=0,info=0,gridStyle=1,simpleGridStyle=1;
    const wchar_t* unlockHint() const {return classic?L"防误标已开启，按 Ctrl+Alt+L 解锁":L"防误标已开启，按 L 解锁";}
    bool grid=false,panel=true,strip=true,focus=true,locked=false,hand=true;
    bool develop=false,compare=false,help=false,searching=false,reverse=false;
    bool keepZoom=true,temporary=false;
    bool cropPreview=true,showCropFrame=true,straightenPreview=false;
    uint64_t geometryRevision=0;
    CropSync cropSync=CropSync::Idle;
    Guide guide=Guide::Thirds;
    Box roi{};
    float roiAngle=0;
    void resetRegion(){roi={};roiAngle=0;selection.localHistogram=false;}
    SelectionOptions selection;
    // Follow the first valid rectangle, unless the user explicitly chose full.
    bool followRegion=false;
    void syncRegionScope(){selection.localHistogram=!hand&&followRegion&&roi.valid();}
    void useHand(bool value){
        hand=value;
        followRegion=!value;
        syncRegionScope();
    }
    float zoom=0,cx=.5f,cy=.5f;
    struct FocusReturn {float zoom,cx,cy;bool overlay,grid,survey;};
    std::optional<FocusReturn> focusReturn;
    void leaveFocus(bool restore=false){
        if(!focusReturn)return;
        focus=focusReturn->overlay;
        if(restore){zoom=focusReturn->zoom;cx=focusReturn->cx;cy=focusReturn->cy;}
        focusReturn.reset();
    }
    int look=0,preset=0;
    CubePtr grade,custom,jpegGrade;
    // Lazily build only the additional looks actually used. A camera change
    // during comparison must not recolor the other pane.
    mutable std::array<CubePtr,size_t(Brand::Leica)+2> cameraGrades{};
    CubePtr gradeFor(Brand brand) const {
        if(!look || brand==Brand::Sony)return grade;
        size_t index=std::min(size_t(brand),cameraGrades.size()-1);
        auto& cube=cameraGrades[index];
        if(!cube)cube=makeGrade(look,preset,custom,brand);
        return cube;
    }
    void clearCameraGrades(){cameraGrades.fill({});}
    std::wstring customName;
    bool hasGrade() const {return look || preset || custom;}
    void fit(){leaveFocus();zoom=0;cx=cy=.5f;}
    void updateGrade(){
        clearCameraGrades();
        grade=makeGrade(look,preset,custom);
        jpegGrade=look?makeGrade(0,preset,custom):grade;
    }
};

// The image on screen can be a fallback while the requested preview loads.
const wchar_t* previewSource(const Frame& frame,bool raw);

struct RecentFolder {
    fs::path path;
    Source source=Source::Folder;
};
class Workspace {
    friend struct WorkspaceFixture;
    enum class Change { Photo,Companion,Stars,Color,Flag,Create,Replace,Move,Resize,Rotate,Clear,Ratio,Preview,Files };
    struct Position {
        PhotoPtr photo,peer;
        int hint=-1;
        Filter filter;
        Box roi;
        SelectionOptions selection;
        bool hand=true;
        float zoom=0,cx=.5f,cy=.5f;
        PhotoPtr other;
        int otherHint=-1;
        bool left=false,temporary=false;
        float angle=0;
    };
    struct PreviewState {
        bool develop=false;
        int look=0,preset=0;
        CubePtr custom;
        std::wstring name;
        bool embeddedOnly=false;
        bool operator==(const PreviewState&) const=default;
    };
    struct Edit { Metadata before,after;unsigned fields; };
    struct BatchItem { PhotoPtr photo; Edit edit; };
    struct MoveHistory {
        MovePlan plan;
        std::vector<fs::path> priorLinks;
    };
    struct UndoEntry {
        Change kind;
        Position before,after;
        Mark oldMark,newMark;
        std::optional<std::pair<PreviewState,PreviewState>> preview;
        std::shared_ptr<MoveHistory> files;
        std::shared_ptr<Edit> edit;
        std::vector<BatchItem> batch;
        bool changesMark() const {return bool(edit)||!batch.empty();}
        bool changesRegion() const {return kind>=Change::Create && kind<=Change::Ratio;}
    };
    std::function<void()> wake_;
    std::atomic_bool notified_=false;
    std::mutex incomingLock_;
    using SidecarIndex=std::unordered_map<std::wstring,PhotoPtr>;
    struct Incoming {
        Message message;
        std::optional<SidecarIndex> sidecars;
    };
    std::deque<Incoming> incoming_;
    std::jthread retiring_;
    void retireCatalog(std::vector<Item>& items,SidecarIndex& index);
    struct LutJob {
        uint64_t sequence;
        fs::path path;
        int look,preset;
        CubePtr custom,grade,jpeg;
        std::wstring error;
    };
    std::condition_variable_any lutWake_;
    std::atomic_uint64_t lutSequence_=0;
    std::optional<LutJob> lutNext_,lutDone_;
    std::jthread lutWorker_;
    void processLuts(std::stop_token);
    void cancelLut();
    void acceptLut(LutJob&&);
    uint64_t sequence_=0;
    bool closing_=false,refreshing_=false,direct_=false;
    bool listedSubfolders_=false; // Scope of the displayed list while a replacement scan is pending.
    std::vector<RecentFolder> recentFolders_;
    void rememberFolder();
    bool dirty_=false;
    int direction_=1,firstThumb_=-1,lastThumb_=-1,thumbMargin_=3;
    int extraFirst_=-1,extraLast_=-1;
    Clock::time_point settled_{},rescan_{},toastEnd_{},xmpRetry_{};
    std::deque<UndoEntry> undo_,redo_;
    std::vector<Item> items_;
    std::vector<int> filtered_;
    SidecarIndex bySidecar_;
    std::unordered_map<std::string,RatingResult> xmpErrors_;
    // File versions survive sorting and renames. The preview is the active photo.
    std::unordered_map<std::string,PhotoPtr> picked_;
    bool deselected_=false,filmBatch_=false;
    int rangeEnd_=-1;
    mutable std::optional<Mark> commonMark_;
    std::optional<Filter> pausedFilter_;
    std::vector<int> surveyIndices_;
    void updateSurvey();
    std::unordered_map<std::string,Metadata> metadata_;
    void storeMetadata(const Photo&,const Metadata&);
    void inspectXmp(const PhotoPtr&,SyncOp);
    bool changeMetadata(PhotoPtr,const Metadata&,const Metadata&,unsigned);
    std::string comparisonGroup_;
    std::wstring recoveryNotice_;
    void clearPicks(bool none=false);
    void pick(Action);
    void reconcilePicks();
    bool applyBatch(Mark,Change,unsigned bits,int delta);
    bool replayBatch(UndoEntry&,bool forward);
    static SidecarIndex indexSidecars(std::span<const Item> items);
    void watchRatings(bool indexed=false);
    void receiveRatings();
    void stackAction(Action);
    void loadStackMode(StackMode mode);
    void relocateGroup(MoveHistory&,bool reverse,bool replay);
    void remapFiles(MoveHistory&,const MovePlan& before,bool reverse);
    void revealMember(const PhotoPtr&);
    void project();
    int index_=-1;
    // index_ always owns the inspector and marks. The other slot is fixed while browsing.
    int otherIndex_=-1;
    bool activeLeft_=false;
    PhotoPtr jpeg_;
    std::string presented_;
    bool detailed_=false;
    bool rapidNavigation_=false;
    Clock::time_point lastSelection_{};
    std::optional<Quality> prefetchAfter_;
    bool embeddedOnly_=false;
    void post();
    void handle(Message&&,std::optional<SidecarIndex> index={});
    void reload(bool force);
    void resetPhotoView();
    void changed(bool selection);
    void single();
    void beginPair(int target);
    void restoreOther(const PhotoPtr&,int hint,bool left);
    bool wantsRaw(const PhotoPtr&) const;
    Loaded preview(const PhotoPtr&,bool full);
    void demand();
    bool updateFrame();
    void refilter(bool keep=true,PhotoPtr target={});
    bool matches(const Item&) const;
    void append(std::vector<Item>&& items);
    bool activate(int pos);
    bool apply(Mark,Change,int delta,bool advance);
    Mark updatedMark(Mark before,Mark request,Change kind,int delta) const;
    Position position() const;
    PreviewState previewState() const;
    void record(UndoEntry);
    void recordPreview(PreviewState);
    void recordRatio(Position);
    void beginRegion(bool temporary);
    void loadCropRegion();
    void commitRegion(Change,Position);
    void clearRegion(bool exit);
    int locate(const Position&) const;
    bool resolve(Position&) const;
    void restorePosition(const Position&,const UndoEntry&);
    std::wstring describe(const UndoEntry&,bool redo) const;
    void history(bool redo);
    void openPeer();
    void resetGrade();
public:
    LabelSet labels;
    Metadata metadata(const Photo&) const;
    bool quickCrop() const {
        return !state.hand&&!state.temporary&&!state.grid&&!state.survey&&!split()&&raw()&&!jpeg_;
    }
    bool browsingRaw() const {
        return state.hand&&!state.grid&&!state.survey&&!split()&&raw()&&!jpeg_;
    }
    Crop viewableCrop() const;
    bool hasViewableCrop() const {return viewableCrop().valid();}
    bool canUseLocalHistogram() const {
        return frame && !state.grid && !state.survey && !split() &&
            (state.hand?hasViewableCrop():state.roi.valid());
    }
    std::optional<std::array<Box,4>> cropOutline() const;
    std::wstring_view cropProtection() const;
    float canvasAngle() const;
    Projection projection(const PhotoPtr&,bool preview=false,bool level=true) const;
    Projection regionProjection() const;
    fs::path data;
    Browse browse;
    Source source=Source::Folder;
    ScanInfo info;
    Filter filter;
    ViewState state;
    std::wstring toast,warning,issue;
    bool scanning=false,interrupted=false;
    int historyNotice=0; // -1 undo, +1 redo, 0 ordinary status
    fs::path currentFolder() const;
    bool canToggleSubfolders() const {return browse.source!=Source::Library&&!browse.location.empty();}
    const auto& recentFolders() const {return recentFolders_;}
    bool openRecent(const RecentFolder& folder);
    FramePtr frame,otherFrame;
    // A native renderer can stage a large frame while its own fast preview
    // remains on screen. Synchronous/offscreen users need no callback.
    std::function<std::array<bool,2>(const FramePtr&,const FramePtr&)> prepareDetails;
    std::wstring otherIssue;
    // Destroy threads before the state and the incoming mailbox they use.
    MarkStore marks;
    ImagePool images;
    Browser browser;
    Stacks stacks;
    Moves moves;
    XmpSync xmp;
    fs::path lastMove;
    const Stack* stack(int pos) const {return has(pos)?stacks.get(filtered_[pos]):nullptr;}
    bool cover(int pos) const {auto group=stack(pos);return group&&group->cover==filtered_[pos];}
    bool picked(int pos) const {return has(pos)&&picked_.contains(item(pos)->photo->cache);}
    size_t pickedCount() const {return picked_.size();}
    bool deselected() const {return deselected_;}
    int selectionEnd() const {return has(rangeEnd_)?rangeEnd_:index_;}
    bool batchMarks() const {return pickedCount()>1 && !split() && !state.survey && (state.grid || filmBatch_);}
    bool filtersPaused() const {return pausedFilter_.has_value();}
    static constexpr int surveyPageSize=12;
    int surveyStart() const;
    const auto& surveyIndices() const {return surveyIndices_;}
    Mark commonMark() const;
    size_t problemCount() const {return xmpErrors_.size();}
    const RatingResult* ratingProblem(int pos,bool any=false) const;
    void retryXmp(bool force=false);
    MovePlan previewMove(int pos,bool selection=false);
    void commitMove(MovePlan);
    Workspace(const fs::path& db,std::function<void()> wake={},size_t limit=0);
    ~Workspace();
    void shutdown();
    void open(Browse request);
    bool tick();
    int timer() const;
    void feedback(std::wstring text,int ms=2100);
    float toastOpacity() const;
    void run(Action);
    void filterText(std::wstring text);
    void loadCube(const fs::path& path);
    void restore(const fs::path&);
    void select(int pos,bool repeat=false);
    void resumePair(PhotoPtr fixed,int hint,bool left);
    void thumbnails(int first,int last,int margin,int extraFirst=-1,int extraLast=-1);
    void askFull();
    Aspect imageSize(bool other=false) const;
    Aspect canvasSize(bool other=false) const;
    void customRatio(Aspect value);
    void finishRegion(const RegionDrag& gesture);
    void zoomAt(float zoom,float cx,float cy);
    void shown(bool visible);
    int count() const {return int(filtered_.size());}
    int total() const {return int(items_.size());}
    int index() const {return index_;}
    int otherIndex() const {return otherIndex_;}
    bool split() const {return otherIndex_>=0;}
    bool activeLeft() const {return activeLeft_;}
    PhotoPtr otherPhoto() const {return has(otherIndex_)?item(otherIndex_)->photo:PhotoPtr{};}
    int stepTo(int target,int direction) const;
    bool has(int i) const {return i>=0 && i<count();}
    const Item* item(int i) const {return has(i) ? &items_[filtered_[i]] : nullptr;}
    const Item* selected() const {return item(index_);}
    PhotoPtr primary() const {return selected()?selected()->photo:PhotoPtr{};}
    PhotoPtr display() const {return jpeg_?jpeg_:primary();}
    bool pairedView() const {return bool(jpeg_);}
    bool raw() const {return selected() && selected()->photo->meta.raw;}
    bool hasPair() const {return selected() && !selected()->companion.empty();}
    bool developing() const {return wantsRaw(display());}
    bool developing(const PhotoPtr& photo) const {return wantsRaw(photo);}
    bool adjusted() const {return state.preset||state.custom||(raw()&&!jpeg_&&(state.look||state.develop));}
    bool settled() const {return detailed_;}
    bool rapidNavigation() const {return rapidNavigation_;}
    bool markable() const;
    bool canUndo() const {return !undo_.empty() && !(state.locked && undo_.back().changesMark());}
    bool canRedo() const {return !redo_.empty() && !(state.locked && redo_.back().changesMark());}
    std::wstring historyHint(bool redo) const;
    std::wstring modeLabel() const;
    std::wstring gradeLabel() const;
    Meta displayMeta(bool& fallback) const;
    std::optional<Box> focus(bool other=false) const;
    Mark mark() const {auto p=primary();return p ? marks.get(*p) : Mark{};}
    CubePtr applied(bool other=false) const;
    FramePtr thumb(int i);
    FramePtr neighbor(int offset);
};
} // namespace c2
