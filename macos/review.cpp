#include "browser.hpp"

namespace alpha {
const Review& Browser::record(const Photo* p) const {
    static const Review blank;
    auto it=reviews_.find(p);
    return it==reviews_.end()?blank:it->second;
}
void Browser::load(const PhotoPtr& p,Review entry){
    if(!p || !p->meta.raw)return;
    reviews_[p.get()]=std::move(entry);
    common_.reset();
}
bool Browser::accepts(const PhotoPtr& p) const {
    if(!filter_.active())return true;
    auto& r=review(p);
    if(filter_.byMark() && !r.problem.empty())return false;
    return filter_.match(*p,filter_.byMark()?r.tags.mark(colors):Mark{},paired(p));
}
void Browser::project(PhotoPtr target,bool first){
    auto previous=current(),fixed=at(other_),tail=at(rangeEnd_);
    bool selectFirst=!previous || !picks_.empty();
    if(!target && !first)target=previous;
    int fallback=first?0:index_,candidate=-1,anchor=-1;
    auto chosen=std::move(picks_);
    picks_.clear();items_.clear();common_.reset();
    index_=other_=rangeEnd_=-1;
    for(auto& p:all_){
        if(!accepts(p))continue;
        int i=count();
        if(p==target)index_=i;
        if(p==fixed)other_=i;
        if(p==tail)rangeEnd_=i;
        if(chosen.contains(p.get())){
            if(anchor<0)anchor=i;
            picks_.insert(p.get());
        }
        items_.push_back(p);
    }
    grid.arrange(grid.width,grid.height,count());
    if(index_<0 && count())index_=anchor>=0?anchor:std::clamp(fallback,0,count()-1);
    if(split() && index_==other_ && count()>1){
        // Never display the fixed photo twice if a mark removes the candidate.
        for(int i=0;i<count();++i){
            if(i==other_ || (selectedCount()>1 && !picked(i)))continue;
            if(candidate<0 || std::abs(i-fallback)<std::abs(candidate-fallback))candidate=i;
        }
        if(candidate>=0)index_=candidate;
    }
    if(split() && (other_<0 || index_==other_)){
        mode_=Mode::Single;activeLeft_=false;other_=-1;
    }
    if(chosen.size()!=picks_.size() || !picked(index_))scope(false);
    if(!picked(index_)){
        picks_.clear();rangeEnd_=-1;
        if(selectFirst && current())picks_.insert(current().get());
    }
    if(current()!=previous)jpeg_.reset();
    if(!current()){
        first_=0;view.fit();dimensions(view,{});images.demand({});
        return;
    }
    if(current()!=previous && !keepZoom && !split())view.fit();
    if(current()!=previous || inGrid())refresh();
    else {reveal();demand();}
}
void Browser::filter(Filter next){
    bool search=filter_.query!=next.query;
    paused_.reset();filter_=std::move(next);project({},search);
}
void Browser::pauseFilter(){
    if(paused_){filter_=std::move(*paused_);paused_.reset();}
    else if(filter_.active()){paused_=std::move(filter_);filter_={};}
    else return;
    project();
}
void Browser::reverse(){
    reverse_=!reverse_;std::reverse(all_.begin(),all_.end());project();
}
bool Browser::canEdit() const {
    if(locked || picks_.empty() || !current())return false;
    if(!batch())return current()->meta.raw && review(current()).problem.empty();
    return std::any_of(picks_.begin(),picks_.end(),[&](auto p){
        auto it=reviews_.find(p);
        return p->meta.raw && (it==reviews_.end() || it->second.problem.empty());
    });
}
Mark Browser::commonMark() const {
    if(!current() || picks_.empty())return {};
    if(!batch())return review(current()).tags.mark(colors);
    if(common_)return *common_;
    std::optional<Mark> result;
    std::string label;
    for(auto p:picks_){
        if(!p->meta.raw)continue;
        auto it=reviews_.find(p);
        if(it!=reviews_.end() && !it->second.problem.empty())continue;
        const auto& tags=it==reviews_.end()?review({}).tags:it->second.tags;
        auto value=tags.mark(colors);
        if(!result){result=value;label=tags.label;continue;}
        if(result->stars!=value.stars)result->stars=-1;
        if(result->flag!=value.flag)result->flag=-2;
        if(result->color!=value.color || (!value.color && label!=tags.label))result->color=-1;
    }
    common_=result.value_or(Mark{});
    return *common_;
}
Browser::Position Browser::position() const{
    return {current(),at(other_),mode_,activeLeft_,bool(jpeg_),view.zoom,view.cx,view.cy};
}
void Browser::remember(Step step){
    redo_.clear();
    bool mark=bool(step.mark);
    undo_.push_back(std::move(step));
    if(undo_.size()>2048)undo_.pop_front();
    if(!mark)return;
    // Keep the original sidecar memory bounds even for a mixed history.
    size_t edits=0,marks=0;
    for(auto& item:undo_)if(item.mark){edits+=item.mark->edits.size();++marks;}
    while(marks>1 && (marks>80 || edits>50000)){
        if(auto& old=undo_.front().mark){edits-=old->edits.size();--marks;}
        undo_.pop_front();
    }
}
bool Browser::navigate(int index,bool repeat){
    auto before=position();
    if(!select(index))return false;
    if(!before.photo || before.photo==current())return true;
    if(repeat && redo_.empty() && navigationStep(false) && undo_.back().after.photo==before.photo &&
       undo_.back().after.mode==before.mode && undo_.back().after.peer==before.peer){
        undo_.back().after=position();
        if(undo_.back().before.photo==current())undo_.pop_back();
    }else remember({{},std::move(before),position()});
    return true;
}
bool Browser::navigationStep(bool redo) const{
    const auto& stack=redo?redo_:undo_;
    return !stack.empty() && !stack.back().mark;
}
bool Browser::replayNavigation(bool redo){
    if(!navigationStep(redo))return false;
    auto& from=redo?redo_:undo_;
    auto step=std::move(from.back());from.pop_back();
    auto& target=redo?step.after:step.before;
    auto find=[&](const PhotoPtr& p){
        if(!p)return -1;
        auto at=std::find(items_.begin(),items_.end(),p);
        return at==items_.end()?-1:int(at-items_.begin());
    };
    int index=find(target.photo),peer=find(target.peer);
    // Preserve the current filter. A hidden or removed target cannot fall
    // through into an older edit or be replaced by its former neighbour.
    if(index<0 || (target.peer && peer<0))return false;
    other_=-1;
    mode_=target.mode;
    activate(index);
    other_=peer;activeLeft_=target.left;
    jpeg_=target.jpeg && paired(target.photo)?companions_.at(target.photo.get()):PhotoPtr{};
    view.zoom=target.zoom;view.cx=target.cx;view.cy=target.cy;
    refresh();
    (redo?undo_:redo_).push_back(std::move(step));
    return true;
}
void Browser::autoStep(){
    if(current())select(stepTo(index_+1,1));
}
void Browser::apply(const Action& action,bool advance,PhotoPtr target){
    auto original=current();
    common_.reset();
    for(auto& edit:action.edits){
        auto& state=reviews_[edit.photo.get()];
        state.tags.copy(edit.after,action.field);
        ++state.pending;
    }
    if(filter_.byMark() || (target && target!=original))project(target);
    // An edit may already have removed this item from a filtered roll.
    if(advance && current()==original)autoStep();
}
Changes Browser::edit(Field field,int value,bool step,bool advance){
    if(!canEdit())return {};
    auto action=std::make_shared<Action>();
    action->field=field;action->anchor=current();
    auto add=[&](const PhotoPtr& p){
        auto& r=review(p);
        if(!p->meta.raw || !r.problem.empty()){++action->skipped;return;}
        auto desired=r.tags;
        int v=value;
        if(step)v+=field==Field::Stars?std::max(0,desired.rating):desired.flag;
        desired.change(field,v,colors);
        if(desired==r.tags)return;
        auto path=r.sidecar.empty()?fs::path(p->path).replace_extension(".xmp"):r.sidecar;
        action->edits.push_back({p,std::move(path),r.tags,std::move(desired)});
    };
    if(batch()){
        advance=false;
        for(auto& p:items_)if(picks_.contains(p.get()))add(p);
    }else add(current());
    if(action->edits.empty()){
        if(advance)autoStep();
        return action;
    }
    apply(*action,advance);
    remember({action});
    return action;
}
Changes Browser::history(bool redo){
    if(!canUndo(redo) || navigationStep(redo))return {};
    auto& from=redo?redo_:undo_;
    auto original=from.back().mark;
    (redo?undo_:redo_).push_back(std::move(from.back()));from.pop_back();
    Changes changes=original;
    if(!redo){
        auto inverse=std::make_shared<Action>(*original);
        for(auto& e:inverse->edits)std::swap(e.before,e.after);
        changes=inverse;
    }
    apply(*changes,false,original->anchor);
    return changes;
}
void Browser::complete(const Action& action,const std::vector<Outcome>& results){
    bool changed=false;
    for(size_t i=0;i<action.edits.size();++i){
        auto it=reviews_.find(action.edits[i].photo.get());
        if(it==reviews_.end() || !it->second.pending)continue;
        auto& r=it->second;
        auto& result=results.at(i);
        --r.pending;
        if(!result.problem.empty()){
            undo_.clear();redo_.clear();
            r.problem=result.problem;
            changed=true;
        }
        if(!r.pending && result.actual!=r.tags){r.tags=result.actual;changed=true;}
    }
    if(changed){common_.reset();if(filter_.byMark())project();}
}
} // namespace alpha
