#include "ratings.hpp"
#include "../tests/check.hpp"
#include <fstream>
#include <unistd.h>

using namespace test;
using namespace alpha;
namespace {
void packets(){
    std::string base=R"(<?xpacket begin=""?>
<x:xmpmeta xmlns:x="adobe:ns:meta/">
 <r:RDF xmlns:r="http://www.w3.org/1999/02/22-rdf-syntax-ns#">
  <r:Description r:about="" xmlns:a="http://ns.adobe.com/xap/1.0/" a:Rating=' 4 '
    xmlns:crs="http://ns.adobe.com/camera-raw-settings/1.0/" crs:CropLeft="0.23500">
   <!-- do not rewrite -->
   <a:Label>Travel &amp; Friends</a:Label>
   <crs:History><r:Description a:Rating="1"/></crs:History>
  </r:Description>
 </r:RDF>
</x:xmpmeta>
<?xpacket end="w"?>)";
    CHECK(readTags(base)==Tags{4,0,"Travel & Friends"});
    auto rated=patchTags(base,{3},Field::Stars);
    auto expected=base;expected.replace(expected.find(" 4 "),3," 3 ");
    CHECK(rated==expected);
    auto label=patchTags(rated,{-2,0,"A & <B> ' \""},Field::Color);
    CHECK(readTags(label)==Tags{3,0,"A & <B> ' \""});
    CHECK(label.find("crs:CropLeft=\"0.23500\"")!=label.npos);
    auto rejectedPhoto=patchTags(base,{-2,-1},Field::Flag);
    CHECK(readTags(rejectedPhoto)==Tags{4,-1,"Travel & Friends"});
    CHECK(rejectedPhoto.find("xmpDM:pick=\"-1\"")!=base.npos && rejectedPhoto.find("xmpDM:good=\"false\"")!=base.npos);
    auto clear=patchTags(rejectedPhoto,{},Field::Flag);
    CHECK(readTags(clear).flag==0 && clear.find("xmpDM:good=")==base.npos);
    auto clean=patchTags(patchTags(clear,{},Field::Stars),{},Field::Color);
    CHECK(readTags(clean)==Tags{} && clean.find("<r:Description a:Rating=\"1\"/>")!=base.npos);
    std::string head=R"(<r:RDF xmlns:r="http://www.w3.org/1999/02/22-rdf-syntax-ns#"><r:Description xmlns:q="http://ns.adobe.com/xap/1.0/" xmlns:d="http://ns.adobe.com/xmp/1.0/DynamicMedia/")";
    auto body=head+R"( d:good="TRUE"><q:Rating>2</q:Rating><q:Label/></r:Description></r:RDF>)";
    CHECK(readTags(head+R"( q:Rating="4.00"/></r:RDF>)").rating==4);
    CHECK(readTags(body)==Tags{2,1,""});
    CHECK(readTags(patchTags(body,{0,0,"purple"},Field::Color)).mark()==Mark{2,5,1});
    CHECK(readTags(patchTags({},Tags{5},Field::Stars)).rating==5);
    CHECK(readTags(head+R"( q:Rating="-1" d:pick="-1"/></r:RDF>)")==Tags{-1,-1,{}});
    for(auto bad:{"","<invalid/>","<!DOCTYPE bad><bad/>","<r:RDF>","<?xml version='1.0'?>"})
        rejected([&]{readTags(bad);});
    for(auto bad:{" q:Rating='6'/>"," d:pick='1' d:good='false'/>"," d:pick='-2'/>"," q:Rating='4'><q:Rating>3</q:Rating></r:Description>",
                  " r:about='x'/>"," q:Label='&#0;'/>"," q:Rating='2.3'/>"})
        rejected([&]{readTags(head+bad+"</r:RDF>");});
    rejected([&]{readTags("<!DOCTYPE foo [<!ENTITY ext SYSTEM 'file:///never'>]>"+body);});
    for(int i=0;i<=5;++i){
        Tags t;t.change(Field::Color,i);CHECK(t.mark().color==i);
        t.change(Field::Stars,i);CHECK(t.mark().stars==i);
    }
}
std::string readFile(const fs::path& p){
    std::ifstream in(p,std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in),{});
}
void files(){
    auto dir=fs::temp_directory_path()/std::format("alpha-xmp-{}-{}",getpid(),Clock::now().time_since_epoch().count());
    CHECK(fs::create_directory(dir));
    auto raw=dir/"旅行 01.NEF",path=dir/"旅行 01.xmp";
    std::ofstream(raw)<<"unchanged";
    auto p=std::make_shared<Photo>();p->path=raw;p->meta.raw=true;p->file=Input(raw).version();
    Sidecars list;list.add(raw,false);CHECK(list.read(*p).tags==Tags{} && !fs::exists(path));
    auto save=[&](Field f,Tags a,Tags b){return saveTags({p,path,a,b},f);};
    CHECK(save(Field::Stars,{},{5}).problem.empty());
    auto xml=readFile(path);
    CHECK(readTags(xml).rating==5);
    // A different field has changed externally since the view was scanned.
    auto flag=save(Field::Flag,{},Tags{-2,1});
    if(!flag.problem.empty())throw Problem(flag.problem);
    CHECK(flag.actual==Tags{5,1,{}});
    auto outcome=save(Field::Color,{},Tags{-2,0,"绿色"});
    CHECK(outcome.problem.empty() && outcome.actual==Tags{5,1,"绿色"});
    list.add(path,true);
    CHECK(list.read(*p).tags==outcome.actual);
    xml=readFile(path);
    auto conflict=save(Field::Stars,{2},{4});
    CHECK(!conflict.problem.empty() && conflict.actual.rating==5 && readFile(path)==xml);
    Sidecars dup=list;dup.add(dir/"旅行 01.CR3",false);
    CHECK(!dup.read(*p).problem.empty());
    list.add(dir/"旅行 01.XMP",true);CHECK(!list.read(*p).problem.empty());
    CHECK(!saveTags({p,raw,{},{2}},Field::Stars).problem.empty());
    auto different=dir/"other.xmp";
    CHECK(!saveTags({p,different,{},{2}},Field::Stars).problem.empty() && !fs::exists(different));
    fs::permissions(path,fs::perms::owner_read);
    CHECK(!save(Field::Stars,{5},{4}).problem.empty() && readFile(path)==xml);
    fs::permissions(path,fs::perms::owner_all);
    fs::rename(path,different);
    fs::create_symlink(different,path);
    CHECK(!save(Field::Stars,{5},{1}).problem.empty() && readFile(different)==xml);
    fs::rename(path,dir/"link");
    fs::create_hard_link(different,path);
    CHECK(!save(Field::Stars,{5},{1}).problem.empty() && readFile(different)==xml);
    fs::rename(path,dir/"hardlink");
    std::ofstream(path)<<"<broken>";
    CHECK(!save(Field::Stars,{5},{1}).problem.empty() && readFile(path)=="<broken>");
    CHECK(readFile(raw)=="unchanged");
    std::ofstream(path)<<xml;
    std::ofstream(raw,std::ios::app)<<"external change";
    CHECK(!save(Field::Stars,{5},{3}).problem.empty() && readFile(path)==xml);
}
}
int main()try{
    packets();files();std::cout<<"PASS "<<passes<<" XMP compatibility and file protection checks\n";
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
