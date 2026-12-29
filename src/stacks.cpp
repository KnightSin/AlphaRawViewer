#include "stacks.hpp"
namespace c2 {
namespace {
int64_t taken(const Meta& m) {
    if(m.when.size()<19)return -1;
    auto part=[&](size_t off,size_t n){
        WORD value=0;
        for(wchar_t c:std::wstring_view(m.when).substr(off,n)){
            if(c<L'0'||c>L'9')return WORD(65535);
            value=WORD(value*10+c-L'0');
        }
        return value;
    };
    SYSTEMTIME st{part(0,4),part(5,2),0,part(8,2),part(11,2),part(14,2),part(17,2)};
    int unit=100;
    for(auto c:m.subSecond){
        if(c<L'0' || c>L'9')return -1;
        st.wMilliseconds+=WORD(unit*(c-L'0'));unit/=10;if(!unit)break;
    }
    FILETIME ft{};
    return SystemTimeToFileTime(&st,&ft)?int64_t(ticks(ft)/10000):-1;
}
}
FileNo fileNumber(const fs::path& path) {
    auto stem=path.stem().native();
    auto start=stem.find_last_not_of(L"0123456789")+1;
    auto digits=stem.substr(start);
    return {stem.substr(0,start),digits,(digits.empty()||digits.size()>9)?-1:_wtoi(digits.c_str())};
}
bool sameBurst(const Photo& a,const Photo& b,int ms) {
    auto& l=a.meta;auto& r=b.meta;
    if(!l.raw||!r.raw||l.model.empty()||l.model!=r.model||l.make!=r.make||l.cameraSerial!=r.cameraSerial||
        l.sequence==0||r.sequence==0||r.sequence==1|| !samePath(a.path.parent_path(),b.path.parent_path()))return false;
    auto x=fileNumber(a.path),y=fileNumber(b.path);
    bool adjacent=x.number>=0 && x.number+1==y.number && lower(x.prefix)==lower(y.prefix);
    auto left=taken(l),right=taken(r);
    // SequenceNumber is an ordinal, not a globally unique burst identifier.
    if(l.sequence>0 && r.sequence>0)
        return l.sequence+1==r.sequence && ((left<0||right<0)?adjacent:
            (right>=left && right-left<=std::max(ms,10000) && (adjacent||x.number<0||y.number<0)));
    if(!adjacent||left<0||right<left||right-left>ms)return false;
    if(l.subSecond.empty()||r.subSecond.empty())return l.when==r.when||ms>=1000;
    return true;
}
Stacks::Stacks(const fs::path& dir):db_(dir/L"stacks.sqlite3"){
    db_.sql("PRAGMA journal_mode=WAL;CREATE TABLE IF NOT EXISTS members(id TEXT PRIMARY KEY,g TEXT);"
            "CREATE TABLE IF NOT EXISTS choices(g TEXT PRIMARY KEY,cover TEXT,folded INTEGER);");
    Statement links(db_,"SELECT id,g FROM members");
    while(links.row())manual_.emplace(links.string(0),links.string(1));
    Statement prefs(db_,"SELECT g,cover,folded FROM choices");
    while(prefs.row())choices_[prefs.string(0)]={prefs.string(1),prefs.number(2)!=0};
}
void Stacks::rebuild(std::span<const Item> items,bool reversed){
    mapping_.assign(items.size(),-1);groups_.clear();
    std::unordered_map<std::string,int> manual;
    std::unordered_map<std::wstring,int> tails;
    auto add=[&](std::string key,bool fixed){
        groups_.push_back({std::move(key),{},-1,true,fixed});
        return int(groups_.size())-1;
    };
    for(int n=0;n<int(items.size());++n){
        int i=reversed?int(items.size())-1-n:n;
        auto& p=*items[i].photo;
        if(!p.meta.raw)continue;
        auto it=manual_.find(p.file.id);
        if(it!=manual_.end()){
            if(it->second.empty())continue;
            // Moving just the selected members splits a manual stack by
            // directory. Undo reunites its members using the original ID.
            auto [g,fresh]=manual.try_emplace(it->second+"\n"+utf8(lower(p.path.parent_path().native())),-1);
            if(fresh)g->second=add(it->second,true);
            groups_[g->second].members.push_back(i);continue;
        }
        if(!automatic || p.meta.sequence==0)continue;
        auto [t,first]=tails.try_emplace(lower(p.path.parent_path().native())+L"\n"+p.meta.model+L"\n"+p.meta.cameraSerial,i);
        int prev=std::exchange(t->second,i);
        if(first || !sameBurst(*items[prev].photo,p,interval))continue;
        int group=mapping_[prev];
        if(group<0){
            group=add("a:"+items[prev].photo->file.id,false);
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
const Stack* Stacks::get(int i) const {
    return i>=0 && i<int(mapping_.size()) && mapping_[i]>=0?&groups_[mapping_[i]]:nullptr;
}
void Stacks::project(std::span<const Item> items,bool reverse,const std::function<bool(const Item&)>& matches,
    std::vector<int>& result) const {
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
}
void Stacks::assign(std::span<const Item> items,const std::vector<int>& selected,bool dissolve){
    if(selected.size()<2)throw Problem("按住 Ctrl 单击，至少选择两张 RAW");
    auto& first=*items[selected.front()].photo;
    std::string key=dissolve?"":"m:"+first.file.id;
    Transaction tx(db_);
    Statement set(db_,"INSERT OR REPLACE INTO members VALUES(?,?)");
    for(int i:selected){
        auto& p=*items[i].photo;
        if(!p.meta.raw || !samePath(first.path.parent_path(),p.path.parent_path()))
            throw Problem("只能组合同一文件夹里的 RAW");
        set.bind(1,p.file.id);set.bind(2,key);set.run();
    }
    tx.commit();
    for(int i:selected)manual_[items[i].photo->file.id]=key;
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
