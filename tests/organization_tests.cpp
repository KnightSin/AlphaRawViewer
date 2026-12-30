#include "fixtures.hpp"
#include "capture.hpp"
using namespace test;
namespace {
std::string read(const fs::path& path){
    std::ifstream f(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};
}
void write(const fs::path& path,const std::string& s){
    std::ofstream f(path,std::ios::binary);f<<s;CHECK(f.good());
}
const std::string original=R"xml(<?xpacket begin="﻿"?>
<x:xmpmeta xmlns:x="adobe:ns:meta/">
 <rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">
  <rdf:Description rdf:about="" xmlns:other="http://ns.adobe.com/xap/1.0/"
    xmlns:crs="http://ns.adobe.com/camera-raw-settings/1.0/" xmlns:dc="http://purl.org/dc/elements/1.1/"
    crs:Temperature="5950" crs:CropTop="0.001" crs:WhiteBalance="Custom" crs:LensProfileEnable="1"
    other:Rating = '3' crs:Exposure2012="-0.37">
   <!-- other:Rating="1" -->
   <crs:MaskGroupBasedCorrections><rdf:Seq><rdf:li crs:MaskValue="AAzz00=="/></rdf:Seq></crs:MaskGroupBasedCorrections>
   <dc:subject><rdf:Bag><rdf:li>鸟类 &amp; 日落</rdf:li></rdf:Bag></dc:subject>
  </rdf:Description>
 </rdf:RDF>
</x:xmpmeta>
<?xpacket end="w"?>)xml";
void xml(){
    CHECK(readRating(original).value==3);
    std::string expected=original;expected[expected.find("'3'")+1]='5';
    CHECK(ratedXml(original,5)==expected);
    CHECK(ratedXml(expected,3)==original);
    auto noField=original;noField.erase(noField.find("other:Rating ="),18);
    CHECK(readRating(noField).value==-2);
    auto inserted=ratedXml(noField,0);
    CHECK(readRating(inserted).value==0);
    CHECK(inserted.find(" other:Rating=\"0\"")!=std::string::npos && inserted.find("xmlns:xmp=")==std::string::npos);
    auto child=noField;child.insert(child.find("</rdf:Description>"),"<other:Rating> -1 </other:Rating>");
    CHECK(readRating(child).value==-1);
    auto changedChild=child;changedChild.replace(changedChild.find(" -1 "),4," 4 ");
    CHECK(ratedXml(child,4)==changedChild);
    CHECK(readRating(ratedXml({},5)).value==5);
    rejected([]{readRating("broken");});
    rejected([]{readRating("<foo/>");});
    rejected([]{auto wrong=original;wrong.replace(wrong.find("adobe:ns:meta/"),14,"other:ns:meta/");readRating(wrong);});
    rejected([]{readRating("<!DOCTYPE rdf [<!ENTITY xx '2'>]>"+original);});
    rejected([]{readRating(original.substr(0,original.size()/2));});
    rejected([]{auto wrong=original;wrong.insert(wrong.find("</rdf:Description>"),"<other:Rating>2</other:Rating>");readRating(wrong);});
    rejected([]{auto wrong=original;wrong[wrong.find("'3'")+1]='8';readRating(wrong);});
}
void metadata(const fs::path& gallery){
    Photo a=*inspect(gallery/L"DSC02415.ARW"),b=*inspect(gallery/L"DSC02416.ARW");
    CHECK(a.meta.sequence==0&&b.meta.sequence==0);
    a.meta.when=L"2026-12-27 15:30:25";a.meta.subSecond=L"970";
    b.meta.when=L"2026-12-27 15:30:26";b.meta.subSecond=L"025";
    CHECK(!sameBurst(a,b,500));
    a.meta.sequence=b.meta.sequence=-1;
    CHECK(sameBurst(a,b,55)&&!sameBurst(a,b,54));
    a.meta.sequence=1;b.meta.sequence=2;
    CHECK(sameBurst(a,b,1));b.meta.sequence=1;CHECK(!sameBurst(a,b,2000));
    b.meta.sequence=2;b.meta.cameraSerial=L"other";CHECK(!sameBurst(a,b,500));
    b.meta.cameraSerial.clear();b.path=gallery/L"DSC02419.ARW";CHECK(sameBurst(a,b,500));
    b.path=gallery/L"DSC02416.ARW";
    std::vector<Item> burst{{std::make_shared<Photo>(a)},{std::make_shared<Photo>(b)}};
    Stacks stacks(gallery.parent_path());
    stacks.rebuild(burst,false);CHECK(stacks.count()==1 && stacks.get(0)->collapsed);
    stacks.automatic=false;stacks.rebuild(burst,false);CHECK(stacks.count()==0);
    CHECK(planMove(burst).folder==L"20261227_153025_DSC02415-02416");
    a.path=gallery/L"中杓鹬_B_DSC02440_深沪湾_20260929.ARW";
    b.path=gallery/L"中杓鹬_B_DSC02441_深沪湾_20260929.ARW";
    auto number=fileNumber(a.path);
    CHECK(number.prefix==L"中杓鹬_B_DSC"&&number.number==2440&&number.digits==L"02440");
    CHECK(sameBurst(a,b,500));
    a.meta.sequence=b.meta.sequence=-1;
    CHECK(sameBurst(a,b,55)&&!sameBurst(a,b,54));
    b.path=gallery/L"中杓鹬_B_DSC02442_深沪湾_20260929.ARW";CHECK(sameBurst(a,b,500));
    b.path=gallery/L"中杓鹬_A_DSC02441_深沪湾_20260929.ARW";CHECK(sameBurst(a,b,500));
    b.meta.when=a.meta.when;a.meta.subSecond.clear();b.meta.subSecond.clear();
    CHECK(!sameBurst(a,b,500)); // coarse time needs supporting evidence
    b.path=gallery/L"中杓鹬_B_DSC02441_深沪湾_20260929.ARW";CHECK(sameBurst(a,b,500));
    CHECK(fileNumber(L"深沪湾_20260929.ARW").number<0);
    CHECK(fileNumber(L"20260929_dsc_02440_1.ARW").number==2440);
    CHECK(fileNumber(L"相册_IMG_6491_20260929.CR3").number==6491);
    CHECK(fileNumber(L"自定义01234.ARW").number==1234);
    for(auto name:{L"CON",L"aux.txt",L"..",L"here.",L"bad\\hi",L"x:y",L"C:\\abc",L"nul ",L"../escape",L""})CHECK(!validFolder(name));
}
void safety(const fs::path& gallery){
    auto first=gallery/L"DSC02415.ARW",second=gallery/L"DSC02416.ARW";
    auto root=gallery.parent_path();
    std::vector<Item> group{{inspect(first)},{inspect(second)}};
    Moves journal(root);auto plan=planMove(group);auto dir=plan.target();
    CHECK(plan.files.size()==2 && !fs::exists(dir));
    auto jpg=gallery/L"DSC02415.JPG",jpeg=gallery/L"DSC02415.jpeg";
    fs::copy_file(gallery/L"旁观.jpeg",jpg);
    fs::copy_file(jpg,jpeg);
    rejected([&]{planMove(group);});
    auto candidate=group;candidate[0].companion=jpg;
    rejected([&]{planMove(candidate);});
    CHECK(fs::exists(jpg)&&fs::exists(jpeg)&&!fs::exists(dir));
    fs::remove(jpeg);fs::remove(jpg);
    {Handle lock(CreateFileW(second.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
        CHECK(lock);rejected([&]{journal.execute(plan);});CHECK(!fs::exists(dir));}
    fs::create_directory(dir);rejected([&]{journal.execute(plan);});CHECK(fs::is_empty(dir));fs::remove(dir);
    write(sidecar(first),original);rejected([&]{journal.execute(plan);});CHECK(!fs::exists(dir));fs::remove(sidecar(first));
    rejected([&]{journal.execute(plan,false,false,[&](size_t i){if(i==1)throw Problem("injected error");});});
    CHECK(fs::exists(first)&&fs::exists(second)&&!fs::exists(dir)&&journal.recover().empty());
    rejected([&]{journal.execute(plan,false,false,[&](size_t i){
        if(i==1){write(first,"collision");throw Problem("simulated crash");}
    });});
    CHECK(read(first)=="collision"&&fs::exists(dir/first.filename())&&fs::exists(second));
    CHECK(journal.recover().find(L"冲突")!=std::wstring::npos);
    fs::remove(first);CHECK(journal.recover().find(L"已自动恢复")!=std::wstring::npos);
    CHECK(!fs::exists(dir)&&Input(first).version()==group.front().photo->file);
    CHECK(journal.recover().empty());

    // An existing sibling is never owned by this move. Neither undo nor
    // journal recovery may delete it or adopt any of its other sidecars.
    auto target=root/L"既有相册"/L"精选",saved=root/L"另存";
    fs::create_directories(target);
    auto conflict=target/sidecar(second).filename();
    rejected([&]{plan.useExisting(gallery);});
    rejected([&]{plan.useExisting(saved);});
    write(conflict,"other photo");
    rejected([&]{plan.useExisting(target);});CHECK(read(conflict)=="other photo");
    fs::remove(conflict);plan.useExisting(target);
    CHECK(plan.target()==target);
    fs::rename(target,saved);fs::create_directory(target);
    rejected([&]{journal.execute(plan);});CHECK(fs::exists(first)&&fs::is_empty(target));
    fs::remove(target);fs::rename(saved,target);
    write(conflict,"appeared after preview");
    rejected([&]{journal.execute(plan);});CHECK(read(conflict)=="appeared after preview");
    fs::remove(conflict);
    rejected([&]{journal.execute(plan,false,false,[&](size_t i){
        if(i==1){write(first,"collision");throw Problem("simulated interruption");}
    });});
    CHECK(read(first)=="collision"&&fs::exists(target/first.filename())&&fs::exists(second));
    CHECK(journal.recover().find(L"冲突")!=std::wstring::npos);
    fs::remove(first);CHECK(journal.recover().find(L"已自动恢复")!=std::wstring::npos);
    CHECK(fs::is_directory(target)&&fs::is_empty(target)&&Input(first).version()==group.front().photo->file);
    journal.execute(plan);CHECK(!fs::exists(first)&&fs::exists(target/second.filename()));
    journal.execute(plan,true,true);CHECK(fs::is_directory(target)&&fs::is_empty(target));
    journal.execute(plan,false,true);journal.execute(plan,true,true);
    CHECK(fs::exists(first)&&fs::exists(second)&&fs::is_empty(target)&&journal.recover().empty());
}
void moveVersions(const fs::path& gallery){
    auto dir=gallery.parent_path()/L"移动复核";fs::create_directory(dir);
    auto a=dir/L"中杓鹬_B_DSC02440_深沪湾_20260929.ARW",b=dir/L"中杓鹬_B_DSC02441_深沪湾_20260929.ARW";
    fs::copy_file(gallery/L"DSC02415.ARW",a);fs::copy_file(gallery/L"DSC02416.ARW",b);
    write(sidecar(a),original);
    std::vector<Item> shots{{inspect(a)},{inspect(b)}};
    auto touch=[](const fs::path& file){fs::last_write_time(file,fs::last_write_time(file)+2s);};
    touch(a); // disk metadata changed after the directory scan
    auto plan=planMove(shots);auto to=plan.target();
    CHECK(plan.folder.ends_with(L"中杓鹬_B_DSC02440-02441")&&plan.files.size()==3);
    touch(b); // another touch while the confirmation dialog is open
    Moves moves(dir);
    moves.execute(plan);
    for(auto& item:plan.photos){
        auto& p=*item.photo;
        CHECK(p.path.parent_path()==to&&p.file==Input(p.path).version()&&p.cache==p.file.cacheKey());
    }
    // Model a volume that assigns new IDs on a directory change. The group
    // and its selected cover must still be present on the next launch.
    auto reassigned=plan.photos;
    {
        Stacks stacks(dir);stacks.assign(plan.photos,{0,1},false);stacks.rebuild(plan.photos,false);
        stacks.cover(plan.photos,1);stacks.fold(plan.photos,1,false);
        std::unordered_map<std::string,std::string> ids;
        for(auto& item:reassigned){
            auto copy=std::make_shared<Photo>(*item.photo);
            copy->file.id+="-moved";copy->prepare();
            ids.emplace(item.photo->file.id,copy->file.id);item.photo=copy;
        }
        stacks.remapIds(ids);
    }
    {
        Stacks stacks(dir);stacks.rebuild(reassigned,false);
        CHECK(stacks.count()==1&&stacks.get(0)->manual&&stacks.get(0)->cover==1&&!stacks.get(0)->collapsed);
    }
    CHECK(read(sidecar(to/a.filename()))==original);
    moves.execute(plan,true,true);
    CHECK(plan.photos[0].photo->file==Input(a).version()&&plan.photos[1].photo->file==Input(b).version());
    touch(sidecar(a));rejected([&]{moves.execute(plan);});CHECK(!fs::exists(to));
    plan=planMove(shots);
    auto changed=std::make_shared<Photo>(*shots[0].photo);
    changed->meta.model+=L"-different";
    rejected([&]{planMove({{changed}});});
    // Replacing the source with a byte-for-byte copy is still a conflict.
    auto prior=dir/L"prior.ARW";fs::rename(a,prior);fs::copy_file(prior,a);
    fs::last_write_time(a,fs::last_write_time(prior));
    CHECK(Input(a).version().id!=Input(prior).version().id);
    rejected([&]{moves.execute(plan);});CHECK(!fs::exists(to)&&fs::exists(b)&&moves.recover().empty());
}
void fourFields(const fs::path& gallery){
    auto raw=gallery/L"DSC02415.ARW";
    auto p=inspect(raw);auto file=sidecar(raw);
    auto cfg=gallery.parent_path()/L"rebuild-db";
    LabelSet labels;
    auto meta=readMetadata(original);
    meta.rating=5;meta.flag=-1;meta.label="Archive & \"run\" <3";meta.crop={{.2f,.2f,.6f,.6f},-5};
    auto updated=patchMetadata(original,meta,AllFields);
    CHECK(readMetadata(updated)==meta&&Metadata::unpack(meta.pack())==meta);
    CHECK(updated.find("鸟类 &amp; 日落")!=updated.npos);
    CHECK(updated.find("crs:MaskValue=\"AAzz00==\"")!=updated.npos);
    CHECK(updated.find("crs:WhiteBalance=\"Custom\"")!=updated.npos);
    CHECK(updated.find("crs:Exposure2012=\"-0.37\"")!=updated.npos);
    CHECK(updated.find("crs:Temperature=\"5950\"")!=updated.npos);
    CHECK(updated.find("crs:LensProfileEnable=\"1\"")!=updated.npos);
    auto child=original;
    child.insert(child.find("</rdf:Description>"),"<other:Label>Other &amp; custom</other:Label>");
    CHECK(readMetadata(child).label=="Other & custom");
    CHECK(readMetadata(patchMetadata(child,meta,Label)).label==meta.label);
    CHECK(readMetadata(patchMetadata(child,{},Label)).label.empty());
    auto malformed=updated;malformed.replace(malformed.find("good=\"false\""),12,"good=\"true\"");
    rejected([&]{readMetadata(malformed);});
    auto lens=original;
    lens.insert(lens.find("crs:Temperature"),"crs:PerspectiveVertical=\"18\" ");
    CHECK(readMetadata(lens).warped);
    rejected([&]{patchMetadata(lens,meta,Framing);});
    CHECK(readMetadata(patchMetadata(lens,meta,Pick)).flag==-1);
    for(int orientation=1;orientation<=8;++orientation)for(float angle:{-40.f,-5.f,0.f,5.f,40.f}){
        auto m=p->meta;
        auto value=meta;value.orientation=orientation;
        Crop crop{{.25f,.3f,.44f,.35f},angle};
        value.crop=encodeCrop(crop,m,orientation);
        auto test=decodeCrop(value,m);
        auto proj=projectCrop(m,orientation,test);
        auto pt=proj.source(.44f,.15f),back=proj.project(pt.x,pt.y);
        CHECK(std::abs(back.x-.44f)<.00001f&&std::abs(back.y-.15f)<.00001f);
        CHECK(std::abs(test.rect.h-.35f)<.00001f&&std::abs(test.rect.w-.44f)<.00001f&&test.angle==angle);
        CHECK(std::abs(test.rect.x-.25f)<.00001f&&std::abs(test.rect.y-.3f)<.00001f);
    }
    fs::create_directories(cfg);
    write(cfg/L"Lightroom-labels.txt","Review\nPending\nReady\nDeliver\nArchive & \"run\" <3\n");
    labels.load(cfg);CHECK(labels.mark(meta)==Mark{5,5,-1});
    CHECK(labels.index("blue")==4&&labels.index("绿色")==3&&labels.index("unknown")==0);
    auto checkOpen=[&](const fs::path& dir,Mark mark,bool cropped){
        Workspace m(dir);
        m.open({raw,Source::Folder,{},false,false});
        CHECK(until([&]{m.tick();return !m.scanning&&m.frame;}));
        m.xmp.flush(true);m.tick();
        CHECK(!m.problemCount()&&m.mark()==mark);
        CHECK(m.metadata(*m.primary()).crop.valid()==cropped);
        CHECK(m.xmp.writes==0);
    };
    write(file,updated);
    checkOpen(cfg,{5,5,-1},true);
    for(auto db:{L"marks.sqlite3",L"xmp.sqlite3",catalogFile})fs::remove(cfg/db);
    checkOpen(cfg,{5,5,-1},true);
    CHECK(read(file)==updated);
    auto copied=gallery.parent_path()/L"copy";
    fs::create_directories(copied);fs::copy_file(raw,copied/raw.filename());fs::copy_file(file,copied/file.filename());
    CHECK(Input(copied/raw.filename()).version().id!=p->file.id);
    {
        Workspace m(cfg);
        m.open({copied/ raw.filename(),Source::Folder,{},false,false});
        CHECK(until([&]{m.tick();return !m.scanning&&m.frame;}));
        m.xmp.flush(true);m.tick();
        CHECK(m.mark()==Mark{5,5,-1}&&m.metadata(*m.primary())==meta);
    }
    fs::remove(file);checkOpen(cfg,{},false);CHECK(!fs::exists(file));
    // Simulate a process exit after committing the queue transaction and before ReplaceFile.
    auto journal=cfg/L"pending-xmp.sqlite3";
    auto pending=[&](const std::string& version){
        Db db(journal);
        Statement q(db,"INSERT INTO pending VALUES(?,?,?,?,?,?)");
        q.bind(1,p->file.id);q.bind(2,Metadata{}.pack());q.bind(3,meta.pack());
        q.bind(4,AllFields);q.bind(5,0);q.bind(6,version);q.run();
    };
    pending(p->cache);
    {
        XmpSync sync(cfg);sync.submit(p,{});sync.flush(true);
        auto results=sync.take();
        CHECK(sync.writes==1&&results.size()==1&&!readMetadata(read(file)).diff(meta));
    }
    fs::remove(file);pending("changed-version");
    {
        XmpSync sync(cfg);sync.submit(p,{});sync.flush(true);
        auto results=sync.take();CHECK(results.size()==1&&!results.front().problem.empty()&&!fs::exists(file));
    }
    auto legacy=gallery.parent_path()/L"migration";
    {MarkStore prior(legacy);prior.set(*p,{4,3,1});}
    {
        Workspace m(legacy);m.open({raw,Source::Folder,{},false,false});
        CHECK(until([&]{m.tick();return !m.scanning&&m.frame;}));
        m.xmp.flush(true);m.tick();
        CHECK(fs::exists(file)&&!m.problemCount()&&!m.marks.legacy(*p));
        CHECK(!fs::is_empty(legacy/L"backups"));
        CHECK(m.labels.mark(readMetadata(read(file)))==Mark{4,3,1});
    }
    checkOpen(legacy,{4,3,1},false);
    fs::remove(file);
    // Upgrade a 1.4.1 confirmation queue. An explicit clear must survive a
    // merge with legacy stars, even when the sidecar has a newer rating.
    auto blocked=gallery.parent_path()/L"blocked-legacy";
    {MarkStore prior(blocked);prior.set(*p,{4,2,1});}
    {XmpSync create(blocked);}
    {
        Db db(blocked/L"pending-xmp.sqlite3");
        Statement q(db,"INSERT INTO pending VALUES(?,?,?,?,?,?)");
        q.bind(1,p->file.id);q.bind(2,Metadata{2}.pack());q.bind(3,Metadata{0}.pack());
        q.bind(4,Rating);q.bind(5,1);q.bind(6,p->cache);q.run();
    }
    write(file,updated);
    {
        Workspace m(blocked);m.open({raw,Source::Folder,{},false,false});
        CHECK(until([&]{m.tick();return !m.scanning&&m.frame;}));
        m.xmp.flush(true);m.tick();m.shown(true);
        CHECK(!m.problemCount()&&!m.marks.legacy(*p)&&m.mark()==Mark{0,2,1});
        auto merged=readMetadata(read(file));
        CHECK(merged.rating==0&&m.labels.mark(merged)==Mark{0,2,1}&&!(merged.diff(meta)&Framing));
        CHECK(read(file)==patchMetadata(updated,merged,Rating|Pick|Label));
        m.run({Command::Stars,5});m.xmp.flush(true);m.tick();
        CHECK(!m.problemCount()&&readMetadata(read(file)).rating==5);
    }
    checkOpen(blocked,{5,2,1},true);
    fs::remove(file);
}
void syncing(const fs::path& gallery){
    auto root=gallery.parent_path()/L"sync";
    auto raw=gallery/L"DSC02415.ARW",file=sidecar(raw);
    auto open=[&](Workspace& m){
        m.open({gallery,Source::Folder,{},false,true});
        CHECK(until([&]{m.tick();return !m.scanning&&m.frame;}));m.shown(true);
        m.xmp.flush(true);m.tick();
    };
    write(file,original);
    {
        // Two external writes can arrive before the UI applies the first one.
        // Keep the old UI snapshot for both notifications, without relying on OS timing.
        Workspace m(root/L"queued-watch");
        m.open({gallery,Source::Folder,{},false,false});
        CHECK(until([&]{m.tick();return !m.scanning&&m.frame;}));m.shown(true);
        m.xmp.flush(true);m.tick();
        auto photo=m.primary();CHECK(photo->path==raw && m.mark().stars==3);
        m.run({Command::Flag,1});m.run({Command::FlagFilter,1});m.run({Command::FlagFilter,0});
        m.run({Command::StarsFilter,3});CHECK(m.count()==1);
        m.xmp.flush(true);m.tick();
        auto flagged=read(file);
        CHECK(readMetadata(flagged).flag==1);
        for(int external:{4,-1}){
            write(file,ratedXml(flagged,external));
            m.xmp.enqueue(photo,m.mark().stars,SyncOp::Watch);m.xmp.flush(true);
        }
        m.tick();
        CHECK(m.marks.get(*photo)==Mark{0,0,1} && m.count()==0 && !m.problemCount());
        CHECK(m.filter.flagSelected(1)&&m.filter.flagSelected(0)&&m.xmp.writes==1);
        m.xmp.flush(true);
        write(file,original);
    }
    {
        Workspace m(root);open(m);
        CHECK(m.mark().stars==3);
        m.run({Command::Color,4});m.run({Command::Flag,1});
        m.xmp.flush(true);m.tick();
        auto marked=patchMetadata(original,m.labels.fromMark({3,4,1}),Label|Pick);
        CHECK(read(file)==marked);
        for(int i=0;i<80;i++)m.run({Command::Stars,i%2?5:2});
        auto flush=[&]{m.xmp.flush(true);m.tick();};
        CHECK(m.mark().stars==5);flush();
        CHECK(read(file)==ratedXml(marked,5)&&m.xmp.writes==2);
        m.run({Command::Undo});flush();CHECK(read(file)==ratedXml(marked,2));
        m.run({Command::Redo});flush();CHECK(read(file)==ratedXml(marked,5));
        m.run({Command::Stars,0});flush();CHECK(read(file)==ratedXml(marked,0));
        write(file,ratedXml(marked,4));CHECK(until([&]{m.tick();return m.mark().stars==4;}));
        write(file,ratedXml(marked,-1));CHECK(until([&]{m.tick();return m.mark().stars==0;}));
        CHECK(m.mark()==Mark{0,4,1});
        m.run({Command::Color,2});flush();marked=patchMetadata(marked,m.labels.fromMark({3,2,1}),Label);CHECK(read(file)==ratedXml(marked,-1));
        m.run({Command::Stars,2});flush();CHECK(read(file)==ratedXml(marked,2));
        m.run({Command::Undo});flush();CHECK(read(file)==ratedXml(marked,-1)&&m.mark()==Mark{0,2,1});
        m.run({Command::Redo});flush();CHECK(read(file)==ratedXml(marked,2));
        m.run({Command::Stars,4});write(file,ratedXml(marked,1));
        flush();
        CHECK(!fs::is_empty(root/L"backups"/L"xmp"));
        bool recovered=false;
        for(auto& e:fs::directory_iterator(root/L"backups"/L"xmp"))if(read(e.path())==ratedXml(marked,1))recovered=true;
        CHECK(recovered);
        CHECK(read(file)==ratedXml(marked,4)&&!m.ratingProblem(0));
        write(file,"<invalid>");m.run({Command::Stars,5});flush();
        CHECK(m.ratingProblem(0)&&read(file)=="<invalid>");
        m.run({Command::Color,3});m.run({Command::Stars,3});flush();
        CHECK(m.ratingProblem(0)&&read(file)=="<invalid>"&&m.mark()==Mark{3,3,1});
        write(file,marked);CHECK(until([&]{m.tick();return !m.ratingProblem(0);}));
        CHECK(m.labels.mark(readMetadata(read(file)))==Mark{3,3,1});
        m.run({Command::Color,2});flush();CHECK(m.mark()==Mark{3,2,1});
        m.run({Command::Stars,1}); // exit during debounce
    }
    CHECK(readMetadata(read(file)).rating==1);
    {
        Workspace m(root);open(m);
        CHECK(m.mark()==Mark{1,2,1}&&m.xmp.parsed==0);
    }
    // Automatic migration backs up the conflicting packet and leaves no UI decision.
    auto legacy=gallery.parent_path()/L"local-before-xmp";
    auto p=inspect(raw);
    {MarkStore prior(legacy);prior.set(*p,{5,4,-1});}
    {
        Workspace m(legacy);open(m);
        CHECK(m.mark()==Mark{5,4,-1}&&!m.problemCount()&&!m.marks.legacy(*p));
        CHECK(m.labels.mark(readMetadata(read(file)))==Mark{5,4,-1});
        CHECK(!fs::is_empty(legacy/L"backups"/L"xmp"));
        m.run({Command::Stars,4});m.run({Command::Color,2});m.run({Command::Flag,1});
        m.run({Command::Area});
        CHECK(m.quickCrop()&&m.cropProtection().empty());
        m.state.roi={.1f,.2f,.5f,.5f};m.finishRegion({Grip{Grip::Create}});
        m.xmp.flush(true);m.tick();
        auto d=readMetadata(read(file));
        CHECK(d.crop.valid()&&m.labels.mark(d)==Mark{4,2,1}&&!m.problemCount());
        m.run({Command::Undo});m.xmp.flush(true);m.tick();
        CHECK(!readMetadata(read(file)).crop.valid()&&!m.problemCount());
        CHECK(m.mark()==Mark{4,2,1});
        Handle lock(CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
        CHECK(lock);m.run({Command::Stars,0});m.xmp.flush(true);m.tick();
        CHECK(m.ratingProblem(0) && m.mark().stars==0 && readRating(read(file)).value==4);
    }
    {
        Workspace m(legacy);open(m);
        CHECK(!m.problemCount()&&m.mark().stars==0);
        CHECK(!m.problemCount()&&readRating(read(file)).value==0);
    }
    fs::remove(file);
}
void integration(const fs::path& gallery,const fs::path& out){
    auto root=gallery.parent_path()/L"ui";
    auto raw=gallery/L"DSC02418.ARW",jpg=gallery/L"DSC02418.JpG",file=sidecar(raw),acr=gallery/L"DSC02418.acr";
    write(file,original);write(acr,"mask-binary");write(gallery/L"DSC02418.ARW.pp3","settings");
    auto rawVersion=Input(raw).version(),jpgVersion=Input(jpg).version();
    auto origJpg=read(jpg);
    Graphics gpu(nullptr,1366,768,96);
    {
        Workspace m(root);
        m.state.classic=false; // Original crop and companion bindings.
        PhotoView ui(m);
        auto draw=[&](std::wstring name=L""){
            ui.tick();ui.render(gpu,true);
            if(!out.empty()&&!name.empty())capture(*gpu.readback(),out/(name+L".png"));
        };
        auto button=[&](Command id,int n=0){
            auto hit=ui.find({id,n});if(!hit||!hit->enabled)std::cerr<<"missing control "<<int(id)<<","<<n<<"\n";
            CHECK(hit && hit->enabled);auto b=hit->box;
            CHECK(ui.at(b.cx(),b.cy())->action==hit->action);
            return b;
        };
        auto click=[&](Command id,int n=0,bool ctrl=false,bool shift=false){
            auto b=button(id,n);ui.press(b.cx(),b.cy(),false,false,shift,ctrl);ui.release(b.cx(),b.cy());draw();
        };
        auto checkTools=[&]{
            // The save action belongs to a permanent crop, never a temporary box.
            for(auto& h:ui.hits())if(h.action.id==Command::Area)
                CHECK(h.action.value==0&&h.box.y<ui.layout.tools.y);
            auto save=ui.find({Command::ExitArea});
            CHECK(bool(save)==m.quickCrop());
            if(auto clear=ui.find({Command::ClearArea})){
                if(save)CHECK(clear->box.x+clear->box.w<save->box.x);
                auto last=save?save->box:clear->box;
                CHECK(std::abs(last.x+last.w-(ui.layout.tools.x+ui.layout.tools.w-10))<.01f);
            }
        };
        auto right=[&](int n){
            auto b=button(Command::Select,n);ui.right(b.cx(),b.cy());draw();
        };
        auto wait=[&]{draw();CHECK(until([&]{ui.tick();return !m.scanning&&m.frame&&!m.images.queued();},15000));draw();};
        m.open({gallery});wait();CHECK(m.total()==5);
        m.xmp.flush(true);m.tick();
        ui.key('G',false,false);wait();
        click(Command::Select,1);click(Command::Select,3,true,true);
        CHECK(m.pickedCount()==3);right(2);draw(L"01-selection");click(Command::StackGroup);
        CHECK(m.count()==3&&m.stack(1)&&m.stack(1)->members.size()==3);
        m.toast.clear();wait();draw(L"02-grid");
        click(Command::StackToggle,1);CHECK(m.count()==5);
        right(3);click(Command::StackCover,3);CHECK(m.cover(3));
        click(Command::StackSettings);draw(L"11-settings");click(Command::StackCollapse);CHECK(m.count()==3&&m.item(1)->photo->path==raw);
        click(Command::Select,1);ui.key('E',false,false);wait();m.toast.clear();draw(L"03-filmstrip");
        CHECK(m.hasPair());right(1);draw(L"04-menu");click(Command::StackCompare,1);wait();
        CHECK(m.split()&&m.otherPhoto()->path==raw);draw(L"05-compare");
        m.run({Command::Next});CHECK(m.index()==2);
        m.run({Command::Next});CHECK(m.index()==2);
        ui.key('E',false,false);ui.key('G',false,false);wait();
        click(Command::Select,3);wait();CHECK(m.mark().stars==3);
        m.run({Command::Flag,1});m.run({Command::Color,4});m.run({Command::FlagFilter,1});draw();
        CHECK(m.count()==1&&m.stack(0)->members.size()==3);
        right(0);
        CHECK(std::ranges::count_if(ui.hits(),[](auto& hit){return hit.action.id==Command::SelectionMove;})==1);
        button(Command::MoveExisting);click(Command::SelectionMove);draw(L"06-current");
        CHECK(!ui.find({Command::MoveConfirm})->enabled&&!ui.find({Command::CopyTarget})->enabled);
        CHECK(ui.key(VK_TAB,false,false));draw(L"06-recommended");
        auto suggested=ui.targetPath();
        CHECK(suggested==m.previewMove(0,true).target().native()&&ui.find({Command::MoveConfirm})->enabled);
        ui.key(VK_ESCAPE,false,false);draw();
        right(0);click(Command::MoveScope,1);draw(L"06-scope");
        click(Command::SelectionMove);draw(L"06-name");
        click(Command::MoveSuggested);
        CHECK(ui.targetPath()!=suggested&&ui.targetPath()==m.previewMove(0,false).target().native());
        ui.key('A',true,false);
        ui.input(L"仙人掌连拍");draw();
        auto to=gallery/L"仙人掌连拍";
        ui.key(VK_TAB,false,false);CHECK(ui.targetPath()==to.native());draw(L"06-confirm");
        ui.key(VK_RETURN,false,false);
        CHECK(!fs::exists(to));
        fs::create_directory(to);ui.key('A',true,false);ui.input(L"仙人掌连拍");draw(L"12-path-conflict");
        CHECK(!ui.find({Command::MoveConfirm})->enabled&&fs::exists(raw));fs::remove(to);
        ui.key('A',true,false);ui.input(L"仙人掌连拍");draw();
        click(Command::MoveConfirm);draw(L"07-moved");
        CHECK(fs::exists(to/raw.filename()) && !fs::exists(raw));
        CHECK(std::distance(fs::directory_iterator(to),fs::directory_iterator{})==7);
        click(Command::PanelClose);wait();
        CHECK(m.mark()==Mark{3,4,1}&&m.primary()->path==to/raw.filename()&&m.hasPair());
        CHECK(m.total()==5&&m.stack(0)->members.size()==3);
        auto moved=patchMetadata(original,m.labels.fromMark({3,4,1}),Label|Pick);
        CHECK(read(to/file.filename())==moved && read(to/acr.filename())=="mask-binary");
        write(raw,"block undo");ui.key('Z',true,false);CHECK(read(raw)=="block undo"&&fs::exists(to/raw.filename())&&m.canUndo());
        fs::remove(raw);ui.key('Z',true,false);wait();
        CHECK(!fs::exists(to)&&Input(raw).version()==rawVersion && Input(jpg).version()==jpgVersion && read(jpg)==origJpg);
        fs::create_directory(to);ui.key('Z',true,true);CHECK(m.canRedo()&&fs::exists(raw));
        fs::remove(to);ui.key('Z',true,true);wait();CHECK(fs::exists(to/raw.filename())&&m.stack(0));
        m.run({Command::Stars,5});m.xmp.flush(true);draw();CHECK(read(to/file.filename())==ratedXml(moved,5));
        m.run({Command::Undo});m.xmp.flush(true);draw();m.run({Command::Undo});wait();
        CHECK(fs::exists(raw)&&!fs::exists(to)&&read(file)==moved);
        m.run({Command::ResetFilter});draw();
        ui.action({Command::StackCollapse});draw();CHECK(m.cover(1));
        gpu.resize(800,600,96);wait();m.toast.clear();draw(L"08-small");button(Command::StackSettings);
        right(1);draw(L"09-small-menu");ui.key(VK_ESCAPE,false,false);draw();
        click(Command::StackSettings);
        CHECK(ui.find({Command::StackAuto})->tip.find(L"全部 RAW")!=std::wstring::npos);
        CHECK(ui.find({Command::StackReset})->enabled);
        auto burstButton=button(Command::StackMode,0),timeButton=button(Command::StackMode,1);
        if(!out.empty()){
            for(auto hit:{button(Command::StackAuto),burstButton,timeButton}){
                ui.pointer(hit.cx(),hit.cy(),false);std::this_thread::sleep_for(570ms);
                draw(hit==burstButton?L"hint-burst":hit==timeButton?L"hint-time":L"hint-auto");
            }
        }
        CHECK(burstButton.w==timeButton.w&&burstButton.y==timeButton.y&&burstButton.x+burstButton.w<=timeButton.x);
        click(Command::StackMode,1);CHECK(ui.organizing()&&m.stacks.mode==StackMode::Time);
        ui.input(L"0");ui.key(VK_RETURN,false,false);draw();CHECK(ui.organizing()&&m.stacks.interval==500);
        ui.key('A',true,false);ui.input(L"1200");ui.key(VK_RETURN,false,false);draw();
        CHECK(!ui.organizing()&&m.stacks.interval==1200);
        click(Command::StackSettings);click(Command::StackMode,0);
        CHECK(ui.organizing()&&m.stacks.mode==StackMode::Burst&&m.stacks.interval==500);
        ui.input(L"250");draw(L"13-small-settings");click(Command::StackInterval);
        CHECK(m.stacks.interval==250&&!m.stacks.count()&&m.count()==5&&m.primary()->path==raw);
        gpu.resize(1366,768,96);draw();
        m.run({Command::Stars,1});write(file,ratedXml(original,2));m.xmp.flush(true);draw();
        CHECK(!m.problemCount()&&m.mark().stars==1&&readRating(read(file)).value==1&&!ui.organizing());
        click(Command::Stars,2);m.xmp.flush(true);draw();CHECK(!m.problemCount()&&m.mark().stars==2);
        ui.key('E',false,false);wait();
        // Keep all overlay pixel comparisons on the same decoded image, even
        // when saving PNGs spans the 70 ms fast-to-full preview transition.
        m.askFull();CHECK(until([&]{ui.tick();return m.frame&&m.frame->quality==Quality::Full;}));
        m.toast.clear();draw(L"14-single");
        auto flush=[&]{m.xmp.flush(true);draw();CHECK(!m.problemCount());};
        {
            auto before=read(file);
            auto writes=m.xmp.writes.load();
            click(Command::Area);
            CHECK(m.quickCrop()&&ui.find({Command::GuideMenu}));checkTools();
            CHECK(!ui.key('T',false,false)&&!ui.key('T',false,true));
            auto image=ui.layout.image;
            auto base=gpu.readback();
            CHECK(!m.state.selection.localHistogram&&ui.histogram()->count==uint64_t(m.frame->w)*m.frame->h);
            CHECK(!ui.find({Command::HistScope,1})->enabled&&!ui.find({Command::ExitArea})->enabled);
            auto light=[&](const FramePtr& frame,float x,float y){
                int n=0;
                for(int dx=-4;dx<=4;++dx)for(int dy=-4;dy<=4;++dy){
                    size_t i=4*((int(y)+dy)*frame->w+int(x)+dx);
                    for(int channel=0;channel<3;++channel)n+=frame->pixels.at(i+channel);
                }
                return n;
            };
            auto startX=image.x+.19f*image.w,startY=image.y+.16f*image.h;
            auto endX=image.x+.81f*image.w,endY=image.y+.78f*image.h;
            ui.press(startX,startY);
            for(int i=1;i<=40;i++)ui.pointer(startX+(endX-startX)*i/40,startY+(endY-startY)*i/40,true);
            flush();draw(L"quick-drag");
            auto held=gpu.readback();
            CHECK(!ui.find({Command::ClearArea})->enabled&&m.state.cropSync==CropSync::Idle);
            CHECK(read(file)==before&&m.xmp.writes==writes&&!m.metadata(*m.primary()).crop.valid());
            ui.release(endX,endY);
            auto first=m.state.roi;
            CHECK(first.valid()&&m.metadata(*m.primary()).crop.valid()&&m.state.cropSync==CropSync::Writing);
            flush();
            CHECK(m.state.cropSync==CropSync::Saved&&ui.find({Command::ClearArea})->enabled);
            CHECK(m.state.roi==first&&ui.layout.image==image&&m.xmp.writes==writes+1);
            auto stats=analyzeCPU(*m.frame,first);
            CHECK(m.state.selection.localHistogram&&ui.histogram()->count==stats.count&&ui.histogram()->bins==stats.bins);
            auto saved=readMetadata(read(file));
            CHECK(saved.crop.valid()&&saved.rating==2&&read(file)==patchMetadata(before,saved,Framing));
            auto upright=decodeCrop(saved,m.primary()->meta);
            CHECK(std::abs(upright.rect.w-first.w)<1e-5f&&std::abs(upright.rect.y-first.y)<1e-5f);
            ui.pointer(-1,-1,false);draw(L"quick-saved");
            auto shaded=gpu.readback();
            auto b=projectRegion(first,image);
            CHECK(light(base,b.cx(),b.cy())==light(shaded,b.cx(),b.cy()));
            for(auto [x,y]:std::array{std::pair{image.x+.06f*image.w,b.cy()},std::pair{image.x+.94f*image.w,b.cy()},
                    std::pair{b.cx(),image.y+.045f*image.h},std::pair{b.cx(),image.y+.95f*image.h}}){
                CHECK(light(base,x,y)>light(held,x,y)&&light(held,x,y)>light(shaded,x,y));
            }
            {
                auto revision=ui.histogram()->revision;
                auto source=m.frame;
                auto last=m.historyHint(false);
                CHECK(m.state.guide==Guide::Thirds);
                click(Command::GuideMenu);draw(L"guides-menu");
                for(int i=0;i<int(Guide::Count);++i)button(Command::CropGuide,i);
                click(Command::CropGuide,int(Guide::Golden));ui.pointer(-1,-1,false);draw(L"guides-golden");
                CHECK(m.state.guide==Guide::Golden&&!ui.find({Command::CropGuide,int(Guide::Golden)}));
                ui.key('O',false,false);draw(L"guides-grid");CHECK(m.state.guide==Guide::Grid);
                auto grid=gpu.readback();
                ui.key('O',false,false);draw(L"guides-off");CHECK(m.state.guide==Guide::Off);
                auto off=gpu.readback();
                CHECK(light(grid,b.cx(),b.cy())!=light(off,b.cx(),b.cy()));
                CHECK(light(off,b.cx(),b.cy())==light(base,b.cx(),b.cy()));
                click(Command::GuideMenu);ui.key(VK_DOWN,false,false);ui.key(VK_RETURN,false,false);draw();
                CHECK(m.state.guide==Guide::Thirds&&m.state.roi==first);
                click(Command::GuideMenu);ui.key(VK_ESCAPE,false,false);draw();
                CHECK(!ui.find({Command::CropGuide,0})&&m.quickCrop()&&m.state.roi==first);
                CHECK(m.frame==source&&m.historyHint(false)==last&&ui.histogram()->revision==revision&&m.xmp.writes==writes+1);
                CHECK(read(file)==patchMetadata(before,saved,Framing));
            }
            ui.press(b.cx(),b.cy());ui.pointer(b.cx()+18,b.cy()+12,true);
            ui.key('O',false,false);draw();CHECK(m.state.guide==Guide::Golden&&ui.dragging());
            for(int i=0;i<3;++i)ui.key('O',false,false);
            ui.key(VK_ESCAPE,false,false);ui.release(b.cx()+18,b.cy()+12);flush();
            CHECK(m.state.roi==first&&m.xmp.writes==writes+1);
            // Exercise the sidebar while the auto-save crop and local plot are active.
            click(Command::Stars,4);click(Command::Color,3);click(Command::Flag,1);flush();
            CHECK(m.quickCrop()&&m.state.roi==first&&m.state.selection.localHistogram&&!ui.organizing());
            auto marked=readMetadata(read(file));
            CHECK(m.mark()==Mark{4,3,1}&&m.labels.mark(marked)==m.mark()&&!(marked.diff(saved)&Framing));
            m.toast.clear();ui.pointer(-1,-1,false);draw(L"direct-in-region");
            for(int i=0;i<3;++i)ui.key('Z',true,false);
            flush();CHECK(!readMetadata(read(file)).diff(saved)&&m.state.roi==first);
            ui.press(b.cx(),b.cy());ui.release(b.cx()+18,b.cy()+12);flush();
            auto movedBox=m.state.roi;
            auto afterMove=readMetadata(read(file));
            CHECK(movedBox.w==first.w&&movedBox.x>first.x&&(afterMove.diff(saved)&Framing));
            b=projectRegion(movedBox,image);
            ui.press(b.x+b.w,b.cy());ui.release(b.x+b.w-22,b.cy());flush();
            auto resized=m.state.roi;
            auto afterResize=readMetadata(read(file));
            CHECK(resized.w<movedBox.w&&(afterResize.diff(afterMove)&Framing));
            click(Command::RatioFlip);flush();CHECK(readMetadata(read(file)).diff(afterResize)&Framing);
            ui.key('Z',true,false);flush();CHECK(m.state.roi==resized&&!readMetadata(read(file)).diff(afterResize));
            auto writesBeforeExit=m.xmp.writes.load();
            auto undoBeforeExit=m.historyHint(false);
            click(Command::ExitArea);flush();m.toast.clear();draw(L"quick-exit");
            CHECK(m.xmp.writes==writesBeforeExit&&m.historyHint(false)==undoBeforeExit);
            CHECK(m.state.hand&&!m.state.selection.localHistogram&&!m.state.roi.valid()&&m.imageSize().w<7008&&!readMetadata(read(file)).diff(afterResize));
            {
                auto bytes=read(file);auto undo=m.historyHint(false),redo=m.historyHint(true);
                auto stored=m.projection(m.display());
                auto n=m.xmp.writes.load();
                CHECK(m.state.cropPreview&&!m.cropOutline()&&!ui.find({Command::CropFrame})->enabled);
                CHECK(!ui.find({Command::GuideMenu})&&!ui.key('T',false,false)&&!ui.key('T',false,true));
                CHECK(ui.find({Command::Hand})->tip.starts_with(L"浏览")&&ui.find({Command::Area})->tip.starts_with(L"裁切"));
                click(Command::CropPreview);m.toast.clear();ui.pointer(-1,-1,false);draw(L"browse-full");
                auto outline=m.cropOutline();
                CHECK(!m.state.cropPreview&&outline&&!m.state.roi.valid()&&!ui.find({Command::ClearArea}));
                CHECK(m.projection(m.display(),true)==Projection{}&&m.projection(m.display())==stored);
                CHECK(m.imageSize()==Aspect{7008,4672}&&ui.histogram()->count==uint64_t(m.frame->w)*m.frame->h);
                click(Command::HistScope,1);
                CHECK(ui.histogram()->bins==analyzeCPU(*m.frame,m.viewableCrop().rect).bins);
                click(Command::HistScope,0);ui.pointer(-1,-1,false);draw();
                CHECK(std::abs((*outline)[0].x-resized.x)<.00001f&&std::abs((*outline)[2].y-resized.y-resized.h)<.00001f);
                auto edge=projectRegion(resized,ui.layout.image);
                CHECK(ui.handCursor(edge.x,edge.cy())&&ui.regionCursor(edge.x,edge.cy())==IDC_ARROW);
                ui.press(edge.x,edge.cy());ui.release(edge.x+32,edge.cy()+17);draw();
                CHECK(m.state.hand&&!m.state.roi.valid()&&m.cropOutline()==outline);
                auto visible=gpu.readback();
                auto bins=ui.histogram()->bins;
                click(Command::CropFrame);ui.pointer(-1,-1,false);draw(L"browse-hidden");
                CHECK(!m.cropOutline()&&m.state.focus&&m.focus()&&ui.histogram()->bins==bins);
                auto hidden=gpu.readback();
                // No outside dimming or handles. Pixel differences stay on the four edges.
                int changed=0,outside=0;
                for(int y=int(image.y)+2;y<image.y+image.h-2;++y)for(int x=int(image.x)+2;x<image.x+image.w-2;++x){
                    auto i=4*(size_t(y)*visible->w+x);
                    if(!std::memcmp(visible->pixels.data()+i,hidden->pixels.data()+i,3))continue;
                    ++changed;
                    if(!theme::inset(edge,-3).contains(float(x),float(y))||theme::inset(edge,3).contains(float(x),float(y)))++outside;
                }
                CHECK(changed>500&&!outside);
                ui.key('O',false,true);ui.key('F',false,false);draw();
                CHECK(m.cropOutline()==outline&&!m.state.focus);
                ui.key('F',false,false);ui.key('Z',false,false);draw();
                CHECK(m.state.zoom==1);
                auto z=ui.layout.image;
                ui.press(z.cx(),z.cy());ui.release(z.cx()+30,z.cy()+24);draw();
                CHECK(ui.layout.image.x>z.x&&m.cropOutline()==outline&&!m.state.roi.valid());
                ui.key('Z',false,false);draw();
                for(auto [w,h,dpi]:std::array{std::tuple{800,580,96},std::tuple{900,580,96},std::tuple{1920,1080,144}}){
                    gpu.resize(w,h,float(dpi));draw(w==900?L"browse-small":w==1920?L"browse-dpi":L"");
                    auto preview=button(Command::CropPreview),border=button(Command::CropFrame);
                    CHECK(preview.x>0&&preview.x+preview.w<border.x&&border.x+border.w<ui.layout.tools.w);
                    CHECK(!ui.find({Command::GuideMenu}));checkTools();
                    CHECK(m.cropOutline()==outline);
                }
                gpu.resize(1366,768,96);draw();
                ui.key('O',false,false);flush();
                CHECK(m.state.cropPreview&&!m.cropOutline()&&m.projection(m.display(),true)==stored);
                CHECK(read(file)==bytes&&m.xmp.writes==n&&m.historyHint(false)==undo&&m.historyHint(true)==redo);
            }
            ui.key('Z',true,false);flush();CHECK(m.state.selection.localHistogram&&m.state.roi==movedBox&&!readMetadata(read(file)).diff(afterMove));
            ui.key('Z',true,true);flush();CHECK(m.state.roi==resized&&!readMetadata(read(file)).diff(afterResize));
            ui.key('H',false,false);draw();CHECK(m.state.hand&&!m.state.roi.valid()&&!m.state.selection.localHistogram);
            ui.key('R',false,false);draw();CHECK(m.quickCrop()&&std::abs(m.state.roi.w-resized.w)<.00001f);
            gpu.resize(900,580,96);m.toast.clear();draw(L"quick-small");button(Command::ClearArea);checkTools();CHECK(ui.layout.tools.h==36);
            gpu.resize(1366,768,96);draw();
            {
                const auto start=m.state.roi;
                auto rawMap=m.projection(m.display(),true);
                auto bytes=read(file);auto n=m.xmp.writes.load();
                auto box=projectRegion(start,ui.layout.image);
                auto knob=RegionFrame(box,0).handle(ui.layout.canvas);
                CHECK(knob.valid()&&ui.regionCursor(knob.cx(),knob.cy())==IDC_HAND);
                CHECK(ui.layout.angleTag.valid()&&m.state.cropPreview&&m.state.roiAngle==0);
                float radius=box.cy()-knob.cy();
                auto pt=RegionFrame(box,-14.2f).point(0,-radius);
                ui.press(knob.cx(),knob.cy());ui.pointer(pt.x,pt.y,true);
                CHECK(std::abs(m.state.roiAngle-14.2f)<.001f);
                CHECK(ui.modifier(true)&&m.state.roiAngle==15);
                draw(L"rotate-drag");CHECK(m.projection(m.display(),true)!=rawMap);
                auto pinned=ui.layout.region(m.state.roi);
                CHECK(std::abs(pinned.x-box.x)<.001f&&std::abs(pinned.y-box.y)<.001f);
                CHECK(std::abs(pinned.w-box.w)<.001f&&std::abs(pinned.h-box.h)<.001f);
                CHECK(m.xmp.writes==n&&read(file)==bytes&&ui.dragging());
                ui.key(VK_ESCAPE,false,false);ui.release(pt.x,pt.y);flush();
                CHECK(m.state.roiAngle==0&&m.state.roi==start&&read(file)==bytes&&m.xmp.writes==n);
                ui.press(knob.cx(),knob.cy());ui.release(pt.x,pt.y,true);flush();
                CHECK(m.state.roiAngle==15&&m.xmp.writes==n+1&&m.state.roi==start);
                auto tilted=readMetadata(read(file));
                CHECK(tilted.crop.angle==15&&tilted.diff(afterResize)==Framing);
                CHECK(read(file)==patchMetadata(bytes,tilted,Framing));
                CHECK(m.historyHint(false).find(L"旋转")!=std::wstring::npos);
                ui.pointer(-1,-1,false);m.toast.clear();draw(L"rotate-edit");
                auto map=m.projection(m.display());
                auto bins=ui.histogram()->bins;
                auto extent=map.size({m.frame->w,m.frame->h});
                auto levelMap=m.projection(m.display(),true);
                CHECK(levelMap!=rawMap&&ui.histogram()->count==uint64_t(extent.w)*extent.h);
                // Overlay coordinates must match the actual straightened pixels.
                auto overlay=gpu.readback();
                RegionFrame f(box,15);
                auto level=ui.layout.region(start),canvas=ui.layout.image;
                for(int x:{0,1})for(int y:{0,1}){
                    auto p=map.source(float(x),float(y)),v=levelMap.project(p.x,p.y);
                    CHECK(std::abs(canvas.x+v.x*canvas.w-level.x-x*level.w)<.5f);
                    CHECK(std::abs(canvas.y+v.y*canvas.h-level.y-y*level.h)<.5f);
                }
                CHECK(ui.regionCursor(level.x,level.cy())==IDC_SIZEWE);
                CHECK(ui.regionCursor(level.cx(),level.y)==IDC_SIZENS);
                ui.press(canvas.x+2,canvas.y+2);CHECK(!ui.dragging());ui.release(canvas.x+2,canvas.y+2);
                click(Command::HistScope,0);CHECK(ui.histogram()->count==uint64_t(m.frame->w)*m.frame->h);
                click(Command::HistScope,1);CHECK(ui.histogram()->bins==bins);
                gpu.resize(900,580,96);draw(L"rotate-small");checkTools();
                CHECK(ui.layout.angleTag.valid()&&ui.layout.canvas.contains(ui.layout.angleTag.cx(),ui.layout.angleTag.cy()));
                gpu.resize(1366,768,96);draw();
                ui.press(level.x+level.w,level.cy());ui.release(level.x+level.w+14,level.cy());flush();
                CHECK(m.state.roi.w>start.w&&m.state.roiAngle==15);
                ui.key('Z',true,false);flush();CHECK(m.state.roi==start&&m.state.roiAngle==15);
                ui.press(level.cx(),level.cy());ui.release(level.cx()+12,level.cy()-7);flush();
                auto shifted=ui.layout.region(m.state.roi);
                CHECK(std::abs(shifted.cx()-level.cx()-12)<.1f&&std::abs(shifted.cy()-level.cy()+7)<.1f);
                ui.key('Z',true,false);flush();
                ui.press(level.x-28,level.cy());ui.release(level.x+72,level.cy()+75);flush();
                auto redrawn=ui.layout.region(m.state.roi);
                CHECK(m.state.roiAngle==15&&redrawn.valid()&&std::abs(redrawn.x-level.x+28)<.1f&&
                      std::abs(redrawn.y-level.cy())<.1f&&readMetadata(read(file)).crop.angle==15);
                ui.key('Z',true,false);flush();
                ui.key('Z',true,false);flush();CHECK(m.state.roiAngle==0&&m.state.roi==start&&!readMetadata(read(file)).diff(afterResize));
                ui.key('Z',true,true);flush();CHECK(m.state.roiAngle==15&&!readMetadata(read(file)).diff(tilted));
                auto tag=ui.layout.angleTag;
                ui.press(tag.cx(),tag.cy());ui.release(tag.cx()-38,tag.cy());flush();
                CHECK(std::abs(m.state.roiAngle-11.2f)<.001f);
                ui.key('Z',true,false);flush();
                tag=ui.layout.angleTag;
                ui.wheel(tag.cx(),tag.cy(),1,false);flush();CHECK(std::abs(m.state.roiAngle-15.1f)<.001f);
                ui.key(VK_OEM_4,false,false);flush();CHECK(m.state.roiAngle==15);
                auto rotatedKnob=RegionFrame(level,0).handle(ui.layout.canvas);
                ui.press(rotatedKnob.cx(),rotatedKnob.cy(),true);ui.release(rotatedKnob.cx(),rotatedKnob.cy());flush();
                CHECK(m.state.roiAngle==0&&m.state.roi==start&&readMetadata(read(file)).crop.angle==0);
                ui.key('Z',true,false);flush();CHECK(m.state.roiAngle==15);
                m.toast.clear();ui.pointer(-1,-1,false);
                auto savedBytes=read(file);n=m.xmp.writes.load();
                ui.key('H',false,false);draw(L"rotate-preview");
                CHECK(m.state.hand&&m.state.cropPreview&&!m.cropOutline()&&!ui.layout.angleTag.valid());
                CHECK(!ui.find({Command::StraightenPreview})->enabled);
                CHECK(m.projection(m.display(),true)==map&&ui.histogram()->bins==bins);
                ui.key('O',false,false);draw(L"rotate-full");
                auto outline=m.cropOutline();
                CHECK(outline&&m.projection(m.display(),true)==rawMap);
                auto fullBins=ui.histogram()->bins;
                click(Command::HistScope,1);CHECK(m.state.selection.localHistogram&&ui.histogram()->bins==bins&&bins!=fullBins);
                click(Command::HistScope,0);CHECK(ui.histogram()->bins==fullBins);
                int i=0;
                for(auto [x,y]:std::array{std::pair{-1,-1},std::pair{1,-1},std::pair{1,1},std::pair{-1,1}}){
                    auto vertex=f.point(x*box.w/2,y*box.h/2);
                    auto p=(*outline)[i++];
                    CHECK(std::abs(ui.layout.image.x+p.x*ui.layout.image.w-vertex.x)<.5f);
                    CHECK(std::abs(ui.layout.image.y+p.y*ui.layout.image.h-vertex.y)<.5f);
                    CHECK(ui.regionCursor(vertex.x,vertex.y)==IDC_ARROW);
                }
                click(Command::StraightenPreview);ui.pointer(-1,-1,false);draw(L"rotate-level");
                auto levelled=m.cropOutline();auto full=gpu.readback();
                CHECK(levelled&&m.state.straightenPreview&&m.projection(m.display(),true)==levelMap);
                CHECK(std::abs((*levelled)[0].y-(*levelled)[1].y)<.00001f&&
                      std::abs((*levelled)[1].x-(*levelled)[2].x)<.00001f);
                CHECK(ui.histogram()->bins==fullBins&&m.imageSize()==Aspect{7008,4672});
                float xx=level.cx()+.26f*level.w,inside=level.cy()+.44f*level.h,outside=level.cy()+.55f*level.h;
                CHECK(light(full,xx,inside)==light(overlay,xx,inside));
                CHECK(light(full,xx,outside)>light(overlay,xx,outside));
                CHECK(light(full,canvas.x+13,canvas.y+13)==light(overlay,canvas.x+13,canvas.y+13));
                ui.key('Z',false,false);draw();
                auto oldZoom=ui.layout.image;
                ui.press(canvas.cx(),canvas.cy());ui.release(canvas.cx()+23,canvas.cy()+16);draw();
                CHECK(ui.layout.image.x>oldZoom.x&&m.cropOutline()==levelled&&ui.histogram()->bins==fullBins);
                ui.key('Z',false,false);draw();
                ui.key('O',false,true);draw();CHECK(!m.cropOutline()&&m.projection(m.display(),true)==levelMap);
                ui.key('O',false,true);ui.key('O',false,false);draw();
                CHECK(!m.cropOutline()&&m.projection(m.display(),true)==map&&ui.histogram()->bins==bins);
                ui.action({Command::StraightenPreview});CHECK(m.state.straightenPreview);
                ui.key('O',false,false);draw();CHECK(m.cropOutline()==levelled&&m.state.straightenPreview);
                gpu.resize(900,580,96);draw(L"rotate-level-small");
                auto preview=button(Command::CropPreview),toggle=button(Command::StraightenPreview),border=button(Command::CropFrame);
                CHECK(preview.x+preview.w<toggle.x&&toggle.x+toggle.w<border.x&&border.x+border.w<ui.layout.canvas.w);
                gpu.resize(1366,768,96);draw();click(Command::StraightenPreview);
                CHECK(m.cropOutline()==outline);
                ui.key('O',false,false);ui.key('R',false,false);flush();
                CHECK(m.state.roiAngle==15&&std::abs(m.state.roi.w-start.w)<1.e-6f&&m.projection(m.display(),true)==levelMap);
                CHECK(read(file)==savedBytes&&m.xmp.writes==n);
                click(Command::RatioFlip);flush();CHECK(m.state.roiAngle==15&&m.state.roi.w<start.w);
                ui.key('Z',true,false);flush();CHECK(m.state.roiAngle==15&&!readMetadata(read(file)).diff(tilted));
                click(Command::ClearArea);flush();CHECK(m.state.roiAngle==0&&!readMetadata(read(file)).crop.valid());
                ui.key('Z',true,false);flush();CHECK(m.state.roiAngle==15&&!readMetadata(read(file)).diff(tilted));
                ui.action({Command::RotateCrop});flush();m.toast.clear();draw();
                CHECK(!readMetadata(read(file)).diff(afterResize));
                std::cout<<"PASS rotation: pinned horizontal frame, drag, snap, reset, XMP, history, corners, both full-image modes, mask and histogram\n";
            }
            click(Command::ClearArea);flush();CHECK(!readMetadata(read(file)).crop.valid());
            ui.key('Z',true,false);flush();CHECK(!readMetadata(read(file)).diff(afterResize));
            ui.key('Z',true,true);flush();CHECK(!readMetadata(read(file)).crop.valid());
            ui.key('Q',false,false);draw();checkTools();CHECK(m.state.temporary&&!m.quickCrop());
            ui.key(VK_ESCAPE,false,false);draw();
            // Simulate external Lightroom edits, including a portrait like the
            // user's 4672 x 7008 example. Never touch the fixture's EXIF bytes.
            auto landscape=read(file),portrait=landscape;
            portrait.insert(portrait.find("crs:Temperature"),
                "xmlns:tiff=\"http://ns.adobe.com/tiff/1.0/\" tiff:Orientation=\"6\" ");
            auto externalEdit=[&](const std::string& xml){
                write(file,xml);
                m.xmp.submit(m.primary(),m.metadata(*m.primary()),SyncOp::Watch);
                flush();
            };
            externalEdit(portrait);
            ui.key('R',false,false);draw();
            CHECK(m.imageSize()==Aspect{4672,7008}&&m.quickCrop());
            image=ui.layout.image;
            ui.press(image.x+.2f*image.w,image.y+.3f*image.h);
            ui.release(image.x+.8f*image.w,image.y+.57f*image.h);flush();
            auto vertical=m.state.roi;
            auto rotated=readMetadata(read(file));
            CHECK(rotated.orientation==6&&rotated.crop.valid());
            CHECK(std::abs(rotated.crop.rect.x-vertical.y)<.00001f);
            CHECK(std::abs(rotated.crop.rect.y-(1-vertical.x-vertical.w))<.00001f);
            CHECK(std::abs(rotated.crop.rect.w-vertical.h)<.00001f);
            CHECK(std::abs(rotated.crop.rect.h-vertical.w)<.00001f);
            ui.key('H',false,false);ui.key('O',false,false);draw(L"browse-portrait");
            auto portraitBox=m.cropOutline();
            CHECK(m.imageSize()==Aspect{4672,7008}&&portraitBox);
            CHECK(std::abs((*portraitBox)[0].x-vertical.x)<.00001f&&std::abs((*portraitBox)[0].y-vertical.y)<.00001f);
            ui.key('O',false,false);ui.key('R',false,false);draw();
            ui.action({Command::RotateCrop,-120});flush();m.toast.clear();draw(L"rotate-portrait");
            auto portraitTilt=decodeCrop(readMetadata(read(file)),m.primary()->meta);
            CHECK(portraitTilt.angle==-12&&std::abs(portraitTilt.rect.w-vertical.w)<.00001f);
            auto portraitBins=ui.histogram()->bins;
            ui.key('H',false,false);draw(L"rotate-portrait-preview");
            CHECK(ui.histogram()->bins==portraitBins&&m.imageSize().w>m.imageSize().h);
            ui.key('O',false,false);draw(L"rotate-portrait-full");
            portraitBox=m.cropOutline();CHECK(portraitBox&&(*portraitBox)[0].y>(*portraitBox)[1].y);
            click(Command::StraightenPreview);ui.pointer(-1,-1,false);draw(L"rotate-portrait-level");
            portraitBox=m.cropOutline();CHECK(portraitBox&&std::abs((*portraitBox)[0].y-(*portraitBox)[1].y)<.00001f);
            click(Command::StraightenPreview);
            ui.key('O',false,false);ui.key('R',false,false);draw();CHECK(m.state.roiAngle==-12);
            ui.key('Z',true,false);flush();m.toast.clear();
            CHECK(m.state.roiAngle==0&&!readMetadata(read(file)).diff(rotated));
            auto rect=projectRegion(vertical,image);
            ui.press(rect.cx(),rect.cy());ui.pointer(rect.cx()+20,rect.cy(),true);
            CHECK(ui.dragging());
            externalEdit(portrait);
            CHECK(!ui.dragging()&&!m.state.roi.valid()&&m.state.cropSync==CropSync::Idle);
            ui.release(rect.cx()+20,rect.cy());flush();CHECK(read(file)==portrait);
            ui.key(VK_ESCAPE,false,false);externalEdit(landscape);
            // A failed replacement must never be displayed as a successful save.
            ui.key('R',false,false);draw();
            image=ui.layout.image;
            {
                Handle busy(CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
                CHECK(busy);
                ui.press(image.cx(),image.cy());ui.release(image.cx()+90,image.cy()+60);
                m.xmp.flush(true);draw();
                CHECK(m.ratingProblem(m.index())&&m.state.cropSync==CropSync::Idle);
                CHECK(read(file)==landscape&&ui.find({Command::XmpRetry})&&!ui.organizing());
                m.toast.clear();draw(L"direct-error");
            }
            CHECK(until([&]{ui.tick();return !m.problemCount();}));
            flush();CHECK(readMetadata(read(file)).crop.valid()&&m.state.cropSync==CropSync::Saved);
            CHECK(!ui.find({Command::XmpRetry}));
            ui.key('Z',true,false);flush();
            ui.key(VK_ESCAPE,false,false);draw();CHECK(!readMetadata(read(file)).crop.valid());
            externalEdit(landscape);
            ui.key(VK_SPACE,false,false);wait();CHECK(m.pairedView());
            CHECK(!ui.find({Command::CropPreview})&&!ui.find({Command::CropFrame})&&!m.cropOutline());
            ui.key('R',false,false);draw();CHECK(!m.quickCrop()&&m.state.temporary);
            image=ui.layout.image;
            ui.press(image.cx(),image.cy());ui.release(image.cx()+70,image.cy()+45);
            flush();CHECK(m.state.roi.valid()&&read(file)==landscape);
            ui.key(VK_ESCAPE,false,false);ui.key(VK_SPACE,false,false);wait();CHECK(!m.pairedView());
            click(Command::Lock);ui.key('R',false,false);draw();
            CHECK(m.state.temporary&&!m.quickCrop());
            image=ui.layout.image;
            ui.press(image.cx(),image.cy());ui.release(image.cx()+70,image.cy()+45);
            flush();CHECK(m.state.roi.valid()&&read(file)==landscape);
            ui.key(VK_ESCAPE,false,false);click(Command::Lock);m.toast.clear();
            CHECK(Input(raw).version()==rawVersion&&Input(jpg).version()==jpgVersion&&read(jpg)==origJpg);
            std::cout<<"PASS automatic crop: hold/release, dimming on four sides, drag cancel, move/resize/flip, undo/redo, Esc, clear, RAW and JPEG read-only\n";
        }
        auto unchanged=read(file);
        CHECK(ui.key('Q',false,false));draw();
        auto im=ui.layout.image;
        CHECK(im.valid()&&!m.state.hand);
        ui.press(im.x+.19f*im.w,im.y+.18f*im.h);
        ui.pointer(im.x+.83f*im.w,im.y+.82f*im.h,true);
        ui.release(im.x+.83f*im.w,im.y+.82f*im.h);
        auto roi=m.state.roi;
        CHECK(roi.valid());draw(L"15-temporary");
        CHECK(!ui.find({Command::GuideMenu})&&!ui.key('T',false,true)&&read(file)==unchanged);
        checkTools();
        auto qWrites=m.xmp.writes.load();
        gpu.resize(900,580,96);draw(L"temporary-small");checkTools();
        CHECK(ui.layout.tools.h==36);
        click(Command::ClearArea);flush();checkTools();
        CHECK(m.state.temporary&&!m.state.roi.valid()&&read(file)==unchanged);
        ui.key('Z',true,false);flush();CHECK(m.state.temporary&&m.state.roi==roi);
        ui.key('Z',true,true);flush();CHECK(m.state.temporary&&!m.state.roi.valid());
        ui.key('Z',true,false);flush();
        ui.key('R',false,false);flush();checkTools();
        CHECK(m.quickCrop()&&!m.state.roi.valid()&&!m.state.selection.localHistogram);
        CHECK(m.xmp.writes==qWrites&&read(file)==unchanged);
        im=ui.layout.image;
        ui.press(im.x+roi.x*im.w,im.y+roi.y*im.h);
        ui.release(im.x+(roi.x+roi.w)*im.w,im.y+(roi.y+roi.h)*im.h);flush();
        CHECK(m.xmp.writes==qWrites+1&&readMetadata(read(file)).crop.valid());
        gpu.resize(800,600,96);m.toast.clear();draw(L"guides-narrow");
        for(auto k:{Command::GuideMenu,Command::RatioLock,Command::RatioMenu,Command::ClearArea})button(k);
        click(Command::GuideMenu);click(Command::RatioMenu);CHECK(ui.ratioOpen());
        click(Command::GuideMenu);CHECK(!ui.ratioOpen());button(Command::CropGuide,0);
        ui.key(VK_ESCAPE,false,false);ui.key('H',false,false);gpu.resize(1366,768,96);draw();
        // Simulate rotation by an external XMP writer while the file is open.
        auto rotatedMeta=readMetadata(read(file));
        rotatedMeta.crop=encodeCrop({roi,-5},m.primary()->meta,rotatedMeta.orientation);
        write(file,patchMetadata(read(file),rotatedMeta,Framing));
        m.xmp.submit(m.primary(),m.metadata(*m.primary()),SyncOp::Watch);
        flush();m.toast.clear();draw(L"19-applied");
        auto cropped=read(file);auto result=readMetadata(cropped);
        CHECK(result.crop.valid()&&result.crop.angle==-5);
        CHECK(cropped.find("AAzz00==")!=cropped.npos&&cropped.find("鸟类 &amp; 日落")!=cropped.npos);
        auto dims=m.projection(m.display()).size({m.frame->w,m.frame->h});
        CHECK(ui.histogram()&&ui.histogram()->count==uint64_t(dims.w)*dims.h);
        CHECK(m.imageSize().w<5000&&m.imageSize().w>4000);
        auto beforeCrop=m.projection(m.display());
        // Opening a straightened crop must not apply the same rectangle twice.
        ui.key('R',false,false);draw();
        auto straight=m.state.roi;
        auto frame=ui.layout.region(straight);
        ui.press(frame.cx(),frame.cy());ui.release(frame.cx()+6,frame.cy()+3);flush();
        auto adjusted=readMetadata(read(file));
        CHECK(adjusted.crop.angle==-5&&std::abs(adjusted.crop.rect.w-result.crop.rect.w)<.00001f);
        CHECK(adjusted.diff(result)==Framing);
        ui.key('Z',true,false);flush();CHECK(m.state.roi==straight&&!readMetadata(read(file)).diff(result));
        ui.key('H',false,false);draw();
        click(Command::CropPreview);ui.pointer(-1,-1,false);m.toast.clear();draw(L"browse-angled");
        auto sloped=m.cropOutline();
        CHECK(sloped&&m.projection(m.display(),true)==Projection{});
        CHECK(std::abs((*sloped)[0].y-(*sloped)[1].y)>.01f);
        CHECK((*sloped)[0]==beforeCrop.source(0,0)&&(*sloped)[2]==beforeCrop.source(1,1));
        click(Command::CropPreview);CHECK(m.projection(m.display(),true)==beforeCrop);
        click(Command::Area);click(Command::ClearArea);flush();
        CHECK(!readMetadata(read(file)).crop.valid());
        ui.key('Z',true,false);flush();CHECK(readMetadata(read(file)).diff(result)==0);
        ui.key('H',false,false);draw();
        m.run({Command::Develop});wait();
        CHECK(until([&]{ui.tick();return m.frame&&m.frame->quality==Quality::Develop;},15000));
        CHECK(m.projection(m.display())==beforeCrop);draw(L"20-raw");
        click(Command::CropPreview);draw(L"browse-raw");CHECK(m.cropOutline()==sloped);
        ui.action({Command::Embedded});wait();
        CHECK(m.cropOutline()==sloped);
        ui.key('G',false,false);wait();draw(L"21-grid");
        CHECK(!ui.find({Command::CropPreview})&&!m.cropOutline()&&m.projection(m.display(),true)==beforeCrop);
        ui.key('E',false,false);ui.key('C',false,false);wait();CHECK(m.split());draw(L"22-compare");
        CHECK(!ui.find({Command::CropPreview})&&!m.cropOutline()&&m.projection(m.primary(),true)==m.projection(m.primary()));
        ui.key('E',false,false);wait();
        CHECK(!m.state.cropPreview&&m.state.hand);
        ui.key('Q',false,false);draw();
        CHECK(m.state.temporary&&!m.cropOutline()&&m.projection(m.display(),true)==Projection{});
        im=ui.layout.image;
        ui.press(im.x+.18f*im.w,im.y+.12f*im.h);ui.release(im.x+.64f*im.w,im.y+.65f*im.h);draw();
        auto temporary=m.state.roi;
        CHECK(temporary.valid()&&!ui.layout.angleTag.valid()&&m.state.roiAngle==0&&!ui.key(VK_OEM_6,false,false));
        checkTools();auto existing=m.metadata(*m.primary());auto pending=m.xmp.writes.load();
        ui.key('R',false,false);flush();checkTools();
        CHECK(m.quickCrop()&&m.metadata(*m.primary())==existing&&m.xmp.writes==pending);
        ui.key('H',false,false);draw();
        CHECK(m.state.hand&&!m.state.roi.valid()&&!m.state.selection.localHistogram);
        std::cout<<"PASS Browse: crop preview, noninteractive outline, AF, rotate, pan, DPI, histogram, Q and RAW\n";
        auto current=m.primary();auto path=sidecar(current->path);
        auto source=fs::exists(path)?read(path):original;
        auto oldData=readMetadata(source);
        auto external=patchMetadata(source,Metadata{5,1,"Editorial & final"},Rating|Label|Pick);
        m.run({Command::Stars,1});m.run({Command::Flag,-1});m.run({Command::Color,2});
        write(path,external);m.xmp.flush(true);draw();
        CHECK(!m.problemCount()&&!ui.organizing()&&!ui.find({Command::XmpRetry}));
        CHECK(m.mark()==Mark{1,2,-1}&&m.labels.mark(readMetadata(read(path)))==Mark{1,2,-1});
        m.toast.clear();draw(L"direct-marks");
        write(path,external);CHECK(until([&]{ui.tick();return m.mark().stars==5;}));
        flush();CHECK(m.mark().stars==5&&m.mark().color==0&&m.mark().flag==1);
        draw(L"24-label");m.run({Command::Color,0});flush();CHECK(readMetadata(read(path)).label.empty());
        ui.key('Z',true,false);flush();CHECK(readMetadata(read(path)).label=="Editorial & final");
        m.run({Command::Color,2});write(path,ratedXml(read(path),3));flush();
        CHECK(m.mark()==Mark{3,2,1}&&readMetadata(read(path)).label=="黄色");
        m.run({Command::Flag,0});flush();CHECK(readMetadata(read(path)).flag==0);
        ui.key('Z',true,false);flush();CHECK(readMetadata(read(path)).flag==1);
        ui.key('Z',true,true);flush();CHECK(readMetadata(read(path)).flag==0);
        fs::remove(path);CHECK(until([&]{ui.tick();return m.mark()==Mark{};}));
        CHECK(!fs::exists(path));
        write(path,source);CHECK(until([&]{ui.tick();return m.metadata(*current).diff(oldData)==0;}));
        CHECK(read(jpg)==origJpg&&Input(raw).version()==rawVersion);
        CHECK(!m.state.cropPreview);
        m.run({Command::StraightenPreview});CHECK(m.state.straightenPreview);
        m.state.showCropFrame=false;
    }
    {
        Workspace m(root);m.open({gallery,Source::Folder,{},false,false});
        CHECK(!m.state.cropPreview&&m.state.showCropFrame&&m.state.straightenPreview);
        CHECK(until([&]{m.tick();return !m.scanning;}));
        CHECK(m.count()==5&&!m.stacks.count()&&m.stacks.automatic);
        m.run({Command::StackAuto});CHECK(!m.stacks.automatic);
        CHECK(m.count()==3&&m.stack(1)&&m.cover(1)&&m.item(1)->photo->path==raw);
        CHECK(m.stacks.interval==250);
        m.run({Command::Select,0});m.run({Command::StackSelect,1});m.run({Command::StackGroup});
        CHECK(m.count()==2&&m.stack(0)->members.size()==4);
        m.run({Command::StackDissolve,0});CHECK(m.count()==5&&!m.stacks.count());
        m.run({Command::StackAuto});CHECK(m.stacks.automatic);
        PhotoView ui(m);
        auto click=[&](Command id){
            ui.tick();ui.render(gpu,true);
            auto hit=ui.find({id});CHECK(hit&&hit->enabled);
            auto b=hit->box;ui.press(b.cx(),b.cy());ui.release(b.cx(),b.cy());
        };
        auto group=[&]{
            m.run({Command::Select,0});m.run({Command::StackSelect,1});m.run({Command::StackGroup});
            CHECK(m.count()==4&&m.stacks.count()==1);
            m.filterText(L"02418");CHECK(m.count()==1);
        };
        group();click(Command::StackSettings);ui.input(L"180");click(Command::StackInterval);
        CHECK(m.filter.active()&&!m.stacks.count()&&m.count()==1&&m.stacks.interval==180);
        click(Command::StackSettings);click(Command::StackAuto);CHECK(!m.stacks.automatic&&m.stacks.count()==1);
        click(Command::StackReset);CHECK(!m.stacks.count()&&!ui.organizing());
        m.filterText({});CHECK(m.count()==5);
        m.run({Command::StackAuto});group();
        click(Command::StackSettings);ui.input(L"320");click(Command::StackReset);
        CHECK(m.stacks.automatic&&!m.stacks.count()&&m.stacks.interval==320&&m.filter.active());
        m.filterText({});m.run({Command::StackAuto});CHECK(m.count()==5&&!m.stacks.count());
    }
}
// Optional real-world packet. Its parent directory is never opened as a
// gallery. Only the public test copy receives changes.
void rapidCrops(const fs::path& gallery,const fs::path& packet){
    auto file=sidecar(gallery/L"DSC02418.ARW");
    auto originalBytes=read(packet);
    auto previous=readMetadata(originalBytes);
    CHECK(!originalBytes.empty()&&!previous.crop.valid()&&!previous.warped);
    write(file,originalBytes);
    Workspace m(gallery.parent_path()/L"rapid-crops");
    Graphics gpu(nullptr,1520,960,96);
    PhotoView ui(m);
    m.open({gallery/L"DSC02418.ARW",Source::Folder,{},false,false});
    CHECK(until([&]{ui.tick();return !m.scanning&&m.frame&&!m.images.queued();},15000));
    m.xmp.flush(true);ui.tick();ui.render(gpu,true);
    CHECK(!m.problemCount()&&m.metadata(*m.primary())==previous);
    ui.key('R',false,false);ui.render(gpu,true);
    auto image=ui.layout.image;
    CHECK(m.quickCrop()&&image.valid());
    std::vector<double> times;
    auto writes=m.xmp.writes.load();
    for(int i=0;i<120;i++){
        auto px=image.x+image.w*.2f,py=image.y+image.h*.24f;
        auto x=px+image.w*.54f,y=py+image.h*.54f;
        if(i){
            auto b=projectRegion(m.state.roi,image);
            px=b.cx();py=b.cy();x=px+(i%2?1:-1);y=py;
        }
        ui.press(px,py);ui.pointer(x,y,true);
        auto t=Clock::now();
        ui.release(x,y);
        times.push_back(std::chrono::duration<double,std::milli>(Clock::now()-t).count());
        CHECK(m.state.roi.valid()&&m.quickCrop());
    }
    auto last=m.metadata(*m.primary());
    auto t=Clock::now();
    m.xmp.flush(true);ui.tick();
    auto ms=std::chrono::duration<double,std::milli>(Clock::now()-t).count();
    auto actual=read(file);
    CHECK(!m.problemCount()&&readMetadata(actual).diff(previous)==Framing);
    CHECK(!readMetadata(actual).diff(last)&&actual==patchMetadata(originalBytes,last,Framing));
    CHECK(m.xmp.writes>writes&&m.xmp.writes-writes<times.size());
    std::sort(times.begin(),times.end());
    std::cout<<std::format("120 crop releases, handler p50 {:.3f} ms, p95 {:.3f} ms, {} writes, forced drain {:.3f} ms\n",
        times[59],times[113],m.xmp.writes-writes,ms);
    ui.right(image.cx(),image.cy());m.xmp.flush(true);ui.tick();
    CHECK(readMetadata(read(file))==previous&&read(packet)==originalBytes);
}
}
int wmain(int argc,wchar_t** argv)try{
    CHECK(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)));
    Temp scratch;auto gallery=scratch.path/L"样片";makeGallery(argv[1],gallery);
    xml();std::cout<<"XML preservation OK\n";
    metadata(gallery);safety(gallery);moveVersions(gallery);std::cout<<"Burst, rollback & recovery OK\n";
    fourFields(gallery);std::cout<<"Rebuild, orientation, queue recovery and migration OK\n";
    syncing(gallery);std::cout<<"Ratings & notifications OK\n";
    integration(gallery,argc>2?argv[2]:fs::path{});
    if(argc>3)rapidCrops(gallery,argv[3]);
    CHECK(read(gallery/L"DSC02418.ARW")==read(fs::path(argv[1])/L"6868.ARW"));
    std::cout<<passes<<" checks passed\n";CoUninitialize();return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
