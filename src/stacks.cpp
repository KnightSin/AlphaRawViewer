#include "stacks.hpp"
#include <bcrypt.h>
#include <execution>
namespace c2 {
FileNo fileNumber(const fs::path& path) {
    auto stem=path.stem().native();
    constexpr std::wstring_view numbers=L"0123456789";
    auto part=[&](size_t start,size_t count){
        auto digits=stem.substr(start,count);
        return FileNo{stem.substr(0,start),digits,_wtoi(digits.c_str())};
    };
    // A renamed shot can carry a location, date or export counter after the
    // original camera filename. Keep the prefix (including any camera tag).
    auto name=lower(stem);
    for(size_t start=0;(start=name.find_first_of(numbers,start))!=name.npos;){
        size_t end=name.find_first_not_of(numbers,start);
        if(end==name.npos)end=name.size();
        if(end-start==4||end-start==5){
            std::wstring_view prefix(name.data(),start);
            if(prefix.ends_with(L'_')||prefix.ends_with(L'-'))prefix.remove_suffix(1);
            if(prefix.ends_with(L"dsc")||prefix.ends_with(L"dscf")||prefix.ends_with(L"dscn")||
                prefix.ends_with(L"img")||prefix.ends_with(L"_mg"))return part(start,end-start);
        }
        start=end;
    }
    auto start=stem.find_last_not_of(numbers)+1;
    auto count=stem.size()-start;
    if(!count||count>9)return {stem,{},-1};
    auto result=part(start,count);
    if(count==8){
        int n=result.number;
        using namespace std::chrono;
        if(n>=19000101&&n<=21991231&&(year{n/10000}/(n/100%100)/(n%100)).ok())return {stem,{},-1};
    }
    return result;
}
namespace {
// Most consecutive shots use the exact same directory spelling. Compare
// that prefix in-place before constructing paths for the Windows fallback.
bool identicalFolder(const fs::path& a,const fs::path& b){
    std::wstring_view l=a.native(),r=b.native();
    auto n=l.find_last_of(L"/\\");
    return n!=l.npos && n==r.find_last_of(L"/\\") && l.substr(0,n+1)==r.substr(0,n+1);
}
bool sameCamera(const Meta& l,const Meta& r){
    return l.model==r.model && l.make==r.make && l.cameraSerial==r.cameraSerial;
}
}
bool sameBurst(const Photo& a,const Photo& b,int ms) {
    auto& l=a.meta;auto& r=b.meta;
    if(!l.raw||!r.raw||l.model.empty()||!sameCamera(l,r)||
        (l.burstId>=0 && r.burstId>=0 && l.burstId!=r.burstId)||
        l.sequence==0||r.sequence==0||r.sequence==1||
        (!identicalFolder(a.path,b.path)&&!samePath(a.path.parent_path(),b.path.parent_path())))return false;
    auto adjacent=[&]{
        auto x=fileNumber(a.path),y=fileNumber(b.path);
        return x.number>=0 && x.number+1==y.number && lower(x.prefix)==lower(y.prefix);
    };
    auto left=l.captureTimeMs(),right=r.captureTimeMs();
    const bool grouped=l.burstId>=0&&l.burstId==r.burstId;
    const bool numbered=l.sequence>0&&r.sequence>0;
    if(numbered&&r.sequence<=l.sequence)return false;
    if(left<0||right<0)return grouped||(numbered&&r.sequence-l.sequence==1&&adjacent());
    auto gap=right-left;
    if(gap<0||gap>std::max(ms,10000))return false;
    // A frame number restarts for every shutter press. A group identifier
    // or successive frame numbers are stronger evidence than the filename.
    if(grouped)return true;
    if(numbered)return r.sequence-l.sequence==1||gap<=ms;
    if(gap>ms)return false;
    if(gap>0&&!l.subSecond.empty()&&!r.subSecond.empty())return true;
    if(l.sequence==Meta::continuous&&r.sequence==Meta::continuous)return true;
    // Whole seconds or an exact timestamp tie alone cannot establish a burst.
    return (l.when==r.when||ms>=1000)&&adjacent();
}
namespace {
std::wstring cameraKey(const Photo& p){
    return lower(p.path.parent_path().native())+L"\n"+p.meta.make+L"\n"+p.meta.model+L"\n"+p.meta.cameraSerial;
}
bool tied(const Meta& a,const Meta& b){
    return a.when==b.when&&a.fraction()==b.fraction()&&a.burstId==b.burstId;
}
}
void orderPhotos(std::vector<Item>& items){
    std::sort(items.begin(),items.end(),[](const Item& a,const Item& b){return earlier(a.photo,b.photo);});
    // Two shutter presses in a single coarse clock tick can both start at 1.
    // Sorting all their ordinals together would interleave the two bursts.
    for(size_t i=0;i<items.size();){
        auto& first=items[i].photo->meta;
        size_t end=i+1;
        while(end<items.size()&&tied(first,items[end].photo->meta))++end;
        if(end-i>1&&!first.when.empty()&&first.burstId<0){
            std::unordered_map<std::wstring,int> last;
            for(size_t j=i;j<end;++j){
                auto& p=*items[j].photo;
                if(p.meta.sequence<=0)continue;
                auto& prev=last[cameraKey(p)];
                if(prev==p.meta.sequence){
                    std::sort(items.begin()+i,items.begin()+end,[](auto& a,auto& b){
                        return a.photo->path.native()<b.photo->path.native();
                    });
                    break;
                }
                prev=p.meta.sequence;
            }
        }
        i=end;
    }
}
namespace {
bool needsSample(const Photo& a,const Photo& b){
    return !a.meta.when.empty()&&a.meta.sequence<0&&b.meta.sequence<0&&a.file.size&&a.file.size==b.file.size&&
           a.meta.format==b.meta.format&&tied(a.meta,b.meta);
}
// Only used to veto a weak match. Matching samples do not prove file
// identity and must never authorize a move, replacement or deletion.
void sample(Item& item){
    if(!item.burstSample.empty())return;
    item.burstSample="?";
    try{
        auto& p=*item.photo;
        Input file(p.path);
        if(file.version()!=p.file)return;
        constexpr size_t block=16*1024;
        Bytes bytes;
        if(p.file.size<=3*block)bytes=file.read(0,size_t(p.file.size));
        else{
            bytes.reserve(3*block);
            for(uint64_t offset:{uint64_t(0),(p.file.size-block)/2,p.file.size-block}){
                auto data=file.read(offset,block);
                bytes.insert(bytes.end(),data.begin(),data.end());
            }
        }
        UCHAR digest[32]{};
        if(file.unchanged()&&BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,
            bytes.data(),ULONG(bytes.size()),digest,sizeof(digest))==0)
            item.burstSample.assign(reinterpret_cast<const char*>(digest),sizeof(digest));
    }catch(const Problem&){ /* leave an unreadable pair ungrouped */ }
}
}
void prepareBurstHashes(std::span<Item> items,const Cancel& cancel){
    // Runs on the scan worker. Reversing, filtering and expanding a stack
    // reuse the samples without disk access on the UI thread.
    std::unordered_map<std::wstring,Item*> tails;
    for(size_t i=0;i<items.size();++i){
        if(!(i%512))checkpoint(cancel);
        auto& item=items[i];auto& p=*item.photo;
        if(!i||!tied(items[i-1].photo->meta,p.meta))tails.clear();
        if(!p.meta.raw||p.meta.sequence>=0||p.meta.when.empty())continue;
        if(tails.empty()&&(i+1==items.size()||!tied(p.meta,items[i+1].photo->meta)))continue;
        auto prev=std::exchange(tails[cameraKey(p)],&item);
        if(!prev||!needsSample(*prev->photo,p)||!sameBurst(*prev->photo,p,0))continue;
        checkpoint(cancel);
        sample(*prev);sample(item);
    }
}
Stacks::Stacks(const fs::path& dir):db_(dir/L"stacks.sqlite3"){
    db_.sql("PRAGMA journal_mode=WAL;CREATE TABLE IF NOT EXISTS members(id TEXT PRIMARY KEY,g TEXT);"
            "CREATE TABLE IF NOT EXISTS manualOnly(id TEXT PRIMARY KEY);"
            "CREATE TABLE IF NOT EXISTS choices(g TEXT PRIMARY KEY,cover TEXT,folded INTEGER);");
    Statement links(db_,"SELECT id,g FROM members");
    while(links.row())manual_.emplace(links.string(0),links.string(1));
    Statement deferred(db_,"SELECT id FROM manualOnly");
    while(deferred.row())manualOnly_.insert(deferred.string(0));
    Statement prefs(db_,"SELECT g,cover,folded FROM choices");
    while(prefs.row())choices_[prefs.string(0)]={prefs.string(1),prefs.number(2)!=0};
}
void Stacks::remapIds(const std::unordered_map<std::string,std::string>& ids){
    if(ids.empty())return;
    auto idFor=[&](const std::string& id){
        auto it=ids.find(id);
        return it==ids.end()?id:it->second;
    };
    // Group keys contain the first member's ID and, for a split, a second ID.
    auto groupFor=[&](const std::string& key){
        if(key.empty())return key; // explicitly ungrouped
        auto split=key.find('\n');
        auto group=key.substr(0,2)+idFor(key.substr(2,split-2));
        if(split!=key.npos)group+="\n"+idFor(key.substr(split+1));
        return group;
    };
    Transaction tx(db_);
    Statement resume(db_,"DELETE FROM manualOnly WHERE id=?"),defer(db_,"INSERT OR IGNORE INTO manualOnly VALUES(?)");
    std::vector<std::string> deferred;
    for(auto& [oldId,newId]:ids)if(manualOnly_.contains(oldId)){
        resume.bind(1,oldId);resume.run();deferred.push_back(newId);
    }
    for(auto& id:deferred){defer.bind(1,id);defer.run();}
    Statement unlink(db_,"DELETE FROM members WHERE id=?"),forget(db_,"DELETE FROM choices WHERE g=?");
    std::unordered_map<std::string,std::string> links;
    std::unordered_map<std::string,Choice> prefs;
    std::vector<std::string> oldLinks,oldPrefs;
    for(auto& [id,key]:manual_){
        auto next=groupFor(key);
        if(!ids.contains(id)&&key==next)continue;
        unlink.bind(1,id);unlink.run();oldLinks.push_back(id);
        links[idFor(id)]=std::move(next);
    }
    for(auto& [key,choice]:choices_){
        auto next=groupFor(key);
        if(!ids.contains(choice.cover)&&key==next)continue;
        forget.bind(1,key);forget.run();oldPrefs.push_back(key);
        prefs[next]={idFor(choice.cover),choice.collapsed};
    }
    Statement link(db_,"INSERT OR REPLACE INTO members VALUES(?,?)");
    for(auto& [id,key]:links){link.bind(1,id);link.bind(2,key);link.run();}
    Statement saveChoice(db_,"INSERT OR REPLACE INTO choices VALUES(?,?,?)");
    for(auto& [key,choice]:prefs){
        saveChoice.bind(1,key);saveChoice.bind(2,choice.cover);saveChoice.bind(3,choice.collapsed);saveChoice.run();
    }
    tx.commit();
    for(auto& [oldId,newId]:ids)manualOnly_.erase(oldId);
    manualOnly_.insert(deferred.begin(),deferred.end());
    for(auto& id:oldLinks)manual_.erase(id);
    for(auto& key:oldPrefs)choices_.erase(key);
    for(auto& [id,key]:links)manual_[id]=std::move(key);
    for(auto& [key,choice]:prefs)choices_[key]=std::move(choice);
}
void Stacks::rebuild(std::span<const Item> items,bool reversed){
    mapping_.assign(items.size(),-1);groups_.clear();pendingSamples=false;
    if(!automatic && manual_.empty())return;
    enum class Link:uint8_t {Unknown,Separate,Join,Sample};
    auto compare=[&](const Photo& before,const Photo& p){
        if(mode==StackMode::Time){
            auto left=before.meta.captureTimeMs(),right=p.meta.captureTimeMs();
            return left>=0 && right>=left && right-left<=interval?Link::Join:Link::Separate;
        }
        if(!sameBurst(before,p,interval))return Link::Separate;
        return needsSample(before,p)?Link::Sample:Link::Join;
    };
    // Timestamp conversion and filename parsing are independent for adjacent
    // shots. Apply the results in order, only if that photo is still the tail
    // after manual groups, camera changes and counter resets are considered.
    int step=reversed?-1:1;
    std::vector<Link> links;
    if(automatic && items.size()>=8192){
        links.resize(items.size());
        std::transform(std::execution::par,items.begin(),items.end(),links.begin(),[&](const Item& item){
            int prev=int(&item-items.data())-step;
            auto& p=*item.photo;
            if(prev<0 || prev>=int(items.size()) || !p.meta.raw)return Link::Unknown;
            auto& before=*items[prev].photo;
            if(!before.meta.raw || !sameCamera(before.meta,p.meta) || !identicalFolder(before.path,p.path))
                return Link::Unknown;
            return compare(before,p);
        });
    }
    std::unordered_map<std::string,int> manual;
    struct Tail {int index=-1,burst=-1,frame=-1;};
    std::unordered_map<std::wstring,Tail> tails;
    Tail* recent=nullptr;
    auto add=[&](std::string key,bool fixed){
        groups_.push_back({std::move(key),{},-1,true,fixed});
        return int(groups_.size())-1;
    };
    for(int n=0;n<int(items.size());++n){
        int i=reversed?int(items.size())-1-n:n;
        auto& p=*items[i].photo;
        if(!p.meta.raw)continue;
        auto it=manual_.empty()?manual_.end():manual_.find(p.file.id);
        if(it!=manual_.end()&&(!automatic||!manualOnly_.contains(p.file.id))){
            if(it->second.empty())continue;
            // Moving just the selected members splits a manual stack by
            // directory. Undo reunites its members using the original ID.
            auto [g,fresh]=manual.try_emplace(it->second+"\n"+utf8(lower(p.path.parent_path().native())),-1);
            if(fresh)g->second=add(it->second,true);
            groups_[g->second].members.push_back(i);continue;
        }
        if(!automatic)continue;
        if(mode==StackMode::Burst&&p.meta.sequence==0){
            recent=nullptr;
            if(!tails.empty())tails.erase(cameraKey(p));
            continue;
        }
        // Reuse the last lane only on an exact match. Interleaved cameras,
        // spelling differences and folder changes still use the normal key.
        auto link=!links.empty() && recent && recent->index==i-step?links[i]:Link::Unknown;
        if(link==Link::Unknown && (!recent || !sameCamera(items[recent->index].photo->meta,p.meta) ||
           !identicalFolder(items[recent->index].photo->path,p.path)))recent=&tails[cameraKey(p)];
        auto& tail=*recent;
        auto previous=std::exchange(tail,Tail{i,p.meta.burstId,p.meta.sequence});
        int prev=previous.index;
        if(prev<0)continue;
        auto& before=*items[prev].photo;
        if(link==Link::Unknown)link=compare(before,p);
        if(link==Link::Separate)continue;
        if(mode==StackMode::Burst){
            // A frame with missing tags cannot bridge two known bursts or a
            // counter reset, even if both adjacent time gaps look plausible.
            if(previous.burst>=0&&tail.burst>=0&&previous.burst!=tail.burst)continue;
            if(previous.frame>0&&tail.frame>0&&tail.frame<=previous.frame)continue;
            if(link==Link::Sample){
                auto& a=items[prev].burstSample;auto& b=items[i].burstSample;
                if(a.empty()||b.empty())pendingSamples=true;
                if(a.size()!=32||b.size()!=32||a==b)continue;
            }
            if(tail.burst<0)tail.burst=previous.burst;
            if(tail.frame<0)tail.frame=previous.frame;
        }
        int group=mapping_[prev];
        if(group<0){
            group=add((mode==StackMode::Time?"t:":"a:")+before.file.id,false);
            groups_[group].members.push_back(prev);
        }
        groups_[group].members.push_back(i);
        mapping_[i]=group;
    }
    std::erase_if(groups_,[](auto& group){return group.members.size()<2;});
    for(int g=0;g<int(groups_.size());++g){
        auto& group=groups_[g];
        group.cover=group.members.front();
        auto choice=choices_.find(group.key);
        // A partial move can leave a usable stack in each folder. Keep the
        // original choice on reunion, and save the split's controls separately.
        if(group.manual && std::none_of(group.members.begin(),group.members.end(),[&](int i){
            return group.key=="m:"+items[i].photo->file.id;
        })){
            group.key+="\n"+items[group.cover].photo->file.id;
            auto split=choices_.find(group.key);
            if(split!=choices_.end())choice=split;
        }
        for(int i:group.members){
            mapping_[i]=g;
            if(choice!=choices_.end()){
                group.collapsed=choice->second.collapsed;
                if(items[i].photo->file.id==choice->second.cover)group.cover=i;
            }
        }
    }
}
void Stacks::reverse(std::span<const Item> items,bool reversed){
    // During a scan, additional items may have arrived since the last build.
    if(mapping_.size()!=items.size()){rebuild(items,reversed);return;}
    std::reverse(mapping_.begin(),mapping_.end());
    const int last=int(items.size())-1;
    for(auto& group:groups_){
        group.cover=last-group.cover;
        for(int& index:group.members)index=last-index;
    }
}
const Stack* Stacks::get(int i) const {
    return i>=0 && i<int(mapping_.size()) && mapping_[i]>=0?&groups_[mapping_[i]]:nullptr;
}
void Stacks::project(std::span<const Item> items,bool reverse,const std::function<bool(const Item&)>& matches,
    std::vector<int>& result) {
    result.clear();
    for(int i=0;i<int(items.size());++i){
        auto g=get(i);
        if(!g){if(matches(items[i]))result.push_back(i);continue;}
        if(i!=(reverse?g->members.back():g->members.front()))continue;
        if(g->collapsed && matches(items[g->cover])){result.push_back(g->cover);continue;}
        for(size_t j=0;j<g->members.size();++j){
            int member=g->members[reverse?g->members.size()-1-j:j];
            if(!matches(items[member]))continue;
            result.push_back(member);if(g->collapsed)break;
        }
    }
    orderBadges(result,reverse);
}
void Stacks::orderBadges(std::span<const int> visible,bool reverse){
    if(groups_.empty())return;
    // Projected group members are contiguous. Count visible groups, not
    // frames, in chronological order so folding and reversing keep the tint.
    int previous=-1,order=0;
    for(size_t n=0;n<visible.size();++n){
        int index=visible[reverse?visible.size()-1-n:n];
        int group=mapping_[index];
        if(group<0||group==previous)continue;
        groups_[group].badgeOrder=order++;
        previous=group;
    }
}
void Stacks::assign(std::span<const Item> items,const std::vector<int>& selected,bool dissolve){
    if(selected.size()<2)throw Problem("按住 Ctrl 单击，至少选择两张 RAW");
    auto& first=*items[selected.front()].photo;
    std::string key=dissolve?"":"m:"+first.file.id;
    Transaction tx(db_);
    Statement set(db_,"INSERT OR REPLACE INTO members VALUES(?,?)");
    Statement resume(db_,"DELETE FROM manualOnly WHERE id=?");
    for(int i:selected){
        auto& p=*items[i].photo;
        if(!p.meta.raw || !samePath(first.path.parent_path(),p.path.parent_path()))
            throw Problem("只能组合同一文件夹里的 RAW");
        set.bind(1,p.file.id);set.bind(2,key);set.run();
        if(manualOnly_.contains(p.file.id)){resume.bind(1,p.file.id);resume.run();}
    }
    tx.commit();
    for(int i:selected){
        auto& id=items[i].photo->file.id;
        manual_[id]=key;manualOnly_.erase(id);
    }
}
void Stacks::applyRules(std::span<const Item> items,bool reset){
    // Work on the whole source. The projected list can omit both filtered
    // photos and all but one member of a collapsed stack.
    if(items.empty()||(manual_.empty()&&(!reset||choices_.empty())))return;
    Transaction tx(db_);
    Statement change(db_,reset?"DELETE FROM manualOnly WHERE id=?":"INSERT OR IGNORE INTO manualOnly VALUES(?)");
    Statement unlink(db_,"DELETE FROM members WHERE id=?");
    std::vector<std::string> changed,forgotten;
    std::unordered_set<std::string_view> source;
    for(auto& item:items){
        if(!item.photo->meta.raw)continue;
        auto& id=item.photo->file.id;
        if(reset&&!choices_.empty())source.insert(id);
        if(!manual_.contains(id)||(!reset&&manualOnly_.contains(id)))continue;
        change.bind(1,id);change.run();
        if(reset){unlink.bind(1,id);unlink.run();}
        changed.push_back(id);
    }
    if(reset){
        Statement forget(db_,"DELETE FROM choices WHERE g=?");
        for(auto& [key,choice]:choices_){
            // A split manual group owns the suffix after its line break.
            if(key.size()<2)continue;
            auto split=key.find('\n');
            auto owner=std::string_view(key).substr(split==key.npos?2:split+1);
            if(!source.contains(owner))continue;
            forget.bind(1,key);forget.run();forgotten.push_back(key);
        }
    }
    tx.commit();
    for(auto& id:changed){
        if(reset){manual_.erase(id);manualOnly_.erase(id);}
        else manualOnly_.insert(id);
    }
    for(auto& key:forgotten)choices_.erase(key);
}
void Stacks::save(const Stack& group,std::span<const Item> items){
    auto id=items[group.cover].photo->file.id;
    Statement write(db_,"INSERT OR REPLACE INTO choices VALUES(?,?,?)");
    write.bind(1,group.key);write.bind(2,id);write.bind(3,group.collapsed);write.run();
    choices_[group.key]={id,group.collapsed};
}
void Stacks::fold(std::span<const Item> items,int index,bool collapse){
    Transaction tx(db_);
    for(auto& group:groups_)if((index<0||get(index)==&group)&&group.collapsed!=collapse){
        group.collapsed=collapse;save(group,items);
    }
    tx.commit();
}
void Stacks::cover(std::span<const Item> items,int index){
    if(!get(index))return;
    auto& group=groups_[mapping_[index]];group.cover=index;save(group,items);
}
}
