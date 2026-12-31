#include "workspace.hpp"
#include <sstream>

namespace c2 {
namespace {
using Time=Clock::time_point;
bool same(const PhotoPtr& a,const PhotoPtr& b) {
    return (!a&&!b) || (a&&b && a->cache==b->cache);
}
constexpr size_t folderLimit=10;
fs::path folderPath(fs::path path) {
    if(path.has_relative_path() && !path.has_filename())path=path.parent_path();
    return path;
}
}

Workspace::Workspace(const fs::path& db,std::function<void()> wake,size_t limit)
    :wake_(std::move(wake)),data(db),marks(db,[this]{post();}),images([this]{post();},limit),
    browser(db,[this](Message&& m){
        if(m.type==Update::First&&!m.items.empty())images.prefetch(m.items[0].photo);
        // Normalize sidecar paths on the scan worker, before the short queue lock.
        std::optional<SidecarIndex> index;
        if(m.type==Update::Complete && m.items.size()>=2048)index=indexSidecars(m.items);
        {std::lock_guard l(incomingLock_);incoming_.push_back({std::move(m),std::move(index)});}
        post();
    }),stacks(db),moves(db),xmp(db,[this]{post();}) {
    marks.prepareMigration();
    try{labels.load(db);}catch(const std::exception& e){feedback(wide(e.what()),6000);}
    stacks.automatic=marks.setting("burst.auto")!=L"0";
    loadStackMode(marks.setting("stack.mode")==L"time"?StackMode::Time:StackMode::Burst);
    recoveryNotice_=moves.recover();
    if(!recoveryNotice_.empty())feedback(recoveryNotice_,12000);
    // The old preference contained just one path. Never probe removable drives on startup.
    auto savedFolders=marks.setting("recent.folders");
    if(savedFolders.empty())savedFolders=marks.setting("recent");
    std::wistringstream folders(savedFolders);
    for(std::wstring row;recentFolders_.size()<folderLimit && std::getline(folders,row);) {
        bool jpeg=row.starts_with(L"J|");
        auto path=folderPath(fs::path(jpeg?row.substr(2):row).lexically_normal());
        if(path.is_absolute() && !std::ranges::any_of(recentFolders_,[&](const auto& f){return samePath(f.path,path);}))
            recentFolders_.push_back({path,jpeg?Source::Jpeg:Source::Folder});
    }
    state.locked=marks.setting("lock")==L"1";
    state.classic=marks.setting("keyboard.layout")!=L"2.1";
    auto gridStyle=marks.setting("view.gridStyle");
    if(gridStyle==L"0"||gridStyle==L"2")state.gridStyle=gridStyle==L"2"?2:0;
    state.cropPreview=marks.setting("view.cropPreview")!=L"0";
    state.straightenPreview=marks.setting("view.straightenPreview")==L"1";
    auto saved=marks.setting("selection.custom");
    auto colon=saved.find(L':');
    if(colon!=saved.npos)if(auto custom=parseRatio(saved.substr(0,colon),saved.substr(colon+1)))
        state.selection.custom=*custom;
}
Workspace::~Workspace(){shutdown();}
void Workspace::shutdown(){
    if(closing_) return;
    closing_=true;
    lutWorker_.request_stop();
    cancelLut();
    browser.stop();images.stop();
    xmp.cancelChecks();xmp.flush();receiveRatings();
    // Never wait on a synchronous preferences transaction while comparing
    // compositions. Save only the viewing preferences on normal exit.
    try{
        auto gridStyle=std::to_wstring(state.gridStyle);
        if(gridStyle!=marks.setting("view.gridStyle"))marks.setting("view.gridStyle",gridStyle);
        if(state.cropPreview!=(marks.setting("view.cropPreview")!=L"0"))
            marks.setting("view.cropPreview",state.cropPreview?L"1":L"0");
        if(state.straightenPreview!=(marks.setting("view.straightenPreview")==L"1"))
            marks.setting("view.straightenPreview",state.straightenPreview?L"1":L"0");
    }catch(const std::exception&){/* View preferences are best effort. */}
}
void Workspace::post(){
    if(!notified_.exchange(true) && wake_) wake_();
}
void Workspace::feedback(std::wstring label,int ms) {
    historyNotice=0;
    toast=std::move(label);toastEnd_=Clock::now()+std::chrono::milliseconds(ms);
    dirty_=true;
}
float Workspace::toastOpacity() const {
    if(!historyNotice)return 1.f;
    float ms=std::chrono::duration<float,std::milli>(toastEnd_-Clock::now()).count();
    return std::clamp(std::min(ms/250.f,(1570.f-ms)/120.f),0.f,1.f);
}
fs::path Workspace::currentFolder() const {
    if(source==Source::Library)return {};
    const auto& path=browse.location;
    // A file request becomes its parent directory when the scanner completes.
    if(direct_ || (scanning && !refreshing_ && (isRaw(path)||isJpeg(path))))return path.parent_path();
    return folderPath(path);
}
void Workspace::rememberFolder() {
    auto path=currentFolder();
    if(path.empty() || !total())return;
    if(!recentFolders_.empty() && samePath(recentFolders_.front().path,path) &&
        recentFolders_.front().source==browse.source)return;
    std::erase_if(recentFolders_,[&](const auto& f){return samePath(f.path,path);});
    recentFolders_.insert(recentFolders_.begin(),{path,browse.source});
    if(recentFolders_.size()>folderLimit)recentFolders_.pop_back();
    // Windows paths cannot contain a newline or '|'. Preserve explicit JPEG browsing in mixed folders.
    std::wstring rows;
    for(const auto& f:recentFolders_){
        if(f.source==Source::Jpeg)rows+=L"J|";
        rows+=f.path.native()+L'\n';
    }
    try{marks.setting("recent.folders",rows);}catch(const std::exception& e){feedback(wide(e.what()));}
}
bool Workspace::openRecent(const RecentFolder& folder) {
    if(total() && samePath(currentFolder(),folder.path))return false;
    auto attrs=GetFileAttributesW(extendedPath(folder.path).c_str());
    if(attrs==INVALID_FILE_ATTRIBUTES || !(attrs&FILE_ATTRIBUTE_DIRECTORY)){
        feedback(L"文件夹不可用，请检查路径或磁盘连接",4000);
        return false;
    }
    bool grid=state.grid;
    open({folder.path,folder.source});
    state.grid=grid;
    return true;
}
void Workspace::open(Browse request) {
    if(request.source!=Source::Library) {
        if(request.location.empty()) return;
        request.location=absolutePath(request.location);
        // Opening an already listed photo via Explorer uses the same timeline.
        if(!request.refresh && !scanning && (isRaw(request.location) || isJpeg(request.location))) {
            for(int i=0;i<count();++i)if(samePath(item(i)->photo->path,request.location)){
                select(i);
                if(jpeg_)run({Command::Raw});
                single();demand();updateFrame();return;
            }
            // A drop or Open With can explicitly select a photo hidden by a
            // filter. Reveal it in one step without re-opening the whole source.
            if(filter.active()||stacks.count())for(auto& candidate:items_)if(samePath(candidate.photo->path,request.location)){
                auto before=position();
                single();revealMember(candidate.photo);
                filter={};refilter(true,candidate.photo);
                if(before.photo)record({Change::Photo,std::move(before),position()});
                return;
            }
        }
    }
    undo_.clear();redo_.clear();historyNotice=0;
    clearPicks();xmpErrors_.clear();xmpRetry_={};metadata_.clear();xmp.cancelChecks();
    stacks.rebuild({},false);
    request.sampleBursts=stacks.samplesEnabled();
    browse=std::move(request);source=browse.source;
    listedSubfolders_=browse.includeSubfolders;
    frame.reset();jpeg_.reset();presented_.clear();state.resetRegion();state.fit();
    single();state.develop=false;
    resetGrade();
    filter={};pausedFilter_.reset();info={};warning.clear();issue.clear();toast.clear();
    if(!recoveryNotice_.empty())feedback(std::exchange(recoveryNotice_,{}),12000);
    direct_=refreshing_=interrupted=detailed_=rapidNavigation_=false;
    rescan_=settled_=lastSelection_={};index_=firstThumb_=lastThumb_=extraFirst_=extraLast_=-1;
    prefetchAfter_.reset();
    retireCatalog(items_,bySidecar_);filtered_.clear();images.demand({});images.clearFailures();
    scanning=true;
    sequence_=browser.open(browse);dirty_=true;
}
void Workspace::retireCatalog(std::vector<Item>& items,SidecarIndex& index){
    // Destructing thousands of paths and metadata strings can take longer
    // than a frame. Only one retired catalog can outlive a folder switch.
    if(items.size()>=4096 || index.size()>=4096){
        try{
            retiring_=std::jthread([old=std::exchange(items,{}),paths=std::exchange(index,{})]()mutable{
                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                paths.clear();old.clear();
            });
        }catch(const std::system_error&){ /* Fall back to local destruction. */ }
    }
    items.clear();index.clear();
}
void Workspace::reload(bool force) {
    auto next=browse;
    if(next.source!=Source::Library && next.location.empty()) return;
    rescan_={};interrupted=false;
    refreshing_=true;scanning=true;info={};warning.clear();issue.clear();
    next.refresh=force;images.clearFailures();sequence_=browser.open(std::move(next));dirty_=true;
}
bool Workspace::matches(const Item& it) const {
    return !filter.active() || filter.match(it,filter.needsMark()?marks.get(*it.photo):Mark{});
}
void Workspace::append(std::vector<Item>&& items) {
    bool wasEmpty=index_<0;
    for(auto& item:items) {
        // A direct file is delivered once before its neighbours have been read.
        if(direct_ && !items_.empty() && samePath(item.photo->path,items_.front().photo->path)) continue;
        if(matches(item)) filtered_.push_back(int(items_.size()));
        items_.emplace_back(std::move(item));
    }
    if(wasEmpty && count()>0) {index_=0;changed(true);}
    else if(!items.empty() && count()<1024) demand();
}
void Workspace::handle(Message&& m,std::optional<SidecarIndex> index) {
    if(m.sequence!=sequence_){
        // A cancelled scan can also leave a large cached snapshot without
        // an index. Retire that snapshot off the window thread too.
        if(index || !m.items.empty())retireCatalog(m.items,index?*index:index.emplace());
        return;
    }
    if(m.type==Update::Sidecar){
        auto it=bySidecar_.find(lower(m.sidecar.native()));
        if(it!=bySidecar_.end())inspectXmp(it->second,SyncOp::Watch);
        return;
    }
    if(m.type==Update::Changed) {
        rescan_=Clock::now()+(source==Source::Library?1200ms:280ms);
        return;
    }
    if(!refreshing_ || m.type==Update::Complete) source=m.source;
    info=std::move(m.info);
    switch(m.type) {
    case Update::First:
        direct_=true;
        if(!refreshing_) append(std::move(m.items));
        break;
    case Update::Cache:case Update::More:
        if(!refreshing_) append(std::move(m.items));
        break;
    case Update::Failed:
        if(browse.includeSubfolders!=listedSubfolders_){
            browse.includeSubfolders=listedSubfolders_;
            feedback(L"扫描失败，已保留原浏览范围");
        }
        scanning=refreshing_=false;warning=info.warning;break;
    case Update::Complete:{
        auto prev=primary();
        auto fixed=otherPhoto();
        int last=index_;
        auto oldPair=selected()?selected()->companion:fs::path{};
        retireCatalog(items_,bySidecar_);
        items_=std::move(m.items);
        if(index)bySidecar_=std::move(*index);
        listedSubfolders_=browse.includeSubfolders;
        if(state.reverse) std::reverse(items_.begin(),items_.end());
        stacks.rebuild(items_,state.reverse);
        if(direct_ && prev && !refreshing_)revealMember(prev);
        project();
        int chosen=-1;
        for(int i=0;prev && i<count();++i) {
            auto& it=*item(i);
            if(prev->path==it.photo->path){chosen=i;break;}
            if(chosen<0 && same(prev,it.photo))chosen=i;
        }
        index_=count()? (chosen>=0 ? chosen:std::clamp(last,0,count()-1)):-1;
        reconcilePicks();
        watchRatings(index.has_value());
        if(fixed)restoreOther(fixed,otherIndex_,activeLeft_);
        if(!same(primary(),prev) || (jpeg_ && (!selected() || oldPair!=selected()->companion))) changed(true);
        else demand();
        scanning=false;
        if(direct_ && browse.source!=Source::Library) {
            browse.location=browse.location.parent_path();
            browse.source=source;
        }
        direct_=refreshing_=false;
        warning=info.warning;
        rememberFolder();
        break;
    }
    default:break;
    }
    dirty_=true;
}

bool Workspace::tick() {
    if(closing_) return false;
    if(notified_.exchange(false)) {
        std::deque<Incoming> jobs;
        std::optional<LutJob> lut;
        {std::lock_guard l(incomingLock_);jobs.swap(incoming_);lut.swap(lutDone_);}
        for(auto& job:jobs)handle(std::move(job.message),std::move(job.sidecars));
        receiveRatings();
        if(lut)acceptLut(std::move(*lut));
        dirty_=true;
    }
    auto now=Clock::now();
    if(xmpRetry_!=Time{}&&xmpRetry_<=now)retryXmp();
    if(rescan_!=Time{} && rescan_<=now) reload(false);
    if(toast.empty())historyNotice=0;
    else if(toastEnd_<=now){toast.clear();historyNotice=0;dirty_=true;}
    else if(historyNotice && (toastEnd_-now<=250ms || toastEnd_-now>1450ms))dirty_=true;
    if(settled_!=Time{} && settled_<=now) askFull();
    if(prefetchAfter_ && images.get(display(),*prefetchAfter_).ready())demand();
    if(updateFrame())dirty_=true;
    return std::exchange(dirty_,false);
}
int Workspace::timer() const {
    int ms=0;auto now=Clock::now();
    for(auto t:{settled_,rescan_,xmpRetry_,toast.empty()?Time{}:toastEnd_}) if(t!=Time{}) {
        int diff=std::max(1,int(std::chrono::duration_cast<std::chrono::milliseconds>(t-now).count()));
        if(!ms || diff<ms)ms=diff;
    }
    if(historyNotice && !toast.empty()){
        int remaining=int(std::chrono::duration_cast<std::chrono::milliseconds>(toastEnd_-now).count());
        int fade=(remaining>1450 || remaining<=250)?16:remaining-250;
        if(!ms || fade<ms)ms=fade;
    }
    return ms;
}
void Workspace::refilter(bool keep,PhotoPtr target) {
    auto prev=primary();
    auto fixed=otherPhoto();
    if(!target && keep)target=prev;
    int cur=index_,next=-1;
    project();
    if(target)for(int i=0;i<count();++i)if(target==item(i)->photo){next=i;break;}
    index_=count()?(next>=0?next:std::clamp(keep?cur:0,0,count()-1)):-1;
    reconcilePicks();
    if(fixed)restoreOther(fixed,otherIndex_,activeLeft_);
    if(prev!=primary())changed(true);
    else demand();
    dirty_=true;
}
void Workspace::filterText(std::wstring text) {
    pausedFilter_.reset();
    filter.query=lower(std::move(text));
    refilter(false);
}
void Workspace::single() {
    bool returning=state.grid||state.survey||split();
    comparisonGroup_.clear();
    if((state.grid||state.survey) && primary()){detailed_=rapidNavigation_=false;settled_=Clock::now()+70ms;}
    state.survey=false;surveyIndices_.clear();
    state.grid=state.help=state.searching=state.compare=false;
    otherIndex_=-1;activeLeft_=false;otherFrame.reset();otherIssue.clear();
    if(returning)state.syncRegionScope();
    if(returning&&!state.roi.valid())loadCropRegion();
}
void Workspace::resumePair(PhotoPtr fixed,int hint,bool left){
    restoreOther(fixed,hint,left);
    demand();updateFrame();dirty_=true;
}
void Workspace::restoreOther(const PhotoPtr& fixed,int hint,bool left) {
    Position target;
    target.photo=fixed;target.hint=hint;
    int pos=locate(target);
    if(pos<0 || pos==index_ || jpeg_ || state.grid || state.survey) {
        otherIndex_=-1;activeLeft_=false;otherFrame.reset();otherIssue.clear();
        return;
    }
    otherIndex_=pos;activeLeft_=left;
}
int Workspace::stepTo(int target,int direction) const {
    if(!count())return -1;
    if(state.survey){
        for(int i=std::clamp(target,0,count()-1);has(i);i+=direction)if(picked(i))return i;
        return index_;
    }
    if(split()&&!comparisonGroup_.empty()){
        auto group=stack(index_);
        if(group&&group==stack(otherIndex_)&&group->key==comparisonGroup_){
            int pos=index_;
            for(int i=0;i<2;++i){
                pos+=direction;
                if(stack(pos)!=group)return index_;
                if(pos!=otherIndex_)return pos;
            }
        }
    }
    int pos=std::clamp(target,0,count()-1);
    if(split() && pickedCount()>2){
        for(;has(pos);pos+=direction)if(pos!=otherIndex_ && picked(pos))return pos;
        return index_;
    }
    if(pos!=otherIndex_)return pos;
    if(has(pos+direction))return pos+direction;
    return index_;
}
void Workspace::beginPair(int target) {
    if(!has(target) || target==index_){feedback(L"请选择两张不同的照片");return;}
    if(!picked(target))clearPicks();
    rangeEnd_=-1;
    auto before=position();
    single();
    otherIndex_=index_;index_=target;activeLeft_=false;
    direction_=index_<otherIndex_?-1:1;
    changed(true);
    record({Change::Photo,std::move(before),position()});
}
bool Workspace::activate(int pos) {
    if(count()==0)return false;
    pos=std::clamp(pos,0,count()-1);
    if(!picked(pos))clearPicks();
    rangeEnd_=-1;
    if(index_==pos)return false;
    direction_=pos<index_?-1:1;
    if(pos==otherIndex_){otherIndex_=index_;activeLeft_=!activeLeft_;}
    index_=pos;
    changed(true);
    return true;
}
void Workspace::select(int pos,bool repeat) {
    auto before=position();
    if(!activate(pos)||!before.photo)return;
    if(repeat && redo_.empty() && !undo_.empty() && undo_.back().kind==Change::Photo &&
       undo_.back().after.photo==before.photo && undo_.back().after.hint==before.hint){
        undo_.back().after=position();
        if(undo_.back().before.photo==primary())undo_.pop_back();
    }else record({Change::Photo,std::move(before),position()});
}
void Workspace::resetPhotoView() {
    // A crop belongs to one photo. Magnification and the relative center
    // follow the viewer, including switches to and from a paired JPEG.
    state.resetRegion();state.compare=false;
    loadCropRegion();
    if(!selected() || (!state.keepZoom && !split()))state.fit();
}
void Workspace::changed(bool selection) {
    state.leaveFocus();
    state.cropSync=CropSync::Idle;
    embeddedOnly_=false;
    if(selection) {
        jpeg_.reset();resetPhotoView();
    }
    presented_.clear();issue.clear();frame.reset();detailed_=false;
    auto now=Clock::now();
    const auto interval=std::chrono::duration_cast<std::chrono::milliseconds>(now-lastSelection_);
    const bool browsing=primary() && !state.grid && !state.survey;
    // A full RAW takes much longer than an embedded JPEG. Even a relatively
    // slow wheel or keyboard sweep can keep both RAW workers cancelling work.
    const bool rawDetail=browsing && developing();
    const auto window=rawDetail?140ms:70ms;
    rapidNavigation_=browsing && lastSelection_!=Time{} && interval<window;
    lastSelection_=browsing?now:Time{};
    // Allow a little timing jitter over the last repeat interval. Slower
    // keyboard repeats should not start and then cancel a RAW per key.
    auto delay=rapidNavigation_ && (state.zoom>0 || rawDetail)?std::clamp(interval+8ms,22ms,window):70ms;
    settled_=primary() && !state.grid ? now+delay : Time{};
    if(state.grid)detailed_=true;
    demand();updateFrame();dirty_=true;
}
void Workspace::thumbnails(int first,int last,int margin,int extraFirst,int extraLast) {
    if(firstThumb_==first && lastThumb_==last && thumbMargin_==margin && extraFirst_==extraFirst && extraLast_==extraLast)return;
    firstThumb_=first;lastThumb_=last;thumbMargin_=margin;
    extraFirst_=extraFirst;extraLast_=extraLast;
    demand();
}
void Workspace::demand() {
    if(closing_)return;
    prefetchAfter_.reset();
    std::vector<Need> tasks;
    tasks.reserve(96);
    auto p=display();
    if(state.survey){
        int start=surveyStart(),end=std::min(int(surveyIndices_.size()),start+surveyPageSize);
        tasks.push_back({primary(),Quality::Fast});
        for(int i=start;i<end;++i)tasks.push_back({item(surveyIndices_[i])->photo,Quality::Fast});
    }else if(state.grid) {
        // No invisible RAW, loupe, or neighbour work in the contact sheet.
        tasks.push_back({primary(),Quality::Thumb});
        if(scanning&&firstThumb_<0)for(int i=0;i<std::min(48,count());++i)
            if(i!=index_)tasks.push_back({item(i)->photo,Quality::Thumb});
    }else if(p) {
        tasks.push_back({p,Quality::Fast});
        if(auto other=otherPhoto()){
            tasks.push_back({other,Quality::Fast});
            if(wantsRaw(other))tasks.push_back({other,Quality::Develop});
            // Keep a settled or in-flight reference full preview during a burst,
            // without starting a new full JPEG decode for transient switches.
            if((!other->meta.raw || other->meta.fullPreview) &&
               (!wantsRaw(other) || !images.get(other,Quality::Develop).frame))
                tasks.push_back({other,Quality::Full,!(detailed_ || state.zoom>0)});
        }
        if(detailed_ || state.zoom>0 || developing()) {
            // A single click still requests detail immediately. When the next
            // photo arrives before settling, retain cached/in-flight detail
            // but don't start a large decode for each passing frame.
            if(developing()) tasks.push_back({p,Quality::Develop,rapidNavigation_});
            if((!p->meta.raw || p->meta.fullPreview) && (!developing() || !images.get(p,Quality::Develop).frame))
                tasks.push_back({p,Quality::Full,rapidNavigation_});
        }else{
            // Don't cancel the previous neighbour's full-size preview when
            // it becomes current, only to restart it after the settle delay.
            tasks.push_back({p,Quality::Full,true});
            if(auto next=item(index_+direction_))tasks.push_back({next->photo,Quality::Full,true,false});
        }
        auto add=[&](int delta,Quality q){
            if(auto v=item(index_+direction_*delta)){
                const auto& meta=v->photo->meta;
                if(meta.rawPreviewOnly && q==Quality::Fast && std::abs(delta)>1)return;
                if(q==Quality::Full && meta.raw && (!meta.fullPreview ||
                   (wantsRaw(v->photo) && images.get(v->photo,Quality::Develop).frame)))return;
                if(q!=Quality::Fast && uint64_t(meta.width)*meta.height*4>images.limit()/8)return;
                tasks.push_back({v->photo,q,false,false});
            }
        };
        int steps=images.limit()>=2*GiB?14:5;
        for(int k=1;k<=steps;k++) {
            add(k,Quality::Fast);
            if(k<=steps/2) add(-k,Quality::Fast);
        }
        if(detailed_ && images.limit()>=GiB) {
            // Let the selected photo have the decoder and memory bandwidth
            // before starting speculative full-size JPEG or RAW work.
            auto detail=developing()?Quality::Develop:Quality::Full;
            if((developing() || !p->meta.raw || p->meta.fullPreview) && !images.get(p,detail).ready()){
                prefetchAfter_=detail;
            }else{
                add(1,Quality::Full);add(-1,Quality::Full);
                if(images.limit()>=4*GiB) add(2,Quality::Full);
                if((state.develop || state.look) && developing() && !split() && images.limit()>=4*GiB){
                    add(1,Quality::Develop);
                    add(-1,Quality::Develop);
                }
            }
        }
    }
    if(firstThumb_>=0) {
        const bool activeVisible=(index_>=firstThumb_&&index_<=lastThumb_) ||
            (extraFirst_>=0&&index_>=extraFirst_&&index_<=extraLast_);
        if(activeVisible)tasks.push_back({primary(),Quality::Thumb});
        auto thumbs=[&](int first,int end,bool notify=true){
            for(int n=std::max(0,first);n<std::min(count(),end);++n)
                if(!activeVisible || n!=index_)tasks.push_back({item(n)->photo,Quality::Thumb,false,notify});
        };
        thumbs(firstThumb_,lastThumb_+1);
        if(extraFirst_>=0)thumbs(extraFirst_,extraLast_+1);
        thumbs(lastThumb_+1,lastThumb_+1+thumbMargin_,false);
        thumbs(firstThumb_-thumbMargin_,firstThumb_,false);
    }else if(scanning && !state.grid && !state.survey && state.strip && !state.panelsHidden &&
             !state.immersive && primary() && !primary()->meta.rawPreviewOnly){
        // The first filmstrip layout may not exist until the main preview is
        // ready. Start its selected thumbnail alongside the embedded preview.
        tasks.push_back({primary(),Quality::Thumb,false,false});
    }
    images.demand(tasks);
}
void Workspace::askFull() {
    settled_={};
    rapidNavigation_=false;
    if(!detailed_ || (raw() && !primary()->meta.fullPreview)) {detailed_=true;demand();dirty_=true;}
    updateFrame();
}
bool Workspace::wantsRaw(const PhotoPtr& p) const {
    if(!p || !p->meta.raw || state.compare || state.grid || state.survey)return false;
    // A small embedded JPEG is enough for browsing. Use the bounded RAW
    // workers only when the visible photo needs real pixels for inspection.
    return state.develop || state.look ||
        (!p->meta.fullPreview && !embeddedOnly_ && (state.zoom>0 || !state.hand));
}
Loaded Workspace::preview(const PhotoPtr& p,bool full) {
    if(!p)return {};
    if(state.grid)return images.get(p,Quality::Thumb);
    if(state.survey)return images.get(p,Quality::Fast);
    Loaded result;
    std::wstring problem;
    if(wantsRaw(p)) {
        result=images.get(p,Quality::Develop);
        if(!result.error.empty()) problem=L"显影失败 · "+result.error;
    }
    if(!result.frame && (!p->meta.raw || p->meta.fullPreview) && (full || state.zoom>0 || wantsRaw(p))) {
        result=images.get(p,Quality::Full);
        if(!result.error.empty() && problem.empty())problem=L"全尺寸预览失败 · "+result.error;
    }
    if(!result.frame) {
        result=images.get(p,Quality::Fast);
        if(!result.error.empty() && problem.empty())problem=result.error;
    }
    result.error=std::move(problem);
    return result;
}
bool Workspace::updateFrame() {
    auto current=preview(state.grid?primary():display(),detailed_);
    auto fixed=preview(otherPhoto(),true);
    if(prepareDetails){
        auto detail=[&](const FramePtr& f)->FramePtr{
            if(!f || state.grid || state.survey || f->reducedRaw ||
               (f->quality!=Quality::Full && f->quality!=Quality::Develop))return {};
            return f;
        };
        // Even when the visible frame hasn't changed, a pending Develop
        // may have been cancelled by switching back to the embedded image.
        auto ready=prepareDetails(detail(current.frame),detail(fixed.frame));
        auto fallback=[&](Loaded& next,const FramePtr& shown,const PhotoPtr& p){
            if(next.frame==shown)return;
            // Don't downgrade an already displayed full JPEG during the last
            // few ms of RAW development. Never borrow another photo's pixels.
            if(shown && shown->quality==Quality::Full && shown==images.get(p,Quality::Full).frame)
                next.frame=shown;
            else next.frame=images.get(p,Quality::Fast).frame;
        };
        if(!ready[0])fallback(current,frame,display());
        if(!ready[1])fallback(fixed,otherFrame,otherPhoto());
    }
    if(frame==current.frame && issue==current.error && otherFrame==fixed.frame && otherIssue==fixed.error)return false;
    frame=std::move(current.frame);issue=std::move(current.error);
    otherFrame=std::move(fixed.frame);otherIssue=std::move(fixed.error);
    return true;
}
FramePtr Workspace::thumb(int pos) {
    if(auto v=item(pos)) return images.get(v->photo,Quality::Thumb).frame;
    return {};
}
FramePtr Workspace::neighbor(int offset) {
    if(auto v=item(index_+direction_*offset))return images.get(v->photo,Quality::Fast).frame;
    return {};
}
void Workspace::shown(bool visible) {
    auto p=primary();
    presented_=(visible&&p)?p->cache:"";
}
bool Workspace::markable() const {
    auto p=primary();
    return !deselected_ && p && p->meta.raw && !state.locked && p->cache==presented_ && !presented_.empty();
}
CubePtr Workspace::applied(bool other) const {
    if(state.compare || state.grid || state.survey) return {};
    auto p=other?otherPhoto():display();
    if(!p || !p->meta.raw) return state.jpegGrade;
    const auto& current=other?otherFrame:frame;
    if(state.look && (!current||current->quality!=Quality::Develop)) return {};
    return state.gradeFor(p->meta.brand());
}
Meta Workspace::displayMeta(bool& fallback) const {
    auto p=display();
    fallback=false;
    if(!p)return {};
    auto result=p->meta;
    if(!jpeg_)return result;
    const auto& rawMeta=primary()->meta;
    auto fill=[&](auto& dest,const auto& src){
        if(dest==std::decay_t<decltype(dest)>{} && dest!=src){dest=src;fallback=true;}
    };
    fill(result.model,rawMeta.model);fill(result.lens,rawMeta.lens);
    fill(result.when,rawMeta.when);fill(result.aperture,rawMeta.aperture);
    fill(result.focal,rawMeta.focal);fill(result.exposure,rawMeta.exposure);
    fill(result.iso,rawMeta.iso);fill(result.whiteBalance,rawMeta.whiteBalance);fill(result.style,rawMeta.style);
    if(!result.hasEV && rawMeta.hasEV){result.hasEV=true;result.ev=rawMeta.ev;fallback=true;}
    return result;
}
std::wstring Workspace::gradeLabel() const {
    std::wstring tone;
    auto add=[&](std::wstring_view part){
        if(!tone.empty())tone+=L" + ";
        tone+=part;
    };
    if(raw()&&!jpeg_&&state.look)add(std::format(L"模拟 {}",cameraLooks(primary()->meta.brand()).names[state.look]));
    if(state.preset)add(presetNames[state.preset]);
    if(state.custom)add(state.customName.size()>21?state.customName.substr(0,16)+L"….cube":state.customName);
    return tone;
}
const wchar_t* previewSource(const Frame& frame,bool raw) {
    if(!raw)return L"JPEG";
    if(frame.reducedRaw)return L"RAW预览 · 快速";
    if(frame.quality==Quality::Develop)return L"RAW预览";
    return frame.quality==Quality::Full?L"机内预览 · 全尺寸":L"机内预览";
}
std::wstring Workspace::modeLabel() const {
    if(!display())return {};
    if(!frame)return issue.empty()?L"载入中":L"载入失败";
    if(state.grid)return !raw()?L"JPEG 缩略图":frame && frame->reducedRaw?L"RAW 缩略图":L"机内缩略图";
    if(state.compare)return L"原始对比";
    if(developing() && frame->quality!=Quality::Develop && issue.empty())return L"正在生成 RAW预览";
    std::wstring label=previewSource(*frame,raw()&&!jpeg_);
    // A failed RAW request can leave the camera JPEG on screen without the selected look.
    if(applied()){
        auto tone=gradeLabel();
        if(!tone.empty())label+=L"  ·  "+tone;
    }
    return label;
}
std::optional<Box> Workspace::focus(bool other) const {
    auto p=other?otherPhoto():primary();
    if(!p || !p->meta.raw) return {};
    const auto& m=p->meta;
    if(!other&&jpeg_) {
        auto& j=jpeg_->meta;
        if(j.orientation!=m.orientation || m.height<=0 || j.height<=0 ||
            std::abs(double(j.width)*m.height/(double(m.width)*j.height)-1)>.015) return {};
    }
    auto af=m.focus.normalized(m.orientation,m.width,m.height);
    auto map=projection(other?p:display(),true);
    if(!af||map==Projection{})return af;
    auto c=map.project(af->cx(),af->cy());
    if(c.x<0||c.y<0||c.x>1||c.y>1)return {};
    auto b=map.project(af->x,af->y),d=map.project(af->x+af->w,af->y);
    float x=std::max(std::abs(b.x-c.x),std::abs(d.x-c.x));
    float y=std::max(std::abs(b.y-c.y),std::abs(d.y-c.y));
    return Box{c.x-x,c.y-y,x*2,y*2}.clipped();
}
void Workspace::zoomAt(float z,float x,float y) {
    state.leaveFocus();
    state.zoom=std::clamp(z,.01f,16.f);
    state.cx=std::clamp(x,0.f,1.f);state.cy=std::clamp(y,0.f,1.f);
    askFull();dirty_=true;
}
Mark Workspace::updatedMark(Mark before,Mark request,Change kind,int delta) const {
    if(kind==Change::Stars)before.stars=delta?std::clamp(before.stars+delta,0,5):request.stars;
    if(kind==Change::Flag)before.flag=delta?std::clamp(before.flag+delta,-1,1):request.flag;
    if(kind==Change::Color)before.color=request.color;
    return before;
}
bool Workspace::applyBatch(Mark request,Change kind,unsigned bits,int delta) {
    // Don't capture guessed old values while the initial sidecars are loading.
    if((scanning&&!refreshing_)||xmp.checking(picked_)){
        feedback(L"正在读取所选照片的标记，请稍后重试");return false;
    }
    auto selectedCount=pickedCount();
    receiveRatings();
    if(selectedCount!=pickedCount()){
        feedback(L"筛选结果已变化，请确认选区后重试");return false;
    }
    // Snapshot before changing any filter membership. Each original gets
    // its own inverse, including custom Lightroom labels and absent ratings.
    auto where=position();
    std::vector<BatchItem> changes;
    changes.reserve(pickedCount());
    std::wstring error;
    for(auto& [_,p]:picked_){
        auto current=marks.get(*p);
        auto next=updatedMark(current,request,kind,delta);
        if(next==current && bits!=Label)continue;
        auto before=metadata(*p),after=before;
        if(bits==Rating)after.rating=next.stars;
        else if(bits==Pick)after.flag=next.flag;
        else after.label=labels.name(next.color);
        try {
            if(!changeMetadata(p,before,after,bits))continue;
            Edit edit{{},{},bits};
            edit.before.overlay(before,bits);edit.after.overlay(after,bits);
            changes.push_back({p,std::move(edit)});
        }catch(const std::exception& e){error=wide(e.what());break;}
    }
    auto edited=changes.size();
    if(edited){
        if(filter.needsMark())refilter();
        UndoEntry entry{kind,std::move(where),position(),{},request};
        entry.batch=std::move(changes);record(std::move(entry));
    }
    if(!error.empty()){
        feedback(std::format(L"已提交 {} / {} 张，批量操作中断 · {}",edited,selectedCount,error),5000);return false;
    }
    feedback(edited?std::format(L"已更新 {} / {} 张   ·   Ctrl+Z 整批撤销",edited,selectedCount):
                    L"所选照片的标记已一致",1600);
    return true;
}
bool Workspace::apply(Mark mark,Change kind,int delta,bool advance) {
    if(deselected_){feedback(L"请先选择照片");return false;}
    if(!raw() || state.locked || (!batchMarks()&&!markable())) {
        feedback(state.locked?state.unlockHint():!raw()?L"仅 RAW 支持选片标记":L"请等待当前照片显示");
        return false;
    }
    unsigned bits=kind==Change::Stars?Rating:kind==Change::Color?Label:Pick;
    if(batchMarks())return applyBatch(mark,kind,bits,delta);
    auto p=primary();
    auto before=marks.get(*p);
    auto was=metadata(*p),value=was;
    mark=updatedMark(before,mark,kind,delta);
    if(bits==Rating){
        if(mark.stars!=before.stars)value.rating=mark.stars;
    }else if(bits==Label)value.label=labels.name(mark.color);
    else value.flag=mark.flag;
    auto where=position();
    if(!changeMetadata(p,was,value,bits)){
        if(advance)select(stepTo(index_+1,1));
        return true;
    }
    if(filter.needsMark())refilter();
    // Auto-advance is part of the edit. A filter might already have advanced.
    if(advance && primary()==p)activate(stepTo(index_+1,1));
    record({kind,std::move(where),position(),before,mark});
    undo_.back().edit=std::make_shared<Edit>(Edit{was,value,bits});
    return true;
}
void Workspace::openPeer() {
    if(!hasPair()){feedback(L"没有可配对的同名 JPEG");return;}
    auto paired=inspect(selected()->companion);
    if(!matchesPair(*primary(),*paired)) {feedback(L"同名 JPEG 的机型或拍摄时间不符");return;}
    auto before=position();
    jpeg_=std::move(paired);resetPhotoView();
    changed(false);
    record({Change::Companion,std::move(before),position()});
}
void Workspace::resetGrade() {
    cancelLut();
    state.look=state.preset=0;state.custom.reset();state.customName.clear();
    state.clearCameraGrades();state.grade.reset();state.jpegGrade.reset();state.compare=false;
}
void Workspace::loadCube(const fs::path& path) {
    if(lower(path.extension().native())!=L".cube") throw Problem("请选择 .cube 文件");
    if(closing_)return;
    if(!lutWorker_.joinable())lutWorker_=std::jthread([this](std::stop_token stop){processLuts(stop);});
    {
        std::lock_guard lock(incomingLock_);
        lutDone_.reset();
        lutNext_=LutJob{++lutSequence_,path,state.look,state.preset};
    }
    lutWake_.notify_one();
}
void Workspace::cancelLut(){
    if(!lutWorker_.joinable())return;
    std::lock_guard lock(incomingLock_);
    ++lutSequence_;
    lutNext_.reset();lutDone_.reset();
}
void Workspace::processLuts(std::stop_token stop) {
    // File I/O, parsing and LUT composition run away from the window thread.
    // Only publish the latest request. A clear or new folder invalidates old work.
    while(!stop.stop_requested()){
        std::unique_lock lock(incomingLock_);
        if(!lutWake_.wait(lock,stop,[this]{return lutNext_.has_value();}))return;
        auto job=std::move(*lutNext_);lutNext_.reset();
        lock.unlock();
        auto cancelled=[&]{return stop.stop_requested() || job.sequence!=lutSequence_;};
        try{
            job.custom=readLut(job.path,cancelled);
            if(cancelled())continue;
            job.grade=makeGrade(job.look,job.preset,job.custom);
            job.jpeg=job.look?makeGrade(0,job.preset,job.custom):job.grade;
        }catch(const Cancelled&){continue;}
        catch(const std::exception& e){job.error=wide(e.what());}
        lock.lock();
        if(cancelled())continue;
        lutDone_=std::move(job);
        lock.unlock();
        post();
    }
}
void Workspace::acceptLut(LutJob&& job){
    if(job.sequence!=lutSequence_)return;
    if(!job.error.empty()){feedback(L"LUT 载入失败 · "+job.error,3800);return;}
    auto before=previewState();
    state.customName=job.path.filename().native();
    state.custom=std::move(job.custom);
    if(job.look==state.look && job.preset==state.preset){
        state.clearCameraGrades();state.grade=std::move(job.grade);state.jpegGrade=std::move(job.jpeg);
    } else state.updateGrade();
    recordPreview(std::move(before));
    dirty_=true;
}
void Workspace::restore(const fs::path& path) {
    if(state.locked){feedback(L"请先解除防误标");return;}
    xmp.cancelChecks();xmp.flush();receiveRatings();
    auto n=marks.restore(path);
    watchRatings();
    undo_.clear();redo_.clear();refilter();
    feedback(std::format(L"已导入 {} 条旧版标记 · 浏览相应照片时自动写入 XMP",n));
}
Aspect Workspace::imageSize(bool other) const {
    auto p=other?otherPhoto():display();
    const auto& current=other?otherFrame:frame;
    if(!p || !current)return {};
    auto& meta=p->meta;
    Aspect size{meta.width,meta.height};
    if(meta.orientation>=5)size=size.swapped();
    if((current->quality==Quality::Develop && !current->reducedRaw) ||
       !size.valid() || std::abs(size.value()/(double(current->w)/current->h)-1)>.015)
        size={current->w,current->h};
    return projection(p,true,false).size(size);
}
Aspect Workspace::canvasSize(bool other) const {
    auto size=imageSize(other);
    float angle=other?0:canvasAngle();
    if(!angle)return size;
    auto extent=RegionFrame({0,0,float(size.w),float(size.h)},angle).bounds();
    return {int(std::round(extent.w)),int(std::round(extent.h))};
}
void Workspace::customRatio(Aspect value) {
    if(!frame || state.grid || split() || !state.selection.locked || !value.valid() || value.w>9999 || value.h>9999)return;
    auto before=position();
    state.selection.custom=value;
    state.selection.preset=-1;state.selection.reverseSource=false;
    state.roi=fitAspect(state.roi,imageSize(),value,state.roiAngle);
    recordRatio(std::move(before));dirty_=true;
    try{marks.setting("selection.custom",ratioText(value));}
    catch(const std::exception&){feedback(L"自定义比例已应用，暂时无法保存设置");}
}
void Workspace::run(Action a) {
    dirty_=true;
    if(a.id>=Command::StackMenu){stackAction(a);return;}
    auto& s=state;
    if(s.survey&&(a.id==Command::Embedded||a.id==Command::Develop||a.id==Command::Look||
        a.id==Command::Preset||a.id==Command::Fit||a.id==Command::Actual||a.id==Command::Area||
        a.id==Command::Jpeg))single();
    auto label=mark();
    if(a.id==Command::ResetFilter || a.id==Command::FlagFilter || a.id==Command::StarsFilter ||
       a.id==Command::ColorFilter || a.id==Command::PairFilter)pausedFilter_.reset();
    std::optional<PreviewState> oldPreview;
    if(a.id==Command::Embedded || a.id==Command::Develop || a.id==Command::Look ||
       a.id==Command::Preset || a.id==Command::ClearCube || a.id==Command::ResetGrade)
        oldPreview=previewState();
    switch(a.id) {
    case Command::Library:open({{},Source::Library});return;
    case Command::Subfolders:
        if(canToggleSubfolders()){
            browse.includeSubfolders=!browse.includeSubfolders;
            reload(false);
            feedback(browse.includeSubfolders?L"已包含子文件夹":L"已关闭子文件夹扫描",1300);
        }
        return;
    case Command::Refresh:reload(true);return;
    case Command::Stop:
        if(scanning){
            browser.cancel();++sequence_;scanning=refreshing_=false;interrupted=true;
            browse.includeSubfolders=listedSubfolders_;
            feedback(L"已停止扫描");
        }
        return;
    case Command::Retry:
        if(marks.flush(true))feedback(L"标记缓存已更新");else feedback(marks.problem());
        return;
    case Command::Backup:feedback(L"已备份标记缓存  ·  "+marks.backup().filename().native(),3600);return;
    case Command::KeyLayout:
        marks.setting("keyboard.layout",s.classic?L"2.1":L"classic");
        s.classic=!s.classic;s.lights=0;s.info=0;
        s.toolbar=s.filterBar=true;s.panelsHidden=false;
        if(pausedFilter_){filter=*pausedFilter_;pausedFilter_.reset();refilter();}
        feedback(s.classic?L"已使用 Lightroom Classic 键位":L"已使用 Alpha 2.1 键位");return;
    case Command::ToggleFilters:
        if(pausedFilter_){filter=*pausedFilter_;pausedFilter_.reset();feedback(L"已恢复筛选");}
        else if(filter.active()){pausedFilter_=filter;filter={};feedback(L"已暂停筛选   ·   Ctrl+L 恢复");}
        else{feedback(L"尚未设置筛选条件");return;}
        refilter();return;
    case Command::Survey:
        if(pickedCount()<2){feedback(L"先用 Ctrl 或 Shift 选择至少两张照片，再按 N");return;}
        single();s.survey=true;s.fit();s.useHand(true);s.resetRegion();jpeg_.reset();
        rangeEnd_=-1;updateSurvey();break;
    case Command::Grid:{
        bool entering=!s.grid;
        single();
        if(entering){
            s.leaveFocus(true);
            s.grid=true;settled_={};rapidNavigation_=false;detailed_=true;
            if(jpeg_){jpeg_.reset();resetPhotoView();}
            presented_.clear();
        }
        break;
    }
    case Command::Single:single();break;
    case Command::SideBySide:
        if(split()){single();break;}
        if(count()<2){feedback(L"对比视图需要至少两张照片");return;}
        if(pickedCount()>1){
            for(int i=0;i<count();++i)if(i!=index_&&picked(i)){beginPair(i);return;}
        }
        beginPair(has(index_+1)?index_+1:index_-1);return;
    case Command::PairWith:beginPair(a.value);return;
    case Command::SwitchSide:if(split())select(otherIndex_);return;
    case Command::SwapSides:if(split())activeLeft_=!activeLeft_;return;
    case Command::Promote:
        if(split()){
            int y=activeLeft_?otherIndex_:index_;
            int x=activeLeft_?index_:otherIndex_;
            int next=y+1;
            auto candidate=[&](int i){return i!=x && (pickedCount()<=2||picked(i));};
            while(has(next)&&!candidate(next))++next;
            if(!has(next)){
                next=y-1;
                while(has(next)&&!candidate(next))--next;
            }
            if(!has(next))next=x;
            auto before=position();
            if(!picked(next))clearPicks();
            otherIndex_=y;index_=next;activeLeft_=false;direction_=next>y?1:-1;
            changed(true);
            record({Change::Photo,std::move(before),position()});
        }
        return;
    case Command::Enter:if(a.value>=0)select(a.value);single();break;
    case Command::Next:select(stepTo(index_+1,1),a.repeat);return;
    case Command::Prev:select(stepTo(index_-1,-1),a.repeat);return;
    case Command::First:select(stepTo(0,1));return;
    case Command::Last:select(stepTo(count()-1,-1));return;
    case Command::Select:select(a.value,a.repeat);return;
    case Command::Sort:
        // Remap the filtered indices together with the items. The displayed
        // frame, its marks and any active region must keep the same owner.
        s.reverse=!s.reverse;
        std::reverse(items_.begin(),items_.end());
        stacks.reverse(items_,s.reverse);
        std::reverse(filtered_.begin(),filtered_.end());
        for(auto& i:filtered_)i=total()-1-i;
        stacks.orderBadges(filtered_,s.reverse);
        if(index_>=0)index_=count()-1-index_;
        if(rangeEnd_>=0)rangeEnd_=count()-1-rangeEnd_;
        updateSurvey();
        if(split())otherIndex_=count()-1-otherIndex_;
        demand();return;
    case Command::Strip:
        if(s.grid&&s.classic)s.gridStrip=!s.gridStrip;
        else s.strip=!s.strip;
        return;
    case Command::Sidebar:s.panel=!s.panel;return;
    case Command::Focus:
        s.focus=!s.focus;
        if(s.focusReturn)s.focusReturn->overlay=s.focus;
        if(s.focus&&!focus())feedback(L"相机没有记录可验证的对焦位置");
        return;
    case Command::Jump:{
        if(s.focusReturn){
            auto previous=*s.focusReturn;
            s.leaveFocus(true);
            if(previous.grid){run({Command::Grid});return;}
            if(previous.survey&&pickedCount()>1){run({Command::Survey});return;}
            break;
        }
        auto point=focus();
        if(!point){feedback(L"没有可验证的对焦位置");return;}
        ViewState::FocusReturn previous{s.zoom,s.cx,s.cy,s.focus,s.grid,s.survey};
        if(s.grid||s.survey){
            single();
            // The grid always uses the saved crop. A loupe can show the
            // complete, possibly levelled, image instead.
            point=focus();
            if(!point){feedback(L"当前画面没有可验证的对焦位置");break;}
        }
        zoomAt(1,point->cx(),point->cy());
        s.focusReturn=previous;s.focus=true;return;
    }
    case Command::Actual:
        if(s.grid)single();
        if(s.zoom==1.f){s.fit();embeddedOnly_=false;break;}
        else if(quickCrop()&&s.roi.valid()&&s.roiAngle){
            auto center=regionProjection().source(.5f,.5f);
            auto pos=projection(display(),true).project(center.x,center.y);
            zoomAt(1,pos.x,pos.y);
        }
        else zoomAt(1,s.roi.valid()?s.roi.cx():s.cx,s.roi.valid()?s.roi.cy():s.cy);
        return;
    case Command::Fit:if(s.grid)single();s.fit();embeddedOnly_=false;break;
    case Command::PinZoom:
        s.keepZoom=!s.keepZoom;
        feedback(s.keepZoom?L"切图保留缩放和位置   ·   K 取消":L"切图恢复适应窗口",1600);
        return;
    case Command::Hand:
        if(s.grid||split())return;
        if(!s.hand)clearRegion(true);
        else s.useHand(true);
        return;
    case Command::RotateCrop:{
        if(!quickCrop()||!s.roi.valid()||!frame)return;
        float angle=a.value?std::clamp(std::round(s.roiAngle*10+a.value)/10.f,-45.f,45.f):0.f;
        if(angle==s.roiAngle)return;
        auto before=position();
        s.roi=fitRotation(s.roi,imageSize(),angle);
        s.roiAngle=angle;
        commitRegion(Change::Rotate,std::move(before));
        return;
    }
    case Command::CropGuide:
        if(quickCrop()&&a.value<int(Guide::Count))
            s.guide=Guide(a.value<0?(int(s.guide)+1)%int(Guide::Count):a.value);
        return;
    case Command::CropPreview:
        if(!browsingRaw()||!frame)return;
        s.cropPreview=!s.cropPreview;
        if(hasViewableCrop())s.fit();
        return;
    case Command::CropFrame:
        if(browsingRaw()&&frame&&!s.cropPreview&&hasViewableCrop())s.showCropFrame=!s.showCropFrame;
        return;
    case Command::StraightenPreview:
        if(browsingRaw()&&frame&&!s.cropPreview){
            s.straightenPreview=!s.straightenPreview;
            if(hasViewableCrop())s.fit();
        }
        return;
    case Command::Area:beginRegion(a.value!=0);break;
    case Command::ClearArea:case Command::ExitArea:clearRegion(a.id==Command::ExitArea);return;
    case Command::HistScope:
        if(!frame || s.grid || s.survey || split())return;
        if(a.value && !canUseLocalHistogram()){
            feedback(L"请先画出裁切框或临时选框");return;
        }
        s.selection.localHistogram=a.value!=0;
        if(!s.hand)s.followRegion=s.selection.localHistogram;
        return;
    case Command::RatioLock:case Command::RatioPreset:case Command::RatioFlip:{
        if(!frame || s.grid || split())return;
        auto before=position();
        auto& options=s.selection;
        if(a.id==Command::RatioFlip&&s.classic&&!options.locked&&!s.hand){
            if(s.roi.valid()){
                // Swap the real pixel spans without applying a preset first.
                // This preserves free cropping and creates one undo step.
                auto size=imageSize();
                Aspect flipped{int(std::round(s.roi.h*size.h)),int(std::round(s.roi.w*size.w))};
                if(!flipped.valid()||flipped.w==flipped.h)return;
                s.roi=fitAspect(s.roi,size,flipped,s.roiAngle);
                if(s.roi!=before.roi)commitRegion(Change::Ratio,std::move(before));
                return;
            }
            options.locked=true;
        }
        if(a.id==Command::RatioLock)options.locked=!options.locked;
        else if(!options.locked)return;
        else if(a.id==Command::RatioFlip)options.flip();
        else if(a.value>=-1 && a.value<int(commonRatios.size())) {
            options.preset=a.value;options.reverseSource=false;
        }else return;
        if(!s.roi.valid()&&s.hand)beginRegion(false);
        auto extent=imageSize();
        s.roi=fitAspect(s.roi,extent,options.ratio(extent),s.roiAngle);
        recordRatio(std::move(before));
        return;
    }
    case Command::Help:s.help=!s.help;s.searching=false;return;
    case Command::Search:s.searching=true;return;
    case Command::ClearSearch:filterText({});return;
    case Command::FlagFilter:filter.toggleFlag(a.value);refilter();return;
    case Command::StarsFilter:filter.stars=filter.stars==a.value?0:a.value;refilter();return;
    case Command::ColorFilter:filter.color=filter.color==a.value?0:a.value;refilter();return;
    case Command::PairFilter:filter.paired=!filter.paired;refilter();return;
    case Command::ResetFilter:filter={};s.searching=false;refilter();return;
    case Command::Lock:
        s.locked=!s.locked;
        feedback(s.locked?s.unlockHint():L"防误标已解除",1250);
        marks.setting("lock",s.locked?L"1":L"0");return;
    case Command::Flag:case Command::Stars:case Command::Color:
    case Command::StepStars:case Command::StepFlag:{
        auto kind=a.id==Command::Color?Change::Color:
            a.id==Command::Stars || a.id==Command::StepStars?Change::Stars:Change::Flag;
        if(kind==Change::Stars)label.stars=a.value;
        else if(kind==Change::Color)label.color=a.value;
        else label.flag=a.value;
        int delta=a.id==Command::StepStars || a.id==Command::StepFlag?a.value:0;
        apply(label,kind,delta,a.advance);
        return;
    }
    case Command::Undo:case Command::Redo:history(a.id==Command::Redo);return;
    case Command::Jpeg:
        if(split()){feedback(L"按 E 返回单张后可切换同拍 JPEG");return;}
        if(s.grid && hasPair())single();
        if(!jpeg_)openPeer();
        return;
    case Command::Raw:
        if(jpeg_){
            auto before=position();
            jpeg_.reset();resetPhotoView();changed(false);
            record({Change::Companion,std::move(before),position()});
        }
        return;
    case Command::Embedded:
        if(!raw()||jpeg_){feedback(L"请先切换到 RAW");return;}
        if(s.grid)single();
        embeddedOnly_=s.zoom>0 || !s.hand;
        s.develop=false;s.look=0;s.compare=false;s.updateGrade();
        break;
    case Command::Develop:
        if(!raw()||jpeg_){feedback(L"请先切换到 RAW");return;}
        if(s.grid)single();
        embeddedOnly_=false;s.develop=true;s.compare=false;askFull();break;
    case Command::Look:
        if(!raw()||jpeg_) {feedback(L"外观模拟需要 RAW");return;}
        s.look=std::clamp(a.value,0,10);s.compare=false;
        if(!s.look)s.develop=false;
        if(s.grid)single();
        s.updateGrade();
        if(s.look && rapidNavigation_)askFull();
        break;
    case Command::Preset:if(s.grid)single();s.preset=std::clamp(a.value,0,4);s.compare=false;s.updateGrade();break;
    case Command::ClearCube:cancelLut();s.custom.reset();s.customName.clear();s.compare=false;s.updateGrade();break;
    case Command::ResetGrade:resetGrade();s.develop=false;break;
    case Command::Compare:
        if(s.grid)return;
        if(!adjusted()){feedback(L"当前为原始预览");return;}
        s.compare=!s.compare;break;
    case Command::Back:
        if(s.help)s.help=false;
        else if(s.searching)s.searching=false;
        else if(s.grid || split())single();
        else if(s.roi.valid())clearRegion(true);
        else if(s.compare)s.compare=false;
        else if(s.zoom>0){s.fit();embeddedOnly_=false;}
        else if(filter.active()){filter={};refilter();}
        break;
    default:return;
    }
    if(oldPreview)recordPreview(std::move(*oldPreview));
    demand();updateFrame();
}
} // namespace c2
