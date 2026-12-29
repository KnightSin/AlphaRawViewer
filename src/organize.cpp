#include "workspace.hpp"

namespace c2 {
void Workspace::project(){
    stacks.project(items_,state.reverse,[this](auto& it){return matches(it);},filtered_);
}
void Workspace::clearPicks(bool none){
    picked_.clear();commonMark_.reset();rangeEnd_=-1;deselected_=none;filmBatch_=false;
    if(state.survey)single();
}
void Workspace::updateSurvey(){
    surveyIndices_.clear();
    if(!state.survey)return;
    for(int i=0;i<count();++i)if(picked(i))surveyIndices_.push_back(i);
}
int Workspace::surveyStart() const {
    auto at=std::lower_bound(surveyIndices_.begin(),surveyIndices_.end(),index_);
    return int(at-surveyIndices_.begin())/surveyPageSize*surveyPageSize;
}
void Workspace::reconcilePicks(){
    rangeEnd_=-1;
    if(picked_.empty())return;
    // A filter, a folded stack or a rescan must never leave invisible targets.
    auto prior=std::move(picked_);picked_.clear();commonMark_.reset();
    int first=-1;
    for(int i=0;i<count();++i){
        auto& p=item(i)->photo;
        if(!prior.contains(p->cache))continue;
        if(first<0)first=i;
        picked_.emplace(p->cache,p);
    }
    if(first>=0 && !picked(index_))index_=first;
    if(prior.size()!=picked_.size())filmBatch_=false;
    if(pickedCount()<2)clearPicks();
    updateSurvey();
}
void Workspace::pick(Action action){
    if(action.id==Command::StackClear || action.id==Command::SelectNone){
        clearPicks(action.id==Command::SelectNone);demand();updateFrame();return;
    }
    if(!primary())return;
    if(deselected_&&action.id==Command::DropActive)return;
    if(split())single();
    auto add=[&](int i){
        auto& p=item(i)->photo;
        picked_.emplace(p->cache,p);
    };
    int next=index_,pos=action.value;
    commonMark_.reset();filmBatch_=false;
    if(action.id==Command::SelectAll){
        picked_.reserve(count());
        for(int i=0;i<count();++i)add(i);
        rangeEnd_=-1;
    }else if(action.id==Command::SelectFlagged||action.id==Command::KeepFlagged){
        const bool within=action.id==Command::KeepFlagged,multi=!picked_.empty();
        int first=-1;
        for(int i=0;i<count();++i){
            auto& p=item(i)->photo;
            bool included=!within || (multi?picked(i):!deselected_&&i==index_);
            if(included&&marks.get(*p).flag==1){
                add(i);if(first<0)first=i;
            }else picked_.erase(p->cache);
        }
        if(first<0){clearPicks(true);feedback(L"没有符合条件的留用照片");return;}
        if(!picked(index_))next=first;
        rangeEnd_=-1;
    }else if(action.id==Command::StackSelect || action.id==Command::DropActive){
        if(action.id==Command::DropActive)pos=index_;
        if(!has(pos))return;
        if(picked_.empty()&&!deselected_)add(index_);
        if(!picked_.erase(item(pos)->photo->cache)){
            add(pos);if(deselected_)next=pos;
        }else if(pos==index_){
            if(picked_.empty()){clearPicks(true);return;}
            for(int n=1;n<count();++n)if(picked((index_+n)%count())){next=(index_+n)%count();break;}
        }
        rangeEnd_=-1;
    }else{
        if(!has(pos))return;
        if(action.id==Command::StackRange)picked_.clear();
        if(deselected_)next=pos;
        // Arrows resize the current range without clearing unrelated Ctrl picks.
        int start=action.id==Command::ExtendRange?selectionEnd():next;
        for(int i=std::min(start,pos);i<=std::max(start,pos);++i){
            if(i<std::min(next,pos)||i>std::max(next,pos))picked_.erase(item(i)->photo->cache);
            else add(i);
        }
        rangeEnd_=pos;
    }
    deselected_=false;
    if(pickedCount()<2)clearPicks();
    updateSurvey();
    if(next!=index_){index_=next;changed(true);}
    else {demand();updateFrame();}
}
void Workspace::editQuick(bool clear,bool advance){
    if(!clear&&(!primary()||deselected_)){feedback(L"请先选择照片");return;}
    bool batch=state.grid&&pickedCount();
    bool add=!clear&&(batch?std::any_of(picked_.begin(),picked_.end(),[&](const auto& kv){
        return !marks.inQuick(*kv.second);
    }):!marks.inQuick(*primary()));
    UndoEntry entry{Change::Quick,position(),{}};
    entry.added=add;
    auto include=[&](const PhotoPtr& p){
        if(marks.inQuick(*p)!=add)entry.quickIds.push_back(p->cache);
    };
    if(clear){
        for(auto& it:items_)include(it.photo);
    }else if(batch){
        for(auto& [_,p]:picked_)include(p);
    }else include(primary());
    if(entry.quickIds.empty()){feedback(L"当前来源的快速收藏为空");return;}
    auto n=entry.quickIds.size();
    marks.setQuick(entry.quickIds,add);
    if(filter.quick)refilter();
    if(advance&&!batch&&primary()==entry.before.photo)activate(stepTo(index_+1,1));
    entry.after=position();record(std::move(entry));
    feedback(std::format(L"{} {} 张  ·  Ctrl+B 查看快速收藏",add?L"已收藏":L"已移出收藏",n),1250);
}
Mark Workspace::commonMark() const {
    if(!batchMarks())return mark();
    if(!commonMark_){
        auto result=mark();
        auto label=metadata(*primary()).label;
        for(auto& [_,p]:picked_){
            auto v=marks.get(*p);
            if(result.stars!=v.stars)result.stars=-1;
            if(result.color!=v.color || (!v.color && metadata(*p).label!=label))result.color=-1;
            if(result.flag!=v.flag)result.flag=-2;
        }
        commonMark_=result;
    }
    return *commonMark_;
}
void Workspace::revealMember(const PhotoPtr& p){
    if(!p)return;
    for(int i=0;i<total();++i)if(items_[i].photo->cache==p->cache){
        if(auto g=stacks.get(i);g&&g->collapsed&&g->cover!=i)stacks.fold(items_,i,false);
        return;
    }
}
Metadata Workspace::metadata(const Photo& p) const {
    auto it=metadata_.find(p.file.id);
    if(it!=metadata_.end())return it->second;
    return labels.fromMark(marks.get(p));
}
void Workspace::storeMetadata(const Photo& p,const Metadata& d){
    if(picked_.contains(p.cache))commonMark_.reset();
    auto m=labels.mark(d);
    if(marks.get(p)!=m)marks.set(p,m);
    if(d.empty())metadata_.erase(p.file.id);
    else metadata_[p.file.id]=d;
}
bool Workspace::changeMetadata(PhotoPtr p,const Metadata& before,const Metadata& after,unsigned bits){
    if(!(before.diff(after)&bits))return false;
    // An edit may arrive while the initial folder scan is still running.
    // Transfer old marks first so that an explicit new value always wins.
    if(marks.legacy(*p))inspectXmp(p,SyncOp::Check);
    if(!xmp.submit(p,after,SyncOp::Edit,before,bits))return false;
    if((bits&Framing)&&primary()==p)state.cropSync=CropSync::Writing;
    storeMetadata(*p,after);return true;
}
void Workspace::inspectXmp(PhotoPtr p,SyncOp op){
    if(auto old=marks.legacy(*p)){
        unsigned fields=(old->stars?Rating:0u)|(old->color?Label:0u)|(old->flag?Pick:0u);
        // Only the migration table is imported. Normal cache contents never
        // write to disk. Retire the row only after the crash journal owns it.
        if(fields){
            if(xmp.submit(p,labels.fromMark(*old),SyncOp::Migrate,{},fields))marks.migrated(p->file.id);
            return;
        }
        marks.migrated(p->file.id);
    }
    xmp.submit(p,metadata(*p),op);
}
void Workspace::watchRatings(){
    xmp.cancelChecks();bySidecar_.clear();
    bySidecar_.reserve(items_.size());
    auto current=primary();
    if(current&&current->meta.raw)inspectXmp(current,SyncOp::Check);
    for(auto& it:items_)if(it.photo->meta.raw){
        bySidecar_[lower(sidecar(it.photo->path).native())]=it.photo;
        if(it.photo!=current)inspectXmp(it.photo,SyncOp::Check);
    }
    std::erase_if(xmpErrors_,[&](auto& pair){
        auto it=bySidecar_.find(lower(sidecar(pair.second.photo->path).native()));
        return it==bySidecar_.end()||it->second->file.id!=pair.first;
    });
}
void Workspace::receiveRatings(){
    bool changedMark=false;
    for(auto& result:xmp.take()){
        auto& p=*result.photo;
        auto it=bySidecar_.find(lower(sidecar(p.path).native()));
        if(it==bySidecar_.end()||it->second->cache!=p.cache)continue;
        const bool active=primary()==it->second;
        auto known=active?metadata(p):Metadata{};
        auto old=marks.get(p);
        if(active&&(state.cropSync==CropSync::Writing||(quickCrop()&&(result.fields&Framing)))){
            bool saved=result.problem.empty()&&!result.skippedCrop&&
                !(known.diff(result.external)&Framing)&&known.orientation==result.external.orientation&&
                known.geometry==result.external.geometry;
            state.cropSync=saved?CropSync::Saved:CropSync::Idle;
        }
        if(!result.problem.empty()){
            if(result.fields){
                auto display=metadata(p);
                display.overlay(result.local,result.fields);
                storeMetadata(p,display);
            }
            auto prior=xmpErrors_.find(p.file.id);
            if(prior!=xmpErrors_.end())result.retries=prior->second.retries;
            else if(active)feedback(L"XMP 同步失败 · "+result.problem,3600);
            if(result.retries<3){
                result.retryAt=Clock::now()+(result.retries==0?750ms:result.retries==1?3s:12s);
                if(xmpRetry_==Clock::time_point{}||result.retryAt<xmpRetry_)xmpRetry_=result.retryAt;
            }
            xmpErrors_[p.file.id]=std::move(result);
        }else{
            xmpErrors_.erase(p.file.id);
            storeMetadata(p,result.external);
            if(result.skippedCrop)feedback(p.path.filename().native()+L" · 外部几何变换已改变，保留磁盘裁切",4400);
        }
        if(active){
            auto current=metadata(p);
            if((known.diff(current)&Framing)||known.orientation!=current.orientation||known.geometry!=current.geometry){
                ++state.geometryRevision;
                state.cropSync=CropSync::Idle;
                state.resetRegion();state.fit();loadCropRegion();
            }
        }
        changedMark|=old!=marks.get(p);
    }
    if(changedMark&&filter.needsMark())refilter();
    if(xmpErrors_.empty())xmpRetry_={};
}
void Workspace::retryXmp(bool force){
    auto now=Clock::now();
    xmpRetry_={};
    for(auto& [id,r]:xmpErrors_){
        if(!force&&r.retryAt==Clock::time_point{})continue;
        if(force||r.retryAt<=now){
            r.retryAt={};
            if(force)r.retries=0;
            else ++r.retries;
            inspectXmp(r.photo,SyncOp::Watch);
        }else if(xmpRetry_==Clock::time_point{}||r.retryAt<xmpRetry_)xmpRetry_=r.retryAt;
    }
}
const RatingResult* Workspace::ratingProblem(int pos,bool any) const {
    if(has(pos)){
        auto it=xmpErrors_.find(item(pos)->photo->file.id);
        if(it!=xmpErrors_.end())return &it->second;
    }
    return any&&!xmpErrors_.empty()?&xmpErrors_.begin()->second:nullptr;
}
void Workspace::stackAction(Action a){
    int pos=a.value;
    auto group=stack(pos);
    auto rebuild=[&]{stacks.rebuild(items_,state.reverse);refilter();};
    switch(a.id){
    case Command::StackAuto:
        stacks.automatic=!stacks.automatic;marks.setting("burst.auto",stacks.automatic?L"1":L"0");
        rebuild();return;
    case Command::StackInterval:
        stacks.interval=std::clamp(a.value,1,60000);marks.setting("burst.ms",std::to_wstring(stacks.interval));
        rebuild();return;
    case Command::StackCollapse:case Command::StackExpand:{
        auto coverTarget=primary();
        if(auto current=stack(index_);current&&a.id==Command::StackCollapse)
            coverTarget=items_[current->cover].photo;
        stacks.fold(items_,-1,a.id==Command::StackCollapse);refilter(true,coverTarget);return;
    }
    case Command::StackToggle:
        if(group){
            auto target=items_[group->collapsed?filtered_[pos]:group->cover].photo;
            if(!matches(items_[group->cover])&&!group->collapsed)
                for(int i:group->members)if(matches(items_[i])){target=items_[i].photo;break;}
            stacks.fold(items_,filtered_[pos],!group->collapsed);
            refilter(true,target);
        }
        return;
    case Command::StackClear:case Command::StackRange:case Command::StackAddRange:case Command::StackSelect:
    case Command::SelectAll:case Command::SelectNone:case Command::DropActive:case Command::ExtendRange:
    case Command::SelectFlagged:case Command::KeepFlagged:pick(a);return;
    case Command::MarkScope:
        if(!state.grid&&!state.survey&&!split()&&pickedCount()>1)filmBatch_=a.value!=0;
        return;
    case Command::StackGroup:case Command::StackDissolve:{
        if(scanning && !refreshing_){feedback(L"请等待扫描完成");return;}
        std::vector<int> targets;
        bool dissolve=a.id==Command::StackDissolve;
        if(dissolve && group)targets=group->members;
        else if(!dissolve){
            std::unordered_set<const Stack*> added;
            for(int i=0;i<count();++i)if(picked(i)){
                auto s=stack(i);
                if(!s)targets.push_back(filtered_[i]);
                else if(added.insert(s).second)targets.insert(targets.end(),s->members.begin(),s->members.end());
            }
        }
        if(targets.size()<2){feedback(L"按住 Ctrl 单击多张照片或照片组");return;}
        auto target=items_[targets.front()].photo;
        stacks.assign(items_,targets,dissolve);
        clearPicks();stacks.rebuild(items_,state.reverse);
        refilter(true,target);
        feedback(std::format(L"已{} · {} 张照片",dissolve?L"解除分组":L"组合",targets.size()));return;
    }
    case Command::StackCover:
        if(group){stacks.cover(items_,filtered_[pos]);feedback(L"已设为组封面");}return;
    case Command::StackCompare:
        if(group){
            clearPicks();
            auto before=position();auto left=group->cover;
            int right=filtered_[pos]!=left?filtered_[pos]:group->members[group->members[0]==left?1:0];
            bool hidden=false;
            for(int i:group->members)hidden|=!matches(items_[i]);
            if(hidden)filter={};
            stacks.fold(items_,left,false);single();project();
            comparisonGroup_=group->key;
            otherIndex_=int(std::find(filtered_.begin(),filtered_.end(),left)-filtered_.begin());
            index_=int(std::find(filtered_.begin(),filtered_.end(),right)-filtered_.begin());
            activeLeft_=false;changed(true);
            record({Change::Photo,std::move(before),position()});
            feedback(hidden?L"已清除筛选 · 组封面固定在左侧":L"组封面固定在左侧 · 方向键切换候选");
        }
        return;
    case Command::MoveRecover:{
        recoveryNotice_.clear();
        auto report=moves.recover();feedback(report.empty()?L"没有待恢复的移动":report,6000);
        reload(false);return;
    }
    default:return;
    }
}
MovePlan Workspace::previewMove(int pos,bool selection){
    if(scanning&&!refreshing_)throw Problem("请等待扫描完成");
    if(!has(pos)||deselected_)throw Problem("请先选择照片");
    auto target=item(pos)->photo;
    auto previous=pickedCount();
    xmp.flush();receiveRatings();
    if(!has(pos)||item(pos)->photo->cache!=target->cache||previous!=pickedCount())
        throw Problem("列表已变化，请重新选择");
    std::vector<Item> items;
    int visible=0;
    if(selection){
        if(pickedCount()){
            if(!picked(pos))throw Problem("选择已更改，请重新预览");
            for(int i=0;i<count();++i)if(picked(i))items.push_back(*item(i));
            if(items.size()!=pickedCount())throw Problem("文件存在重复引用，请单独移动");
        }else items.push_back(*item(pos));
        visible=int(items.size());
    }else{
        auto group=stack(pos);
        if(!group)throw Problem("请选择照片组");
        for(auto i:group->members){
            items.push_back(items_[i]);visible+=matches(items_[i])?1:0;
        }
    }
    for(auto& it:items)if(xmpErrors_.contains(it.photo->file.id))
        throw Problem("存在 XMP 同步失败的照片，请先重试同步");
    auto plan=planMove(std::move(items));plan.visible=visible;plan.selection=selection;return plan;
}
void Workspace::commitMove(MovePlan plan){
    if(plan.photos.empty())throw Problem("请选择照片");
    if(plan.selection){
        if(deselected_||!primary()||plan.photos.size()!=std::max<size_t>(1,pickedCount()))
            throw Problem("选择已更改，请重新预览");
        for(auto& it:plan.photos){
            auto found=picked_.find(it.photo->cache);
            auto p=found==picked_.end()?primary():found->second;
            if(p->cache!=it.photo->cache || !samePath(p->path,it.photo->path))
                throw Problem("照片已更改，请重新预览");
        }
    }else{
        const Stack* current=nullptr;
        for(int i=0;i<total();++i)if(items_[i].photo->cache==plan.photos.front().photo->cache){
            current=stacks.get(i);break;
        }
        if(!current||current->members.size()!=plan.photos.size())throw Problem("组内张数已变化，请重新预览");
        for(size_t i=0;i<plan.photos.size();++i){
            auto& member=items_[current->members[i]];
            if(member.photo->cache!=plan.photos[i].photo->cache ||
                !samePath(member.photo->path,plan.photos[i].photo->path))
                throw Problem("组内成员已变化，请重新预览");
        }
    }
    auto step=std::make_shared<MovePlan>(std::move(plan));
    auto before=position();
    relocateGroup(*step,false,false);
    record({Change::Files,std::move(before),position(),{},{},{},step});
    feedback(std::format(L"已移动 {} 张照片 · {} 个文件 · Ctrl+Z 撤销",step->photos.size(),step->files.size()),4200);
}
void Workspace::relocateGroup(MovePlan& plan,bool reverse,bool replay){
    xmp.cancelChecks();xmp.flush();receiveRatings();
    try{
        for(auto& it:plan.photos)if(xmpErrors_.contains(it.photo->file.id))throw Problem("存在 XMP 同步失败的照片，请先重试同步");
        if(!marks.flush())throw Problem("本地标记尚未保存，请先重试");
        moves.execute(plan,reverse,replay);
    }catch(...){watchRatings();throw;}
    remapFiles(plan,reverse);
}
void Workspace::remapFiles(const MovePlan& plan,bool reverse){
    auto from=reverse?plan.target():plan.parent,to=reverse?plan.parent:plan.target();
    std::unordered_set<std::string> ids;
    std::unordered_set<std::wstring> names;
    for(auto& it:plan.photos)ids.insert(it.photo->file.id);
    for(auto& file:plan.files)names.insert(lower(file.name.native()));
    auto remap=[&](PhotoPtr& p){
        if(!p||!samePath(p->path.parent_path(),from)||!names.contains(lower(p->path.filename().native())))return;
        auto copy=std::make_shared<Photo>(*p);copy->path=to/p->path.filename();copy->prepare();p=copy;
    };
    remap(jpeg_);
    for(auto& queue:{&undo_,&redo_})for(auto& step:*queue)
        for(auto place:{&step.before,&step.after}){remap(place->photo);remap(place->peer);remap(place->other);}
    for(auto& it:items_)if(ids.contains(it.photo->file.id)){
        remap(it.photo);
        if(!it.companion.empty())it.companion=to/it.companion.filename();
        auto mark=marks.get(*it.photo);
        if(mark!=Mark{})marks.set(*it.photo,mark);
    }
    if(browse.source!=Source::Library){
        browse.source=source;
        browse.linked.clear();
        for(auto& it:items_)if(!samePath(it.photo->path.parent_path(),browse.location))browse.linked.push_back(it.photo->path);
    }
    lastMove=to;
    try{
        if(fs::exists(data/L"index.sqlite3")){
            Db db(data/L"index.sqlite3");Transaction tx(db);
            Statement upd(db,"UPDATE photos SET path=?,pair=? WHERE id=? AND path=?");
            for(auto& it:plan.photos){
                auto name=it.photo->path.filename();
                upd.bind(1,(to/name).native());upd.bind(2,it.companion.empty()?std::wstring{}:(to/it.companion.filename()).native());
                upd.bind(3,it.photo->file.id);upd.bind(4,(from/name).native());upd.run();
            }
            tx.commit();
        }
    }catch(const std::exception& e){warning=L"索引将重新扫描 · "+wide(e.what());}
    stacks.rebuild(items_,state.reverse);refilter();watchRatings();
    if(browse.live || browse.source==Source::Library)reload(false);
}
}
