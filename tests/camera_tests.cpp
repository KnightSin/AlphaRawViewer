#include "fixtures.hpp"
#include "workspace.hpp"
#include "cameras.hpp"

using namespace test;
namespace {
void formats(){
    CHECK(isRaw(L"DSC_1.neF") && isRaw(L"DSC_2.NRW") && isRaw(L"IMG_3.cr2") && isRaw(L"IMG_4.Cr3"));
    CHECK(!isRaw(L"IMG_4.cr3.xmp") && !isRaw(L"IMG_4.crw") && !isRaw(L"IMG_4.crm"));
    for(size_t i=0;i<std::size(rawExtensions);i++)CHECK(rawFormat(rawExtensions[i])==RawFormat(i));
    Meta m;m.raw=true;m.format=RawFormat::Nef;m.rawType=13;
    CHECK(m.typeText()==L"NEF · HE");m.rawType=14;CHECK(m.typeText()==L"NEF · HE*");
    m.format=RawFormat::Cr3;m.rawType=7;CHECK(m.typeText()==L"CR3 · C-RAW");
    Photo r,j;
    r.path=L"IMG_1.CR3";r.meta=m;r.meta.model=L"EOS R5";r.meta.make=L"CANON";
    j.path=L"IMG_1.JPG";j.meta.model=L"Canon EOS R5";j.meta.make=L"Canon";
    CHECK(matchesPair(r,j));j.meta.make=L"NIKON CORPORATION";CHECK(!matchesPair(r,j));
    r.meta.model=L"Z 6_3";r.meta.make=L"NIKON";r.meta.format=RawFormat::Nef;r.path=L"IMG_1.NEF";
    j.meta.model=L"NIKON Z 6_3";CHECK(matchesPair(r,j));
    r.prepare();CHECK(r.search.find(L"z63")!=std::wstring::npos && r.search.find(L"z6iii")!=std::wstring::npos);
    r.meta.sequence=1;r.meta.burstId=456;
    auto next=r;next.path=L"IMG_2.NEF";next.meta.sequence=2;
    CHECK(sameBurst(r,next,500));next.meta.burstId=457;CHECK(!sameBurst(r,next,500));
    next.meta.burstId=456;next.meta.make=L"CANON";CHECK(!sameBurst(r,next,500));

    libraw_image_sizes_t s{};s.width=6024;s.height=4020;s.raw_width=6288;s.raw_height=4056;
    s.raw_inset_crops[0]={276,48,6000,4000};
    CHECK(cameraCrop(s,6000,4000)==1 && !cameraCrop(s,6024,4020));
    s.raw_inset_crops[0].ctop=9999;CHECK(!cameraCrop(s,6000,4000));

    ViewState state;
    for(int look=1;look<=10;++look){
        state.look=look;state.updateGrade();
        auto sony=state.gradeFor(Brand::Sony);
        CHECK(sony && !state.cameraGrades[size_t(Brand::Nikon)] && !state.cameraGrades[size_t(Brand::Canon)]);
        auto nikon=state.gradeFor(Brand::Nikon),canon=state.gradeFor(Brand::Canon);
        CHECK(sony==state.grade && nikon==state.gradeFor(Brand::Nikon) && canon==state.gradeFor(Brand::Canon));
        CHECK(sony!=nikon && sony!=canon && canon!=nikon);
        CHECK(!cameraLooks(Brand::Canon).names[look].empty() && !cameraLooks(Brand::Nikon).names[look].empty());
        CHECK(!state.jpegGrade);
        auto cv=canon->sample({.7f,.4f,.3f}),nv=nikon->sample({.7f,.4f,.3f});
        CHECK(std::abs(cv.r-nv.r)+std::abs(cv.g-nv.g)+std::abs(cv.b-nv.b)>1e-5f);
    }
    state.look=0;state.preset=2;state.updateGrade();
    CHECK(state.gradeFor(Brand::Nikon)==state.jpegGrade && state.gradeFor(Brand::Canon)==state.grade);
    CHECK(!state.cameraGrades[size_t(Brand::Nikon)] && !state.cameraGrades[size_t(Brand::Canon)]);
}

void focus(){
    Meta m;m.format=RawFormat::Cr3;m.model=L"EOS M50";
    unsigned short words[]{34,13,2,2,6000,4000,6000,4000,640,400,640,400,888,0,ushort(-364),0,1};
    libraw_afinfo_item_t af{0x26,0x4949,0,sizeof(words),reinterpret_cast<unsigned char*>(words)};
    readCameraFocus(m,af);
    auto& f=m.focus;
    CHECK(f.validFrame && f.x==3888 && f.y==2364 && f.normalized(1,6000,4000));
    CHECK(!f.normalized(1,6000,2000));
    f={};words[16]=3;readCameraFocus(m,af);CHECK(!f.validFrame);
    words[16]=1;words[2]=65535;readCameraFocus(m,af);CHECK(!f.validFrame);
    words[2]=2;--af.AFInfoData_length;readCameraFocus(m,af);CHECK(!f.validFrame);
    m.format=RawFormat::Nef;
    for(unsigned ver:{300u,301u,400u,401u,402u}){
        unsigned char b[76]{};b[3]=1;
        unsigned short coords[]{8256,5504,2011,3401,232,252};
        size_t pos=(ver<400?0x2a:0x3e)-4;
        memcpy(b+pos,coords,sizeof(coords));
        af={0xb7,0x4949,ver,sizeof(b),b};f={};
        readCameraFocus(m,af);
        CHECK(f.validFrame && f.x==2011 && f.y==3401 && f.normalized(6,8256,5504));
        f={};b[3]=0;readCameraFocus(m,af);CHECK(!f.validFrame);
        b[3]=1;f.mode=0;readCameraFocus(m,af);CHECK(!f.validFrame);
        f={};af.AFInfoData_length=unsigned(pos+11);readCameraFocus(m,af);CHECK(!f.validFrame);
    }
}

void camera(const fs::path& path){
    auto p=inspect(path),idx=inspect(path,true);
    const auto& m=p->meta;
    auto best=m.choose(INT_MAX);
    std::cout<<utf8(path.filename().native())<<"  "<<utf8(m.cameraName())<<"  "<<utf8(m.typeText())
        <<" "<<m.width<<"x"<<m.height<<" preview="<<best.width<<"x"<<best.height
        <<" orient="<<m.orientation<<" style="<<utf8(m.style)
        <<" focus="<<m.focus.x<<","<<m.focus.y<<" "<<utf8(m.focus.modeName())<<std::flush;
    CHECK(m.raw && (m.brand()==Brand::Nikon || m.brand()==Brand::Canon));
    CHECK(idx->meta.fullPreview==m.fullPreview && idx->meta.model==m.model && idx->meta.previews.empty());
    CHECK(!m.when.empty() && m.iso>0 && m.exposure>0);
    const bool rawOnly=path.filename()==L"Canon-EOS-R5-Mark-II-C-RAW.CR3" ||
        path.filename()==L"Canon-EOS-R5-Mark-II-RAW.CR3" || path.filename()==L"Canon-EOS-R8.CR3";
    CHECK(m.rawPreviewOnly==rawOnly && idx->meta.rawPreviewOnly==rawOnly);
    CHECK(rawOnly?(!best.size && !m.fullPreview):best.size>0);
    CHECK(p->search.find(lower(m.make))!=std::wstring::npos);
    CHECK(c2::decode(*idx,Quality::Thumb)->quality==Quality::Thumb);
    auto fast=c2::decode(*p,Quality::Fast);
    CHECK(rawOnly?(fast->reducedRaw && std::max(fast->w,fast->h)<=1620):fast->quality==Quality::Fast);
    CHECK(Need{p,Quality::Thumb}.lane()==(rawOnly?Quality::Develop:Quality::Thumb));
    if(m.fullPreview)CHECK(c2::decode(*idx,Quality::Full)->quality==Quality::Full);
    auto developed=c2::decode(*idx,Quality::Develop);
    auto w=m.width,h=m.height;
    if(m.orientation>=5)std::swap(w,h);
    std::cout<<" developed="<<developed->w<<"x"<<developed->h<<std::endl;
    CHECK(developed->w==w && developed->h==h && developed->quality==Quality::Develop);
    CHECK(!developed->reducedRaw && developed->size()==size_t(w)*h*4);
    CHECK(Input(path).version()==p->file);
    if(m.model==L"EOS M50"){
        CHECK(m.width==6000 && m.height==4000 && m.focus.x==3888 && m.focus.y==2364);
        CHECK(m.rawType==(path.filename()==L"IMG_0483_craw.CR3"?7:4));
    }
    if(m.model==L"D3S" || m.model==L"D4")CHECK(m.rawType==3 && m.style==L"VIVID" && m.focus.mode==0);
    if(path.filename()==L"Nikon-Z8-HE-Star.NEF")CHECK(m.rawType==14);
    if(path.filename()==L"Nikon-Z8-HE.NEF")CHECK(m.rawType==13);
}

void mixed(const fs::path& src,const fs::path& root){
    auto folder=root/L"混合选片",db=root/L"index";
    fs::create_directories(folder);
    auto nik=folder/L"DSC_0101.NeF",canon=folder/L"IMG_0201.CR3",sony=folder/L"DSC00001.ARW";
    fs::copy_file(src/L"brands/iss030e122639.NEF",nik);
    fs::copy_file(src/L"brands/IMG_0483_craw.CR3",canon);
    fs::copy_file(src/L"8846.ARW",sony);
    auto c=inspect(canon);
    auto image=c->meta.choose(1200);
    auto jpeg=Input(canon).read(image.offset,image.size);
    auto paired=folder/L"IMG_0201.JPG";
    std::ofstream(paired,std::ios::binary).write(reinterpret_cast<char*>(jpeg.data()),jpeg.size());
    CHECK(matchesPair(*c,*inspect(paired)));
    Browse request{{},Source::Library,{folder},false,false};
    for(int pass=0;pass<2;++pass){
        Message last;
        scan(request,pass,db,{},[&](Message&& msg){if(msg.type==Update::Complete)last=std::move(msg);});
        CHECK(last.items.size()==3 && last.info.warning.empty() && last.info.reused==pass*3);
        for(auto& row:last.items){
            auto p=inspect(row.photo->path);
            auto& a=row.photo->meta;auto& b=p->meta;
            CHECK(a.brand()==b.brand() && a.make==b.make && a.model==b.model && a.format==b.format);
            CHECK(a.rawType==b.rawType && a.focus.x==b.focus.x && a.orientation==b.orientation);
            CHECK(a.fullPreview==b.fullPreview && a.burstId==b.burstId && a.sequence==b.sequence);
            CHECK(a.cameraSerial==b.cameraSerial && a.style==b.style && row.photo->search==p->search);
            CHECK(row.companion.empty()==(b.brand()!=Brand::Canon));
        }
    }
    {
        Workspace ws(root/L"workspace",{},512*MiB);
        auto settle=[&]{
            CHECK(until([&]{ws.tick();return ws.frame && ws.settled() && !ws.scanning && !ws.images.queued();},30000));
            CHECK(ws.issue.empty() && ws.warning.empty());
        };
        ws.open({nik,Source::Folder,{},false,false});settle();
        CHECK(ws.primary()->meta.brand()==Brand::Nikon && ws.count()==3);
        ws.run({Command::Look,4});settle();
        CHECK(ws.gradeLabel()==L"模拟 VI" && ws.applied()==ws.state.cameraGrades[size_t(Brand::Nikon)] && ws.applied());
        ws.run({Command::SideBySide});settle();
        CHECK(ws.split() && ws.otherPhoto()->meta.brand()==Brand::Nikon && ws.applied(true)==ws.state.cameraGrades[size_t(Brand::Nikon)]);
        CHECK(ws.applied() && ws.applied()!=ws.applied(true));
        ws.run({Command::Single});settle();
        ws.filterText(L"canon");settle();
        CHECK(ws.count()==1 && ws.primary()->meta.brand()==Brand::Canon && ws.hasPair());
        CHECK(ws.gradeLabel()==L"模拟 风光" && ws.applied()==ws.state.cameraGrades[size_t(Brand::Canon)] && ws.applied());
        ws.run({Command::Jpeg});settle();CHECK(ws.pairedView() && !ws.applied());
        ws.run({Command::Raw});settle();CHECK(!ws.pairedView() && ws.applied());
        ws.filterText(L"sony");settle();
        CHECK(ws.count()==1 && ws.gradeLabel()==L"模拟 VV" && ws.applied()==ws.state.grade && ws.applied());
        ws.run({Command::Embedded});settle();CHECK(!ws.applied() && !ws.developing());
    }
    // Test only on the temporary copies. A cross-brand same-stem collision
    // must never publish ambiguous Lightroom metadata.
    XmpSync sync(db);
    for(auto path:{nik,canon,sony}){
        auto photo=inspect(path);
        Metadata mark;mark.rating=4;mark.flag=1;mark.crop={{.2f,.25f,.6f,.5f},0};
        CHECK(sync.submit(photo,mark,SyncOp::Edit,{},Rating|Pick|Framing));
        sync.flush(true);
        auto replies=sync.take();CHECK(replies.size()==1 && replies.front().problem.empty());
        Input side(sidecar(path));auto bytes=side.read(0,side.version().size);
        auto parsed=readMetadata({reinterpret_cast<const char*>(bytes.data()),bytes.size()});
        CHECK(parsed.rating==4 && parsed.flag==1 && parsed.crop.valid());
        CHECK(photo->file==Input(path).version());
    }
    auto collision=folder/L"DSC_0101.CR3";
    fs::copy_file(canon,collision);
    auto stamp=Input(sidecar(nik)).version();
    sync.enqueue(inspect(collision),2,SyncOp::Edit);
    sync.flush(true);
    auto replies=sync.take();
    CHECK(!replies.empty() && !replies.front().problem.empty() && Input(sidecar(nik)).version()==stamp);
    for(auto target:{L"fake.NEF",L"fake.CR2",L"fake.ARW"}){
        fs::copy_file(canon,root/target);
        rejected([&]{inspect(root/target);});
    }
    fs::copy_file(sony,root/L"renamed.NEF");
    rejected([&]{inspect(root/L"renamed.NEF");});
    fs::copy_file(nik,root/L"renamed.NRW");
    rejected([&]{inspect(root/L"renamed.NRW");});
    auto bad=root/L"short.CR3";
    std::ofstream(bad,std::ios::binary).write("bad",3);
    rejected([&]{inspect(bad);});
}
} // namespace
int wmain(int argc,wchar_t** argv) try{
    if(argc==1){formats();focus();}
    else {
        CHECK(argc==3);
        fs::path src=argv[1];
        std::ifstream manifest{fs::path(argv[2])};
        std::string row;
        CHECK(std::getline(manifest,row));
        int files=0,failed=0;
        while(std::getline(manifest,row)){
            if(row.empty())continue;
            auto path=src/L"brands"/row.substr(0,row.find(','));
            try{camera(path);++files;}
            catch(const std::exception& e){++failed;std::cerr<<" FAIL "<<utf8(path.filename().native())<<" "<<e.what()<<std::endl;}
        }
        CHECK(!failed && files>=6);
        std::cout<<"Decoded "<<files<<" full RAW files"<<std::endl;
        Temp temp;mixed(src,temp.path);
    }
    std::cout<<"PASS "<<passes<<" camera checks"<<std::endl;return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
