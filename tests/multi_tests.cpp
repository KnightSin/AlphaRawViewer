#include "fixtures.hpp"
#include "capture.hpp"
#include <future>
using namespace test;

namespace {
std::string bytes(const fs::path& path){
    std::ifstream f(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};
}
void exercise(const fs::path& src,const fs::path& out){
    Temp temp;
    auto gallery=temp.path/L"gallery";
    makeGallery(src,gallery);
    auto raw=gallery/L"DSC02418.ARW",jpg=gallery/L"DSC02418.JpG",acr=gallery/L"DSC02418.acr";
    auto first=gallery/L"DSC02415.ARW",second=gallery/L"DSC02416.ARW";
    std::ofstream(acr)<<"mask-data";
    std::ofstream(sidecar(first))<<ratedXml({},2);
    std::ofstream(sidecar(second))<<ratedXml({},4);
    auto version=Input(raw).version(),peer=Input(jpg).version();
    Graphics gpu(nullptr,1366,768,96);
    Workspace m(temp.path/L"state");
    PhotoView ui(m);
    auto draw=[&](std::wstring name=L""){
        ui.tick();ui.render(gpu,true);
        if(!out.empty()&&!name.empty())capture(*gpu.readback(),out/(name+L".png"));
    };
    auto wait=[&]{
        draw();
        CHECK(until([&]{ui.tick();return !m.scanning&&(!m.count()||m.frame)&&!m.images.queued();},15000));
        m.xmp.flush(true);draw();
    };
    auto key=[&](unsigned k,bool ctrl=false,bool shift=false){
        CHECK(ui.key(k,ctrl,shift));draw();
    };
    auto box=[&](Command id,int n=0){
        auto h=ui.find({id,n});
        if(!h||!h->enabled)std::cerr<<"Missing control "<<int(id)<<" "<<n<<"\n";
        CHECK(h&&h->enabled);
        auto b=h->box;
        auto hit=ui.at(b.cx(),b.cy());
        CHECK(hit&&hit->action==h->action);
        return b;
    };
    auto click=[&](Command id,int n=0,bool ctrl=false,bool shift=false){
        auto b=box(id,n);ui.press(b.cx(),b.cy(),false,false,shift,ctrl);ui.release(b.cx(),b.cy(),shift);draw();
    };
    auto pick=[&](int n,bool ctrl=false,bool shift=false){click(Command::Select,n,ctrl,shift);};
    auto right=[&](int n){auto b=box(Command::Select,n);ui.pointer(b.cx(),b.cy(),false);ui.right(b.cx(),b.cy());draw();};
    auto mark=[&](int n){return m.marks.get(*m.item(n)->photo);};
    auto clean=[&]{m.toast.clear();ui.pointer(-1,-1,false);draw();};
    m.open({gallery,Source::Folder,{},false,false});wait();
    CHECK(m.count()==5 && m.item(0)->photo->path==first && m.item(3)->photo->path==raw);
    key('G');wait();
    key('G');CHECK(m.state.grid);
    pick(1);pick(3,false,true);
    CHECK(m.index()==1&&m.pickedCount()==3&&m.picked(1)&&m.picked(2)&&m.picked(3));
    pick(3);CHECK(m.index()==3&&m.pickedCount()==3);
    pick(4,true);CHECK(m.index()==3&&m.pickedCount()==4);
    pick(3,true);CHECK(m.index()==4&&m.pickedCount()==3&&!m.picked(3));
    pick(0);CHECK(m.index()==0&&!m.pickedCount());
    pick(4,true);pick(1,true,true);
    CHECK(m.index()==0&&m.pickedCount()==3&&m.picked(4)&&m.picked(1)&&!m.picked(3));
    key(VK_RIGHT,false,true);CHECK(m.selectionEnd()==2&&m.pickedCount()==4&&m.picked(4));
    key(VK_LEFT,false,true);CHECK(m.selectionEnd()==1&&m.pickedCount()==3&&m.picked(4));
    m.run({Command::Sort});draw();CHECK(m.index()==4&&m.selectionEnd()==3&&m.picked(0)&&m.picked(3));
    m.run({Command::Sort});draw();CHECK(m.index()==0&&m.selectionEnd()==1&&m.picked(4)&&m.picked(1));
    key('A',true);CHECK(m.pickedCount()==5);
    key('D',true,true);CHECK(!m.pickedCount()&&!m.deselected()&&m.index()==0);
    key('D',true);CHECK(m.deselected()&&!m.markable());
    key('5');CHECK(mark(0).stars==2);rejected([&]{m.previewMove(0,true);});
    pick(2,true);CHECK(!m.deselected()&&m.index()==2&&!m.pickedCount());
    pick(3,true);key(VK_OEM_2);CHECK(m.index()==3&&!m.pickedCount()&&!m.deselected());
    pick(1,true);key(VK_ESCAPE);CHECK(m.index()==3&&!m.pickedCount());

    // The range includes different ratings. Undo preserves each original,
    // including the difference between no sidecar field and explicit zero.
    pick(0);pick(1,false,true);pick(3,true);
    CHECK(m.batchMarks()&&m.commonMark().stars==-1);
    CHECK(ui.key('L',true,false,false,true));key('5');CHECK(mark(0).stars==2&&mark(1).stars==4&&!mark(3).stars);
    CHECK(ui.key('L',true,false,false,true));key('5');wait();
    CHECK(mark(0).stars==5&&mark(1).stars==5&&mark(3).stars==5&&!mark(2).stars);
    CHECK(readRating(bytes(sidecar(raw))).value==5);
    key('Z',true);wait();
    CHECK(mark(0).stars==2&&mark(1).stars==4&&!mark(3).stars);
    CHECK(readRating(bytes(sidecar(first))).value==2&&readRating(bytes(sidecar(second))).value==4);
    CHECK(!fs::exists(sidecar(raw))||readRating(bytes(sidecar(raw))).value==-2);
    key('Z',true,true);wait();CHECK(m.commonMark().stars==5);
    key(VK_OEM_4);CHECK(m.commonMark().stars==4);
    key('P');key('8');wait();CHECK(m.commonMark()==Mark{4,3,1}&&mark(2)==Mark{});
    clean();draw(L"multi-grid");
    right(1);CHECK(m.index()==0&&m.pickedCount()==3);draw(L"multi-menu");
    click(Command::Flag,-1);CHECK(m.commonMark().flag==-1);
    key('Z',true);CHECK(m.commonMark().flag==1);
    key('8');CHECK(!m.commonMark().color);
    key('Z',true);wait();CHECK(m.commonMark().color==3);
    key('C');wait();CHECK(m.split()&&m.otherIndex()==0&&m.index()==1&&!m.batchMarks());
    key(VK_RIGHT);wait();CHECK(m.index()==3&&m.pickedCount()==3);
    key(VK_ESCAPE);wait();CHECK(!m.split()&&m.pickedCount()==3);

    // Single-view filmstrip starts with just the active photo. Clicking
    // another selected thumbnail changes the target but keeps the set.
    key('E');wait();CHECK(!m.batchMarks()&&m.pickedCount()==3);
    pick(1);wait();CHECK(m.index()==1&&m.pickedCount()==3);
    key('X');wait();CHECK(mark(1).flag==-1&&mark(0).flag==1&&mark(3).flag==1);
    clean();draw(L"multi-strip-current");
    click(Command::MarkScope,1);CHECK(m.batchMarks()&&m.commonMark().flag==-2);
    key('P');wait();CHECK(m.commonMark().flag==1);
    clean();draw(L"multi-strip-all");
    click(Command::MarkScope,0);CHECK(!m.batchMarks());
    right(1);click(Command::MarkScope,1);CHECK(ui.organizing()&&m.batchMarks());
    key(VK_ESCAPE);pick(2,true);CHECK(!m.batchMarks()&&m.pickedCount()==4);
    key('D',true,true);pick(3,false,true);CHECK(m.index()==1&&m.pickedCount()==3&&!m.batchMarks());
    key('5',false,true);wait();CHECK(mark(1).stars==5&&m.index()==2&&mark(2).stars==0);
    key('Z',true);wait();CHECK(mark(1).stars==4&&m.index()==1);
    key('G');wait();key('D',true,true);
    key('A',true);m.run({Command::FlagFilter,1});draw();
    CHECK(m.count()==3&&m.pickedCount()==3);
    key('X');wait();CHECK(!m.count()&&!m.pickedCount());
    key('Z',true);wait();CHECK(m.count()==3);
    m.run({Command::ResetFilter});wait();
    CHECK(m.count()==5&&mark(0).flag==1&&mark(1).flag==1&&mark(3).flag==1&&!mark(2).flag);
    CHECK(ui.key('A',true,false,false,true));draw();
    CHECK(m.pickedCount()==3&&m.picked(0)&&m.picked(1)&&m.picked(3));
    pick(0,true);pick(4,true);
    CHECK(ui.key('D',true,true,false,true));draw();
    CHECK(m.pickedCount()==2&&!m.picked(0)&&m.picked(1)&&m.picked(3));
    key('D',true,true);

    // Preview, cancel, conflict, stale selection, sidecars, undo and redo.
    pick(1);pick(3,true);wait();
    CHECK(m.pickedCount()==2);
    auto plan=m.previewMove(m.index(),true);
    CHECK(plan.photos.size()==2&&plan.files.size()==6);
    pick(3,true);pick(4,true);
    rejected([&]{m.commitMove(plan);});
    CHECK(fs::exists(raw)&&!fs::exists(plan.target()));
    pick(4,true);pick(3,true);
    key('N',true,true);CHECK(ui.organizing());ui.input(L"精选");draw();
    auto dest=gallery/L"精选";
    key(VK_RETURN);CHECK(!fs::exists(dest));key(VK_ESCAPE);CHECK(!ui.organizing());
    fs::create_directory(dest);
    right(3);box(Command::MoveExisting);
    CHECK(!ui.find({Command::MoveScope,0})&&!ui.find({Command::MoveScope,1}));
    click(Command::SelectionMove);ui.input(L"精选");draw();
    CHECK(ui.find({Command::MoveConfirm})&&!ui.find({Command::MoveConfirm})->enabled);
    fs::remove(dest);key('A',true);ui.input(L"精选");draw(L"multi-move");
    auto oldSecond=inspect(second);
    fs::last_write_time(second,fs::last_write_time(second)+2s);
    click(Command::MoveConfirm);click(Command::PanelClose);wait();
    for(auto& path:{raw,jpg,acr,sidecar(raw),second,sidecar(second)})
        CHECK(!fs::exists(path)&&fs::exists(dest/path.filename()));
    CHECK(fs::exists(first)&&fs::exists(sidecar(first))&&m.count()==5);
    CHECK(bytes(dest/acr.filename())=="mask-data");
    auto fresh=inspect(dest/second.filename());
    CHECK(m.pickedCount()==2&&fresh->cache!=oldSecond->cache);
    key('D',true,true);
    int moved=-1,original=-1;
    for(int i=0;i<m.count();++i){
        if(m.item(i)->photo->path==dest/raw.filename())moved=i;
        if(m.item(i)->photo->path==first)original=i;
    }
    CHECK(moved>=0&&original>=0);m.run({Command::StackSelect,m.index()==original?moved:original});
    rejected([&]{m.previewMove(m.index(),true);});
    key('Z',true);wait();
    CHECK(!fs::exists(dest)&&Input(raw).version()==version&&Input(jpg).version()==peer);
    CHECK(inspect(second)->cache==fresh->cache);
    key('Y',true);wait();CHECK(fs::exists(dest/raw.filename())&&!fs::exists(raw));
    key('Z',true);wait();CHECK(!fs::exists(dest));

    // A folded stack exposes exactly one selectable item. A move of that
    // item must leave the unselected members and their sidecars in place.
    key('D',true,true);pick(0);pick(1,true);key('G',true);wait();
    CHECK(m.count()==4&&m.stack(0)&&m.stack(0)->members.size()==2);
    key('A',true);CHECK(m.pickedCount()==4);
    key('6');wait();CHECK(m.marks.get(*inspect(second)).color==3);
    key('Z',true);wait();key('D',true,true);pick(0);
    auto cover=m.previewMove(0,true);CHECK(cover.photos.size()==1&&cover.photos.front().photo->path==first);
    auto existing=temp.path/L"归档"/L"精选";
    fs::create_directories(existing);std::ofstream(existing/L"原有.txt")<<"keep";
    fs::path choice;
    ui.pickMoveFolder=[&](const fs::path& start){CHECK(start==gallery||start==existing);return choice;};
    right(0);box(Command::MoveScope,0);box(Command::MoveScope,1);draw(L"collapsed-default");
    click(Command::MoveExisting);
    CHECK(ui.find({Command::MoveScope,1})&&fs::exists(first));
    choice=gallery;click(Command::MoveExisting);CHECK(!ui.find({Command::MoveConfirm})->enabled);
    choice=existing;click(Command::MoveExisting);draw(L"existing-group");
    CHECK(ui.targetPath()==existing.native()&&!ui.find({Command::PanelEdit}));
    ui.input(L"不会更名");key(VK_RETURN);CHECK(fs::exists(first)&&ui.targetPath()==existing.native());
    click(Command::MoveConfirm);click(Command::PanelClose);wait();
    CHECK(!fs::exists(first)&&!fs::exists(second)&&fs::exists(existing/first.filename()));
    CHECK(fs::exists(existing/sidecar(second).filename())&&bytes(existing/L"原有.txt")=="keep");
    key('Z',true);wait();CHECK(fs::exists(first)&&fs::exists(second)&&bytes(existing/L"原有.txt")=="keep");
    key('Y',true);wait();CHECK(fs::exists(existing/second.filename()));
    key('Z',true);wait();CHECK(fs::exists(first)&&fs::exists(second)&&m.stack(0));
    right(0);click(Command::MoveScope,0);click(Command::MoveExisting);
    click(Command::MoveConfirm);click(Command::PanelClose);wait();
    CHECK(!fs::exists(first)&&fs::exists(second)&&fs::exists(existing/first.filename())&&fs::exists(sidecar(second)));
    key('Z',true);wait();CHECK(fs::exists(first)&&m.stack(0));
    right(0);key('N',true,true);key(VK_TAB);
    CHECK(ui.targetPath()==m.previewMove(0,false).target().native());key(VK_ESCAPE);
    right(0);click(Command::MoveScope,0);key('N',true,true);
    ui.input(L"仅封面");draw(L"one-merged");
    click(Command::MoveConfirm);click(Command::PanelClose);wait();
    CHECK(!fs::exists(first)&&fs::exists(second)&&fs::exists(sidecar(second))&&!m.stacks.count());
    key('Z',true);wait();CHECK(fs::exists(first)&&m.stack(0)&&m.stack(0)->members.size()==2);
    key('G',true,true);wait();CHECK(!m.stacks.count()&&m.count()==5);

    // Splitting a four-shot manual group in half produces two independent
    // stacks, even after a refresh. Undo reunites all four original members.
    pick(0);pick(3,false,true);key('G',true);wait();
    CHECK(m.stacks.count()==1&&m.count()==2);
    key('S');wait();CHECK(m.count()==5);
    pick(2);pick(3,true);
    auto half=m.previewMove(2,true);half.folder=L"两张";m.commitMove(half);wait();
    CHECK(m.stacks.count()==2&&m.count()==5&&m.stack(0)->key!=m.stack(2)->key);
    key('S');wait();CHECK(m.count()==4);
    CHECK(m.stack(0)&&m.stack(2)&&m.stack(0)->badgeOrder!=m.stack(2)->badgeOrder);
    clean();draw(L"adjacent-groups");
    m.run({Command::StackCollapse});wait();clean();CHECK(m.count()==3);
    CHECK(m.stack(0)&&m.stack(1)&&m.stack(0)->badgeOrder!=m.stack(1)->badgeOrder);
    click(Command::GridDetails);draw(L"adjacent-folded");
    key(VK_F6);wait();clean();CHECK(ui.layout.film.valid());
    draw(L"adjacent-grid-and-film");key(VK_F6);
    auto firstBadge=m.stack(0)->badgeOrder,secondBadge=m.stack(1)->badgeOrder;
    click(Command::Sort);CHECK(m.stack(2)->badgeOrder==firstBadge&&m.stack(1)->badgeOrder==secondBadge);
    click(Command::Sort);click(Command::GridDetails);click(Command::StackToggle,0);
    key(VK_F5);wait();CHECK(m.stacks.count()==2&&m.count()==4);
    key('Z',true);wait();CHECK(m.stacks.count()==1&&m.count()==5&&!fs::exists(half.target()));
    key('G',true,true);wait();CHECK(!m.stacks.count());

    pick(0);pick(1,true);
    right(1);click(Command::MoveExisting);click(Command::MoveConfirm);click(Command::PanelClose);wait();
    CHECK(!fs::exists(first)&&!fs::exists(second)&&fs::exists(existing/first.filename())&&fs::exists(existing/second.filename()));
    key('Z',true);wait();CHECK(fs::exists(first)&&fs::exists(second)&&m.pickedCount()==2);
    for(auto size:{std::array{800,600,96},std::array{1920,1080,144},std::array{3840,2160,192}}){
        gpu.resize(size[0],size[1],float(size[2]));clean();
        auto name=std::to_wstring(size[0]);
        draw(L"grid-"+name);right(1);box(Command::SelectionMove);draw(L"menu-"+name);
        click(Command::SelectionMove);box(Command::MoveSuggested);key(VK_TAB);box(Command::MoveConfirm);key(VK_ESCAPE);
        key(VK_F1);draw(L"help-"+name);key(VK_ESCAPE);
    }
    // An externally updated field invalidates the whole undo. Unrelated
    // fields (including custom labels) survive a valid batch undo.
    CHECK(m.pickedCount()==2&&m.index()==0);
    auto external=[&](const fs::path& file,int i,const Metadata& data,unsigned fields){
        auto packet=patchMetadata(bytes(file),data,fields);
        std::ofstream(file,std::ios::binary)<<packet;
        auto p=m.item(i)->photo;
        m.xmp.submit(p,m.metadata(*p),SyncOp::Watch);m.xmp.flush(true);draw();
    };
    key('5');wait();CHECK(mark(0).stars==5&&mark(1).stars==5);
    Metadata outside;outside.label="Client select";
    external(sidecar(first),0,outside,Label);
    key('Z',true);wait();
    CHECK(mark(0).stars==4&&mark(1).stars==4&&readMetadata(bytes(sidecar(first))).label==outside.label);
    key('6');wait();CHECK(mark(0).color==1&&mark(1).color==1);
    key('Z',true);wait();CHECK(readMetadata(bytes(sidecar(first))).label==outside.label&&mark(1).color==3);
    key('5');wait();outside.rating=2;
    external(sidecar(second),1,outside,Rating);
    key('Z',true);wait();CHECK(mark(0).stars==5&&mark(1).stars==2&&!m.canRedo());

    // An independent JPEG can move. A matching RAW may never be silently
    // pulled along when the user has selected only a JPEG in JPEG mode.
    m.open({gallery,Source::Jpeg,{},false,false});wait();
    CHECK(m.count()==2&&!m.raw());
    int paired=m.item(0)->photo->path==jpg?0:1;
    m.select(paired);rejected([&]{m.previewMove(paired,true);});
    m.select(1-paired);
    auto solo=m.previewMove(m.index(),true);CHECK(solo.files.size()==1);
    solo.folder=L"单独 JPEG";m.commitMove(solo);wait();
    CHECK(fs::exists(solo.target()/L"旁观.jpeg")&&fs::exists(raw)&&fs::exists(jpg));
    key('Z',true);wait();CHECK(fs::exists(gallery/L"旁观.jpeg")&&!fs::exists(solo.target()));

    // Only the grandchild contains photos. The option must also work from the empty view.
    auto parent=temp.path/L"旅行",leaf=parent/L"第一天"/L"清晨";
    fs::create_directories(leaf);fs::copy_file(first,leaf/first.filename());
    m.open({parent,Source::Folder,{},false,false});wait();
    CHECK(m.count()==0&&!m.browse.includeSubfolders);
    click(Command::FolderMenu);draw(L"subfolders-empty");click(Command::Subfolders);wait();
    CHECK(m.browse.includeSubfolders&&m.count()==1&&m.primary()->path==leaf/first.filename());
    key('G');wait();clean();click(Command::FolderMenu);draw(L"subfolders-on");
    key(VK_HOME);key(VK_SPACE);wait();CHECK(!m.browse.includeSubfolders&&!m.total());
    fs::copy_file(second,parent/second.filename());
    key(VK_F5);wait();CHECK(m.total()==1&&m.primary()->path==parent/second.filename());
    // A cancelled refresh keeps the previous list. Its switch must still
    // describe that list even if the worker has already queued results.
    m.run({Command::Subfolders});m.run({Command::Stop});wait();
    CHECK(m.interrupted&&!m.browse.includeSubfolders&&m.total()==1);
    click(Command::FolderMenu);click(Command::Subfolders);wait();
    CHECK(m.total()==2&&m.primary()->path==parent/second.filename());
    m.run({Command::Subfolders});m.run({Command::Stop});wait();
    CHECK(m.interrupted&&m.browse.includeSubfolders&&m.total()==2);
    m.browse.location=parent/L"已离线";
    m.run({Command::Subfolders});wait();
    CHECK(!m.warning.empty()&&m.browse.includeSubfolders&&m.total()==2);
    m.browse.location=parent;
    key(VK_F5);wait();CHECK(m.total()==2&&m.browse.includeSubfolders);
    auto inside=m.previewMove(m.index(),true);inside.folder=L"保留";m.commitMove(inside);wait();
    key(VK_F5);wait();CHECK(m.total()==2&&m.browse.linked.size()==1);
    click(Command::FolderMenu);click(Command::Subfolders);wait();
    CHECK(m.total()==1&&m.primary()->path==inside.target()/second.filename());
    key('Z',true);wait();CHECK(m.total()==1&&m.browse.linked.empty()&&fs::exists(parent/second.filename()));
    click(Command::FolderMenu);click(Command::Subfolders);wait();CHECK(m.total()==2);
    m.select(m.item(0)->photo->path==leaf/first.filename()?0:1);
    auto nested=m.previewMove(m.index(),true);nested.folder=L"精选";m.commitMove(nested);wait();
    CHECK(m.browse.linked.size()==1&&m.browse.linked.front()==nested.target()/first.filename());
    auto again=m.previewMove(m.index(),true);again.folder=L"二选";m.commitMove(again);wait();
    key('Z',true);wait();CHECK(m.browse.linked.size()==1&&m.browse.linked.front()==nested.target()/first.filename());
    // Another window can be moving photos between two consecutive undos.
    // Refuse the conflicting move without consuming the remaining undo.
    {
        std::promise<bool> ready;
        auto acquired=ready.get_future();
        std::jthread owner([&](std::stop_token stop){
            Handle gate(CreateMutexW(nullptr,FALSE,L"Local\\AlphaRawViewer.PhotoMove"));
            DWORD result=WaitForSingleObject(gate.get(),2000);
            bool locked=result==WAIT_OBJECT_0 || result==WAIT_ABANDONED;
            ready.set_value(locked);
            if(!locked)return;
            while(!stop.stop_requested())std::this_thread::sleep_for(1ms);
            ReleaseMutex(gate.get());
        });
        CHECK(acquired.get());
        key('Z',true);
        CHECK(m.toast.find(L"另一个窗口")!=std::wstring::npos && m.canUndo());
        CHECK(m.browse.linked.size()==1 && fs::exists(nested.target()/first.filename()));
        CHECK(!fs::exists(leaf/first.filename()));
    }
    key('Z',true);wait();CHECK(m.browse.linked.empty()&&fs::exists(leaf/first.filename()));
    click(Command::FolderMenu);click(Command::Subfolders);wait();
    CHECK(m.total()==1&&m.primary()->path==parent/second.filename());
    click(Command::FolderMenu);click(Command::Subfolders);wait();CHECK(m.total()==2);
    m.open({gallery,Source::Folder,{},false,false});wait();CHECK(!m.browse.includeSubfolders&&m.total()==5);
}
}
int wmain(int argc,wchar_t** argv)try{
    CHECK(argc>1);
    verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    fs::path out=argc>2?argv[2]:L"";
    if(!out.empty())fs::create_directories(out);
    exercise(argv[1],out);
    CoUninitialize();
    std::cout<<passes<<" selection checks passed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
