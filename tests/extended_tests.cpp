#include "fixtures.hpp"
#include "workspace.hpp"
#include <set>

using namespace test;
namespace {
// A small uncompressed Bayer negative for the shared DNG path. No real
// camera imagery or vendor-specific codecs are represented by this fixture.
void syntheticDng(const fs::path& file,std::string maker,std::string model,bool invalid=false,unsigned w=320,unsigned h=240){
    constexpr unsigned base=1024;
    Bytes b(base+w*h*2);
    auto u16=[&](size_t i,uint32_t v){b.at(i)=uint8_t(v);b.at(i+1)=uint8_t(v>>8);};
    auto u32=[&](size_t i,uint32_t v){u16(i,v);u16(i+2,v>>16);};
    b[0]='I';b[1]='I';u16(2,42);u32(4,8);
    unsigned pos=10,slot=512;
    auto entry=[&](unsigned tag,unsigned type,unsigned count,unsigned value){
        u16(pos,tag);u16(pos+2,type);u32(pos+4,count);u32(pos+8,value);pos+=12;
    };
    auto text=[&](unsigned tag,const std::string& s){
        CHECK(s.size()>=4 && slot+s.size()<base);
        entry(tag,2,unsigned(s.size()+1),slot);
        for(auto c:s)b.at(slot++)=uint8_t(c);
        ++slot;
    };
    entry(254,4,1,0);entry(256,4,1,w);entry(257,4,1,h);entry(258,3,1,16);
    entry(259,3,1,1);entry(262,3,1,32803);text(271,maker);text(272,model);
    entry(273,4,1,base);entry(274,3,1,1);entry(277,3,1,1);entry(278,4,1,h);
    entry(279,4,1,w*h*2);entry(284,3,1,1);entry(33421,3,2,0x00020002);
    entry(33422,1,4,0x02010100);
    entry(0x8827,3,1,invalid?65535:125);entry(0x9204,10,1,956);
    u32(956,0xffffffff);u32(960,invalid?0:2);entry(0xa403,3,1,invalid?5:1);
    entry(50706,1,4,0x401);entry(50707,1,4,0x101);
    text(50708,maker+" "+model);entry(50717,4,1,4095);
    entry(50721,10,9,800);
    for(unsigned i=0;i<9;i++){u32(800+i*8,i%4==0?1:0);u32(804+i*8,1);}
    entry(50728,5,3,900);
    for(unsigned i=0;i<3;i++){u32(900+i*8,1);u32(904+i*8,1);}
    entry(50778,3,1,21);u16(8,(pos-10)/12);
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++)u16(base+2*(y*w+x),128+2560*x/w+240*y/h);
    std::ofstream out(file,std::ios::binary);
    out.write(reinterpret_cast<const char*>(b.data()),std::streamsize(b.size()));CHECK(out.good());
}
Metadata marksFor(const Photo& p){
    Input side(sidecar(p.path));
    auto bytes=side.read(0,side.version().size);
    return readMetadata({reinterpret_cast<const char*>(bytes.data()),bytes.size()});
}
void formats(const fs::path& temp){
    CHECK(rawExtension(L".3fR") && rawExtension(L".IIQ") && rawExtension(L".Fff") && rawExtension(L".rWL"));
    CHECK(!rawExtension(L".raw") && !isRaw(L"x.dng.xmp") && !isRaw(L"x.insp") && !isRaw(L"x.insv"));
    CHECK(brandFromMake(L"RICOH IMAGING COMPANY, LTD.")==Brand::Ricoh);
    CHECK(brandFromMake(L"Leica Camera AG")==Brand::Leica && brandFromMake(L"DJI")==Brand::DJI);
    CHECK(brandFromMake(L"Arashi Vision")==Brand::Insta360);
    // Accept the real Ace Pro 2 clock skew only with matching exposure data.
    Photo raw,jpeg;
    raw.path=temp/L"pair.dng";jpeg.path=temp/L"pair.jpg";
    raw.meta.raw=true;raw.meta.format=RawFormat::Dng;
    for(auto m:{&raw.meta,&jpeg.meta}){
        m->make=L"Arashi Vision";m->model=L"Insta360 Ace Pro 2";
        m->width=8192;m->height=6144;m->iso=100;m->aperture=2.65;m->exposure=.001145;
    }
    raw.meta.when=L"2024-09-02 17:26:59";jpeg.meta.when=L"2024-09-02 17:27:01";
    CHECK(matchesPair(raw,jpeg));
    auto mismatch=[&](auto change){
        auto other=jpeg;change(other.meta);CHECK(!matchesPair(raw,other));
    };
    mismatch([](Meta& m){m.iso=200;});
    mismatch([](Meta& m){m.aperture=2.8;});
    mismatch([](Meta& m){m.exposure=.01;});
    mismatch([](Meta& m){m.width=4096;});
    mismatch([](Meta& m){m.model=L"Insta360 X4";});
    mismatch([](Meta& m){m.when=L"2024-09-02 17:27:02";});
    mismatch([](Meta& m){m.when=L"2024-09-02 17:26:58";});
    mismatch([](Meta& m){m.subSecond=L"01";});
    raw.meta.make=jpeg.meta.make=L"SONY";raw.meta.model=jpeg.meta.model=L"ILCE-7CM2";raw.meta.format=RawFormat::Arw;
    CHECK(!matchesPair(raw,jpeg));
    CHECK(validRawResolution(RawFormat::Iiq,14308,10760));
    CHECK(!validRawResolution(RawFormat::Arw,14308,10760));
    CHECK(!validRawResolution(RawFormat::Dng,16000,11000) && !validRawResolution(RawFormat::Raf,17000,6000));
    auto file=temp/L"IMG001.dNg";
    syntheticDng(file,"Arashi Vision","Insta360 Test");
    auto p=inspect(file);
    CHECK(p->meta.format==RawFormat::Dng && p->meta.brand()==Brand::Insta360 && p->meta.rawPreviewOnly);
    CHECK(p->search.find(L"影石")!=std::wstring::npos);
    CHECK(p->meta.iso==125 && p->meta.hasEV && p->meta.ev==-.5 && p->meta.whiteBalance==L"手动");
    CHECK(p->meta.cameraName()==L"Insta360 Test" && p->meta.typeText()==L"DNG");
    auto bad=temp/L"invalid.dng";
    syntheticDng(bad,"Arashi Vision","Insta360 X4",true);
    auto missing=inspect(bad);
    CHECK(!missing->meta.iso && !missing->meta.hasEV && missing->meta.whiteBalance.empty());
    CHECK(missing->meta.typeText()==L"DNG");
    auto large=temp/L"large.dng";
    syntheticDng(large,"Arashi Vision","Insta360 X4",false,3456,1728);
    auto bayer=inspect(large,true);
    CHECK(bayer->meta.typeText()==L"DNG · 左右双鱼眼");
    for(auto q:{Quality::Thumb,Quality::Fast}){
        auto reduced=decode(*bayer,q);
        CHECK(reduced->reducedRaw && reduced->w==(q==Quality::Thumb?416:1620) && reduced->h*2==reduced->w);
        auto& px=reduced->pixels;
        CHECK(px[1]<px[4*(reduced->w/2)+1] && px[4*(reduced->w/2)+1]<px[4*(reduced->w-1)+1]);
    }
    for(auto q:{Quality::Thumb,Quality::Fast,Quality::Develop}){
        auto f=decode(*p,q);
        CHECK(f->size()>0 && f->reducedRaw==(q!=Quality::Develop));
        if(q==Quality::Develop)CHECK(f->w==320 && f->h==240 && f->pixels[0]!=f->pixels[f->size()-4]);
    }
    auto other=temp/L"untitled.dng";
    syntheticDng(other,"Example","Test Camera");
    auto unknown=inspect(other);
    CHECK(unknown->meta.brand()==Brand::Generic && decode(*unknown,Quality::Develop)->w==320);
    CHECK(!unknown->meta.hasEV && unknown->meta.whiteBalance.empty() && unknown->meta.iso==0);
    XmpSync sync(temp);
    Metadata mark;mark.rating=5;mark.flag=1;
    CHECK(sync.submit(p,mark,SyncOp::Edit,{},Rating|Pick));sync.flush(true);
    CHECK(marksFor(*p).rating==5 && marksFor(*p).flag==1 && Input(file).version()==p->file);
    auto old=Input(sidecar(file)).version();
    fs::copy_file(file,temp/L"IMG001.RAF");
    rejected([&]{inspect(temp/L"IMG001.RAF");});
    sync.take();
    sync.enqueue(p,2,SyncOp::Edit);sync.flush(true);
    auto replies=sync.take();
    CHECK(!replies.empty() && !replies.front().problem.empty() && Input(sidecar(file)).version()==old);
    for(auto ext:{L".rw2",L".rwl",L".iiq",L".3fr",L".fff",L".pef",L".orf",L".srw",L".arw"}){
        auto path=temp/(L"renamed"+std::wstring(ext));
        fs::copy_file(other,path);rejected([&]{inspect(path);});
    }
    ViewState state;
    CHECK(!state.gradeFor(Brand::Leica));
    for(int i=1;i<=10;++i){
        state.look=i;state.updateGrade();
        std::set<CubePtr> unique;
        for(auto brand:{Brand::Sony,Brand::Canon,Brand::Nikon,Brand::Fujifilm,Brand::Panasonic,Brand::Ricoh,Brand::Leica,Brand::Generic}){
            auto grade=state.gradeFor(brand);
            CHECK(grade && grade==state.gradeFor(brand) && unique.insert(grade).second);
            CHECK(!cameraLooks(brand).labels[i].empty());
        }
        CHECK(state.gradeFor(Brand::Insta360)==state.gradeFor(Brand::DJI));
        CHECK(state.gradeFor(Brand::PhaseOne)==state.gradeFor(Brand::Generic));
    }
}
void camera(const fs::path& path){
    auto p=inspect(path),cached=inspect(path,true);
    const auto& m=p->meta;
    auto best=m.choose(INT_MAX);
    auto name=path.filename();
    CHECK(m.raw && extendedFormat(m.format) && !m.make.empty() && !m.model.empty());
    CHECK(!m.when.empty() && m.iso>0 && p->search.find(lower(m.make))!=std::wstring::npos);
    CHECK(m.fullPreview==cached->meta.fullPreview && cached->meta.previews.empty());
    CHECK(m.rawPreviewOnly==cached->meta.rawPreviewOnly && m.brand()==cached->meta.brand());
    if(m.brand()==Brand::Insta360){
        CHECK(m.format==RawFormat::Dng && m.make==L"Arashi Vision" && m.rawPreviewOnly && m.previews.empty());
        CHECK(m.rawType==int(SensorKind::Bayer) && m.hasEV && m.whiteBalance==L"自动" && m.exposure>0 && m.aperture>0 && m.focal>0);
        CHECK(p->search.find(L"影石")!=std::wstring::npos && !m.focus.validFrame);
        if(name==L"IMG_20220716_142858_00_008.dng"){
            CHECK(m.cameraName()==L"Insta360 ONE RS" && m.iso==102 && m.ev==-1);
            CHECK(m.width==3264 && m.height==6528 && m.typeText()==L"DNG · 上下双鱼眼");
        }else if(name==L"IMG_20240526_181746_00_076.dng"){
            CHECK(m.cameraName()==L"Insta360 X4" && m.iso==123 && m.ev==0);
            CHECK(m.width==11904 && m.height==5952 && m.typeText()==L"DNG · 左右双鱼眼");
        }else if(name==L"IMG_20240902_172656_049.dng"){
            CHECK(m.cameraName()==L"Insta360 Ace Pro 2" && m.iso==100 && m.ev==0);
            CHECK(m.width==8192 && m.height==6144 && m.typeText()==L"DNG");
        }else throw Problem("Unknown Insta360 fixture");
    }
    if(m.format==RawFormat::Raf){
        CHECK(m.brand()==Brand::Fujifilm && !m.style.empty() && m.focus.normalized(m.orientation,m.width,m.height));
        if(name==L"Fujifilm-X-T4.RAF")CHECK(m.width==6240 && m.height==4160 && m.focus.x==2517);
        if(name==L"Fujifilm-GFX-100S-II.RAF")CHECK(m.width==11648 && m.height==8736 && m.style==L"ETERNA");
        if(name==L"Fujifilm-X100VI.RAF")CHECK(m.width==7728 && m.height==5152 && m.orientation==8);
    }
    if(m.format==RawFormat::Rw2){
        CHECK(m.brand()==Brand::Panasonic && !m.style.empty());
        if(name==L"Panasonic-DC-S5M2.RW2")CHECK(m.lens.starts_with(L"LUMIX") && m.focus.y==780 && m.style==L"生动");
    }
    if(m.format==RawFormat::Rwl)CHECK(m.brand()==Brand::Leica && m.width==3968 && m.height==2232);
    if(name==L"Ricoh-GR-III.DNG")CHECK(m.brand()==Brand::Ricoh && m.width==6000 && m.height==4000 && m.fullPreview);
    if(name==L"Ricoh-GR-III.DNG")CHECK(m.focus.validFrame && m.focus.x==360 && m.focus.y==240 && m.style==L"标准");
    if(name==L"Ricoh-GR-IV-Mono.DNG")CHECK(m.focus.mode==Focus::snap && !m.focus.validFrame && m.style==L"标准单色");
    if(name==L"Leica-Q2.DNG")CHECK(m.brand()==Brand::Leica && m.width==8368 && m.height==5584 && m.fullPreview);
    if(name==L"Leica-M10.DNG")CHECK(m.choose(1200).width==1440 && best.width==5952);
    if(name==L"Apple-iPhone-12-Pro.DNG")CHECK(m.rawType==int(SensorKind::Linear) && m.brand()==Brand::Generic);
    if(name.native().starts_with(L"DJI-"))CHECK(m.brand()==Brand::DJI && m.format==RawFormat::Dng);
    if(name.native().starts_with(L"Hasselblad-"))CHECK(m.brand()==Brand::Hasselblad);
    if(m.format==RawFormat::Iiq || m.format==RawFormat::Fff)CHECK(best.rgb8);
    auto thumb=decode(*cached,Quality::Thumb);
    CHECK(thumb->quality==Quality::Thumb && std::max(thumb->w,thumb->h)<=416);
    auto fast=decode(*p,Quality::Fast);
    CHECK(fast->reducedRaw==m.rawPreviewOnly && fast->size()>0);
    if(m.fullPreview)CHECK(decode(*cached,Quality::Full)->quality==Quality::Full);
    auto f=decode(*cached,Quality::Develop);
    int w=m.width,h=m.height;if(m.orientation>=5)std::swap(w,h);
    CHECK(f->w==w && f->h==h && !f->reducedRaw && f->size()==size_t(w)*h*4);
    bool mono=m.rawType==int(SensorKind::Mono);
    bool color=false,nonflat=false;
    for(size_t i=0;i<f->size();i+=4*919){
        auto v=f->pixels.data()+i;
        nonflat|=v[1]!=f->pixels[1];color|=v[0]!=v[1]||v[1]!=v[2];
    }
    CHECK(nonflat && color!=mono && Input(path).version()==p->file);
    if(m.brand()==Brand::Insta360){
        for(auto& sample:{thumb,fast}){
            CHECK(sample->w*h==sample->h*w && sample->reducedRaw);
            auto edge=std::max(sample->w,sample->h);
            CHECK(edge==(sample==thumb?416:1620));
            // Compare normalized, corresponding RGB samples against the full frame.
            double delta=0;int n=0;
            for(int y=0;y<sample->h;y+=7)for(int x=0;x<sample->w;x+=7){
                int sx=2*(x*(w/2)/sample->w),sy=2*(y*(h/2)/sample->h);
                for(int channel=0;channel<3;++channel){
                    delta+=std::abs(int(sample->pixels[(y*sample->w+x)*4+channel])-f->pixels[(sy*w+sx)*4+channel]);
                    ++n;
                }
            }
            CHECK(delta/n<12);
        }
    }
    std::cout<<utf8(name.native())<<" | "<<utf8(m.cameraName())<<" | "<<utf8(m.typeText())<<" | "
             <<(m.rawPreviewOnly?"RAW":best.rgb8?"RGB":"JPEG")<<" "<<best.width<<"x"<<best.height
             <<" | "<<f->w<<"x"<<f->h<<std::endl;
}
void mixed(const fs::path& dir,const fs::path& root){
    auto folder=root/L"混合图库";fs::create_directory(folder);
    constexpr const wchar_t* names[]{L"Fujifilm-X-T4.RAF",L"Panasonic-G9.RW2",L"Ricoh-GR-III.DNG",L"Leica-M10.DNG",
        L"DJI-Mavic-3-Pro.DNG",L"PhaseOne-P40Plus.IIQ",L"Hasselblad-CFV50c.3FR",L"OM-System-OM-1.ORF",
        L"Pentax-K2000.PEF",L"Samsung-NX300.SRW",L"Leica-D-LUX6.RWL",L"Hasselblad-CFV50c.FFF"};
    int n=0;
    for(auto name:names)fs::copy_file(dir/name,folder/std::format(L"photo{:03}{}",++n,fs::path(name).extension().native()));
    syntheticDng(folder/L"test.DNG","Arashi Vision","Insta360 Test");++n;
    Browse request{{},Source::Library,{folder},false,false};
    for(int pass=0;pass<2;pass++){
        Message last;
        scan(request,pass,root,{},[&](Message&& msg){if(msg.type==Update::Complete)last=std::move(msg);});
        CHECK(last.info.warning.empty() && int(last.items.size())==n && int(last.info.reused)==pass*n);
        for(auto& it:last.items){
            auto orig=inspect(it.photo->path);
            CHECK(it.photo->search==orig->search && it.photo->meta.brand()==orig->meta.brand());
            CHECK(it.photo->meta.typeText()==orig->meta.typeText() && it.photo->meta.style==orig->meta.style);
        }
    }
    Workspace ws(root/L"data",{},768*MiB);
    auto settle=[&](){
        CHECK(until([&]{ws.tick();return ws.frame && ws.settled() && !ws.scanning && !ws.images.queued();},45000));
        CHECK(ws.warning.empty() && ws.issue.empty());ws.shown(true);
    };
    ws.open({folder/L"photo001.RAF",Source::Folder,{},false,false});settle();
    CHECK(ws.count()==n);
    for(int i=0;i<n;i++){
        ws.select(i);settle();
        auto p=ws.primary();
        CHECK(ws.markable());
        ws.run({Command::Stars,4});ws.run({Command::Flag,1});ws.xmp.flush(true);ws.tick();
        CHECK(ws.mark().stars==4 && ws.mark().flag==1);
        auto disk=marksFor(*p);
        CHECK(disk.rating==4 && disk.flag==1 && Input(p->path).version()==p->file);
    }
    ws.filterText(L"富士");settle();CHECK(ws.count()==1);
    ws.run({Command::Look,4});settle();
    CHECK(ws.gradeLabel()==L"模拟 Velvia" && ws.applied()==ws.state.gradeFor(Brand::Fujifilm));
    ws.filterText(L"理光");settle();
    CHECK(ws.gradeLabel()==L"模拟 鲜艳" && ws.applied()==ws.state.gradeFor(Brand::Ricoh));
    ws.run({Command::Embedded});ws.filterText(L"影石");settle();
    CHECK(ws.count()==1 && ws.primary()->meta.brand()==Brand::Insta360 && !ws.applied());
    ws.filterText(L"飞思");settle();CHECK(ws.count()==1 && ws.primary()->meta.brand()==Brand::PhaseOne);
}
void insta360(const fs::path& src,const fs::path& root){
    const auto folder=root/L"多机型实拍";
    fs::create_directory(folder);
    constexpr const wchar_t* names[]{L"IMG_20220716_142858_00_008.dng",L"IMG_20240526_181746_00_076.dng",L"IMG_20240902_172656_049.dng"};
    for(auto name:names){
        auto path=src/L"insta360"/name;
        camera(path);
        fs::copy_file(path,folder/name);
    }
    auto pair=src/L"insta360"/names[2];
    pair.replace_extension(L".jpg");
    bool withJpeg=fs::is_regular_file(pair);
    if(withJpeg)fs::copy_file(pair,folder/pair.filename());
    // Keep an unrelated DNG in the same catalog through a 3.1.0 upgrade.
    syntheticDng(folder/L"other.DNG","Example","Test Camera");
    auto rescan=[&](int pass,int reused){
        Message last;
        scan({{},Source::Library,{folder},false,false},pass,root,{},[&](Message&& m){
            if(m.type==Update::Complete)last=std::move(m);
        });
        CHECK(last.info.warning.empty() && last.items.size()==4 && int(last.info.reused)==reused);
        for(auto& item:last.items){
            auto original=inspect(item.photo->path);
            const auto& m=item.photo->meta;
            CHECK(item.photo->search==original->search && m.cameraName()==original->meta.cameraName());
            CHECK(m.iso==original->meta.iso && m.whiteBalance==original->meta.whiteBalance);
            CHECK(m.ev==original->meta.ev && m.hasEV==original->meta.hasEV);
        }
    };
    rescan(0,0);
    {
        Db old(root/catalogFile);
        old.sql("PRAGMA user_version=0;UPDATE photos SET iso=0,has_ev=0,white='' "
                "WHERE model IN ('Insta360 OneRS','Insta360 Ace Pro 2');");
    }
    rescan(1,2);rescan(2,4);
    Workspace ws(root/L"selected",{},1024*MiB);
    auto settle=[&](){
        CHECK(until([&]{ws.tick();return ws.frame && ws.settled() && !ws.scanning && !ws.images.queued();},45000));
        CHECK(ws.warning.empty() && ws.issue.empty());ws.shown(true);
    };
    ws.open({folder/names[0],Source::Folder,{},false,false});settle();
    ws.filterText(L"影石");settle();CHECK(ws.count()==3);
    ws.run({Command::Grid});settle();CHECK(ws.frame->reducedRaw && ws.frame->quality==Quality::Thumb);
    ws.run({Command::Single});settle();
    ws.run({Command::SideBySide});settle();CHECK(ws.split() && ws.otherFrame && ws.otherFrame->reducedRaw);
    ws.run({Command::Single});settle();
    for(int i=0;i<3;++i){
        ws.select(i);settle();
        auto p=ws.primary();
        CHECK(p->path.filename()==names[i] && ws.markable() && ws.frame->reducedRaw);
        ws.run({Command::Stars,i+3});ws.run({Command::Flag,1});ws.xmp.flush(true);ws.tick();
        auto mark=marksFor(*p);
        CHECK(mark.rating==i+3 && mark.flag==1 && Input(p->path).version()==p->file);
    }
    ws.filterText(L"ISO123");settle();CHECK(ws.count()==1 && ws.primary()->meta.model==L"Insta360 X4");
    ws.run({Command::Develop});settle();CHECK(!ws.frame->reducedRaw && ws.frame->w==11904 && ws.frame->h==5952);
    ws.run({Command::Embedded});settle();
    ws.filterText(L"acepro2");settle();CHECK(ws.count()==1 && ws.primary()->meta.iso==100);
    if(withJpeg){
        CHECK(ws.hasPair());
        const auto original=Input(folder/pair.filename()).version();
        ws.run({Command::Jpeg});settle();
        CHECK(ws.pairedView());
        CHECK(ws.frame->w>0 && !ws.frame->reducedRaw && ws.mark().stars==5);
        ws.run({Command::Raw});settle();
        CHECK(!ws.pairedView() && ws.frame->reducedRaw && ws.mark().stars==5);
        CHECK(Input(folder/pair.filename()).version()==original);
        std::cout<<"PASS Insta360 Ace Pro 2 DNG + JPEG pair\n";
    }
    ws.filterText(L"one rs");settle();CHECK(ws.count()==1 && ws.primary()->meta.iso==102);
}
} // namespace

int wmain(int argc,wchar_t** argv)try{
    Temp temp;
    if(argc==1)formats(temp.path);
    else if(argc==3 && std::wstring_view(argv[1])==L"--insta360")insta360(argv[2],temp.path);
    else {
        CHECK(argc==3);
        std::ifstream input{fs::path(argv[2])};
        auto dir=fs::path(argv[1])/L"extended";
        std::string row;CHECK(std::getline(input,row));
        int count=0;
        while(std::getline(input,row)){
            if(row.empty())continue;
            auto path=dir/row.substr(0,row.find(','));
            try {camera(path);++count;}catch(...){std::cerr<<path.filename()<<" failed\n";throw;}
        }
        CHECK(input.eof() && count>=26);
        mixed(dir,temp.path);
    }
    std::cout<<"PASS "<<passes<<" extended checks\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
