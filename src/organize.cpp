#include "workspace.hpp"

namespace c2 {
void Workspace::project(){
    stacks.project(items_,state.reverse,[this](auto& it){return matches(it);},filtered_);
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
    case Command::StackClear:picked_.clear();anchor_=-1;return;
    case Command::StackRange:case Command::StackSelect:{
        if(!has(pos)||!item(pos)->photo->meta.raw)return;
        int start=a.id==Command::StackRange?(has(anchor_)?anchor_:index_):pos;
        for(int i=std::min(start,pos);i<=std::max(start,pos);++i)if(has(i)){
            auto& id=item(i)->photo->file.id;
            if(a.id!=Command::StackSelect||!picked_.erase(id))picked_.insert(id);
        }
        if(a.id==Command::StackSelect)anchor_=pos;
        return;
    }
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
        picked_.clear();anchor_=-1;stacks.rebuild(items_,state.reverse);
        refilter(true,target);
        feedback(std::format(L"已{} · {} 张照片",dissolve?L"解除分组":L"组合",targets.size()));return;
    }
    case Command::StackCover:
        if(group){stacks.cover(items_,filtered_[pos]);feedback(L"已设为组封面");}return;
    case Command::StackCompare:
        if(group){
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
MovePlan Workspace::previewMove(int pos){
    if(scanning&&!refreshing_)throw Problem("请等待扫描完成");
    auto group=stack(pos);
    if(!group)throw Problem("请选择照片组");
    xmp.flush();receiveRatings();
    std::vector<Item> items;
    int visible=0;
    for(auto i:group->members){
        if(xmpErrors_.contains(items_[i].photo->file.id))throw Problem("组内有 XMP 同步失败，恢复同步后再移动");
        items.push_back(items_[i]);visible+=matches(items_[i])?1:0;
    }
    auto plan=planMove(std::move(items));plan.visible=visible;return plan;
}
void Workspace::commitMove(MovePlan plan){
    if(plan.photos.size()<2)throw Problem("照片组已改变，请重新预览");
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
    auto step=std::make_shared<MovePlan>(std::move(plan));
    auto before=position();
    relocateGroup(*step,false,false);
    record({Change::Files,std::move(before),position(),{},{},{},step});
    feedback(std::format(L"已移动 {} 张照片 · {} 个文件 · Ctrl+Z 撤销",step->photos.size(),step->files.size()),4200);
}
void Workspace::relocateGroup(MovePlan& plan,bool reverse,bool replay){
    xmp.cancelChecks();xmp.flush();receiveRatings();
    try{
        for(auto& it:plan.photos)if(xmpErrors_.contains(it.photo->file.id))throw Problem("组内有 XMP 同步失败，恢复同步后再移动");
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
    if(browse.source==Source::Folder){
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
