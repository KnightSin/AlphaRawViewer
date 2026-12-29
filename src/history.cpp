#include "workspace.hpp"

namespace c2 {
namespace {
bool sameVersion(const PhotoPtr& a,const PhotoPtr& b) {
    return a==b || (a && b && a->cache==b->cache);
}
bool sameItem(const PhotoPtr& a,const PhotoPtr& b) {
    return a==b || (sameVersion(a,b) && a && b && a->path==b->path);
}
}
Workspace::Position Workspace::position() const {
    return {primary(),jpeg_,index_,filter,state.roi,state.selection,state.hand,state.zoom,state.cx,state.cy,
        otherPhoto(),otherIndex_,activeLeft_,state.temporary,state.roiAngle};
}
Workspace::PreviewState Workspace::previewState() const {
    return {state.develop,state.look,state.preset,state.custom,state.customName,embeddedOnly_};
}
void Workspace::record(UndoEntry entry) {
    // No decoded images, device resources or worker callbacks are kept here.
    undo_.push_back(std::move(entry));
    if(undo_.size()>2048)undo_.pop_front();
    redo_.clear();
    if(historyNotice){historyNotice=0;toast.clear();}
    dirty_=true;
}
void Workspace::recordPreview(PreviewState old){
    auto value=previewState();
    if(value==old || !primary())return;
    auto here=position();
    record({Change::Preview,here,here,{},{},std::pair{std::move(old),std::move(value)}});
}
void Workspace::recordRatio(Position before){
    if(!before.roi.valid())return;
    if(before.selection==state.selection){state.roi=before.roi;return;}
    commitRegion(Change::Ratio,std::move(before));
}
void Workspace::finishRegion(const RegionDrag& gesture) {
    if(!primary() || !state.roi.valid() || (gesture.initial==state.roi && gesture.angle==state.roiAngle))return;
    auto before=position();before.roi=gesture.initial;before.angle=gesture.angle;
    Change kind=gesture.grip.turning()?Change::Rotate:
        gesture.grip.kind==Grip::Move?Change::Move:gesture.grip.kind==Grip::Resize?Change::Resize:
        before.roi.valid()?Change::Replace:Change::Create;
    commitRegion(kind,std::move(before));
}
void Workspace::clearRegion(bool exit){
    auto before=position();
    bool saved=quickCrop();
    state.resetRegion();
    if(exit)state.useHand(true);
    // Leaving the crop tool does not delete a committed crop or consume Undo.
    if(exit&&saved){
        state.cropSync=CropSync::Idle;
        if(before.roi.valid())state.fit();
        return;
    }
    if(before.roi.valid())commitRegion(Change::Clear,std::move(before));
}

int Workspace::locate(const Position& where) const {
    if(!where.photo)return -1;
    if(auto i=item(where.hint);i && sameItem(i->photo,where.photo))return where.hint;
    if(sameItem(primary(),where.photo))return index_;
    // Sorting, a live scan or a rename may have moved the photo. Never trust
    // an old array index or apply a step to a replacement with the same name.
    int renamed=-1;
    for(int n=0;n<count();++n){
        auto& candidate=item(n)->photo;
        if(!sameVersion(candidate,where.photo))continue;
        if(candidate->path==where.photo->path)return n;
        if(renamed<0)renamed=n;
    }
    return renamed;
}
bool Workspace::resolve(Position& where) const {
    if(!where.photo)return true;
    int index=locate(where);
    auto match=item(index);
    if(!match)for(auto& it:items_){
        if(!sameVersion(it.photo,where.photo))continue;
        if(!match)match=&it;
        if(it.photo->path==where.photo->path){match=&it;break;}
    }
    if(!match)return false;
    if(where.peer){
        if(match->companion.empty() || !samePath(match->companion,where.peer->path))return false;
        // The companion is stored as a path only in the catalog. A different
        // JPEG can replace it without changing the ARW file's version.
        if(!sameItem(where.peer,jpeg_) || where.photo!=match->photo){
            try{if(Input(match->companion).version()!=where.peer->file)return false;}
            catch(const Problem&){return false;}
        }
    }
    where.photo=match->photo;where.hint=index;
    return true;
}
void Workspace::restorePosition(const Position& where,const UndoEntry& step) {
    if(!where.photo)return; // Filtering the last match can leave an empty list.
    const bool different=!sameItem(primary(),where.photo);
    if(step.kind==Change::Photo && step.before.filter!=step.after.filter &&
       (filter==step.before.filter || filter==step.after.filter) && filter!=where.filter){
        filter=where.filter;
        refilter(true,where.photo);
    }
    int target=locate(where);
    if(target<0 && stacks.count()){
        revealMember(where.photo);refilter(true,where.photo);target=locate(where);
    }
    if(target<0 && filter.active()){
        filter=where.filter;
        refilter(true,where.photo);target=locate(where);
        if(target<0 && filter.active()){filter={};refilter(true,where.photo);target=locate(where);}
    }
    if(target<0)return;
    bool switchPhoto=target!=index_ || !sameItem(jpeg_,where.peer);
    bool navigation=step.kind==Change::Photo || step.kind==Change::Companion;
    bool region=step.changesRegion();
    // A mark can remove a photo from a filtered list. Putting it back and
    // recovering its region is part of the mark operation, not a second step.
    bool automatic=step.changesMark() && !sameItem(step.before.photo,step.after.photo);
    if(switchPhoto){
        if(target!=index_)direction_=target<index_?-1:1;
        index_=target;jpeg_=where.peer;
    }
    if(different || switchPhoto || navigation || region || automatic) {
        state.compare=false;
        state.roi=where.roi;state.roiAngle=where.angle;
        if(state.hand!=where.hand||state.temporary!=where.temporary)state.useHand(where.hand);
        state.temporary=where.temporary;
        if(region || where.roi.valid()){
            bool local=state.selection.localHistogram;
            state.selection=where.selection;
            state.selection.localHistogram=local;
        }
        if(region || (state.grid && where.peer))single();
        if(!state.grid && !region && (navigation || automatic || different))
            restoreOther(where.other,where.otherHint,where.left);
        if(different || switchPhoto || navigation || automatic || (region&&step.edit)) {
            state.cx=where.cx;state.cy=where.cy;state.zoom=where.zoom;
        }
    }
    if(switchPhoto)changed(false);
    else if(different || navigation || region || step.preview){demand();updateFrame();}
}

std::wstring Workspace::describe(const UndoEntry& step,bool forward) const {
    const auto& goal=forward?step.after:step.before;
    auto value=forward?step.newMark:step.oldMark;
    const auto& photo=step.changesMark()?step.before.photo:goal.peer?goal.peer:goal.photo;
    std::wstring action;
    switch(step.kind){
    case Change::Quick:return std::format(L"{} {} 张照片",step.added==forward?L"加入快速收藏":L"移出快速收藏",step.quickIds.size());
    case Change::Files:return std::format(L"{}{} · {} 张",forward?L"移动":L"移回",
        step.files->selection?L"所选照片":L"整组",step.files->photos.size());
    case Change::Photo:action=L"选择照片";break;
    case Change::Companion:action=goal.peer?L"查看同拍 JPEG":L"查看 RAW";break;
    case Change::Stars:action=value.stars?std::format(L"评分 {} 星",value.stars):L"清除评分";break;
    case Change::Color:{
        constexpr std::wstring_view colors[]{L"清除颜色",L"红色标签",L"黄色标签",L"绿色标签",L"蓝色标签",L"紫色标签"};
        action=colors[value.color];break;
    }
    case Change::Flag:action=value.flag>0?L"旗标设为留用":value.flag<0?L"旗标设为排除":L"清除旗标";break;
    case Change::Create:action=forward?L"新建选框":L"取消新建选框";break;
    case Change::Replace:action=forward?L"重画选框":L"还原上一个选框";break;
    case Change::Move:action=forward?L"移动选框":L"还原选框位置";break;
    case Change::Resize:action=forward?L"缩放选框":L"还原选框大小";break;
    case Change::Rotate:action=std::format(L"旋转至 {:.1f}°",goal.angle);break;
    case Change::Clear:action=forward?L"清除选框":L"恢复选框";break;
    case Change::Ratio:{
        auto& options=goal.selection;
        auto ratio=options.ratio(imageSize());
        action=!options.locked?L"解除比例锁定":!options.preset?(options.reverseSource?L"原图反向":L"原图比例"):
            L"比例 "+ratioText(ratio);
        break;
    }
    case Change::Preview:{
        const auto& v=forward?step.preview->second:step.preview->first;
        bool rawPhoto=goal.photo && goal.photo->meta.raw && !goal.peer;
        action=rawPhoto?(v.develop||v.look?L"RAW预览":goal.photo->meta.rawPreviewOnly?L"快速预览":L"机内预览"):L"JPEG 预览";
        if(rawPhoto && v.look)action+=L" "+std::wstring(cameraLooks(goal.photo->meta.brand()).names[v.look]);
        if(v.preset)action+=L" "+std::wstring(presetNames[v.preset]);
        if(v.custom)action+=L" "+v.name;
        break;
    }
    }
    if(!step.batch.empty()){
        auto field=step.kind==Change::Flag?L"旗标":step.kind==Change::Stars?L"评分":L"颜色";
        return std::format(L"{} {} 张照片的{}",forward?L"重做":L"恢复",step.batch.size(),field);
    }
    if(step.changesRegion()&&step.edit)action=L"裁切 · "+action;
    if(photo)action+=L"   ·   "+photo->path.filename().native();
    return action;
}
std::wstring Workspace::historyHint(bool forward) const {
    auto& list=forward?redo_:undo_;
    std::wstring text=forward?L"前进   Ctrl+Shift+Z":L"后退   Ctrl+Z";
    if(list.empty())return text+L"   ·   暂无记录";
    if(state.locked && list.back().changesMark())return text+L"   ·   "+state.unlockHint();
    return text+L"   ·   "+describe(list.back(),forward);
}
bool Workspace::replayBatch(UndoEntry& entry,bool forward){
    // Resolve every member before submitting even the first write. Never
    // retarget a previous action to the current selection or a replacement.
    std::unordered_map<std::string,PhotoPtr> originals;
    originals.reserve(entry.batch.size());
    for(auto& item:entry.batch)originals.try_emplace(item.photo->cache);
    for(auto& item:items_){
        auto found=originals.find(item.photo->cache);
        if(found!=originals.end())found->second=item.photo;
    }
    receiveRatings();
    for(auto& item:entry.batch){
        auto original=originals.at(item.photo->cache);
        if(!original)return false;
        item.photo=std::move(original);
        auto& e=item.edit;
        if(metadata(*item.photo).diff(forward?e.before:e.after)&e.fields)return false;
    }
    for(auto& item:entry.batch){
        auto& e=item.edit;
        auto was=metadata(*item.photo),value=was;
        value.overlay(forward?e.after:e.before,e.fields);
        changeMetadata(item.photo,was,value,e.fields);
    }
    if(filter.needsMark())refilter();
    return true;
}
void Workspace::history(bool forward) {
    auto& from=forward?redo_:undo_;
    auto& to=forward?undo_:redo_;
    auto notify=[&](std::wstring text){
        feedback(std::move(text),1570);
        historyNotice=forward?1:-1;
    };
    if(from.empty()){notify(forward?L"没有可前进的步骤":L"没有可后退的步骤");return;}
    auto& entry=from.back();
    if(entry.files){
        try{relocateGroup(*entry.files,!forward,true);}
        catch(const std::exception& e){feedback(L"未移动 · "+wide(e.what()),6000);return;}
        notify((forward?L"前进   ·   ":L"后退   ·   ")+describe(entry,forward));
        to.push_back(std::move(entry));from.pop_back();return;
    }
    if(entry.changesMark() && state.locked){notify(state.unlockHint());return;}
    if(entry.kind==Change::Quick){
        marks.setQuick(entry.quickIds,forward==entry.added);
        if(filter.quick)refilter();
        if(entry.before.photo!=entry.after.photo){
            auto& target=forward?entry.after:entry.before;
            if(target.photo && resolve(target)){
                int pos=locate(target);
                if(pos>=0)activate(pos);
            }
        }
        notify(describe(entry,forward));to.push_back(std::move(entry));from.pop_back();return;
    }
    if(!entry.batch.empty()){
        if(!replayBatch(entry,forward)){
            from.pop_back();notify(L"原片或标记已改变 · 已跳过整批操作");return;
        }
        notify(describe(entry,forward));to.push_back(std::move(entry));from.pop_back();return;
    }
    auto& goal=forward?entry.after:entry.before;
    if(!resolve(goal) || (forward && entry.changesMark() && !resolve(entry.before))){
        from.pop_back();
        notify(L"照片已移出或发生变化，已跳过该步骤");return;
    }
    if(entry.changesMark()){
        auto p=entry.before.photo;
        auto current=metadata(*p);
        auto& edit=*entry.edit;
        auto& expected=forward?edit.before:edit.after;
        if((current.diff(expected)&edit.fields)||(edit.fields==Framing&&
           (current.orientation!=expected.orientation||current.geometry!=expected.geometry))){
            from.pop_back();notify(L"外部元数据已更新 · 已跳过过期操作");return;
        }
        auto value=current;
        value.overlay(forward?edit.after:edit.before,edit.fields);
        if(!changeMetadata(p,current,value,edit.fields))return;
        if(filter.needsMark())refilter();
    }else if(entry.preview){
        cancelLut();
        const auto& v=forward?entry.preview->second:entry.preview->first;
        state.develop=v.develop;state.look=v.look;state.preset=v.preset;embeddedOnly_=v.embeddedOnly;
        state.custom=v.custom;state.customName=v.name;state.compare=false;
        state.updateGrade();
    }
    if(!sameItem(primary(),goal.photo)&&!picked_.contains(goal.photo?goal.photo->cache:std::string{}))clearPicks();
    restorePosition(goal,entry);
    notify((forward?L"前进   ·   ":L"后退   ·   ")+describe(entry,forward));
    to.push_back(std::move(from.back()));from.pop_back();
}
} // namespace c2
