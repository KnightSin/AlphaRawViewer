#include "fixtures.hpp"
#include "capture.hpp"

using namespace test;
static void exercise(const fs::path& src,const fs::path& output) {
    Temp temp;
    auto data=temp.path/L"data",gallery=temp.path/L"影集";
    makeGallery(src,gallery);
    if(!output.empty())fs::create_directories(output);
    Graphics gpu(nullptr,1366,768,96);
    std::cout<<"GPU: "<<utf8(gpu.deviceName())<<" "<<utf8(gpu.diagnostics())<<"\n";
    Workspace model(data);
    model.state.classic=false; // Regression coverage for the selectable Alpha 2.1 key layout.
    PhotoView ui(model);
    auto& s=model.state;
    auto draw=[&](std::wstring_view name=L""){
        model.tick();ui.render(gpu,true);
        if(!output.empty() && !name.empty()) {
            auto path=output/(std::wstring(name)+L".png");
            capture(*gpu.readback(),path);
            std::cout<<utf8(name)<<"\n"<<std::flush;
        }
    };
    auto wait=[&](auto check,int ms=3500){
        bool ok=until([&]{model.tick();return check();},ms);
        if(!ok)std::cerr<<utf8(std::format(L"timeout: {} {} {} {}",model.modeLabel(),model.warning,model.issue,model.toast))<<"\n";
        CHECK(ok);
    };
    auto settle=[&] {
        draw();
        wait([&]{return !model.scanning && model.frame && model.settled() && model.images.queued()==0;},14000);
        draw();
    };
    auto press=[&](int key,bool ctrl=false,bool shift=false){CHECK(ui.key(key,ctrl,shift));model.tick();};
    auto click=[&](Command cmd,int arg=0,bool dbl=false){
        auto hit=ui.find({cmd,arg});
        CHECK(hit && hit->enabled);
        auto x=hit->box.cx(),y=hit->box.cy();
        auto actual=ui.at(x,y);
        CHECK(actual && actual->action==hit->action);
        ui.press(x,y,dbl);ui.release(x,y);model.tick();
    };
    auto toolbar=[&](){
        auto main=ui.find({Command::Menu}),folders=ui.find({Command::FolderMenu});
        CHECK(main && main->tip==L"主菜单   F10" && folders && folders->box.w>=82);
        CHECK(main->box.x+main->box.w<folders->box.x);
        auto camera=ui.find({Command::Embedded}),raw=ui.find({Command::Develop});
        CHECK(camera && raw && camera->enabled==raw->enabled);
        CHECK(camera->enabled==(model.raw()&&!model.pairedView()));
        CHECK(camera->box.w==raw->box.w && camera->box.w>=62 && camera->box.h==22);
        CHECK(camera->box.y==raw->box.y && raw->box.x==camera->box.x+camera->box.w+1);
        std::vector<Box> buttons;
        for(auto& hit:ui.hits()) {
            auto b=hit.box;
            if(!b.valid()||b.y>=ui.layout.bar.h)continue;
            CHECK(b.x>=0 && b.x+b.w<=ui.layout.bar.w+.01f && b.y>=0 && b.y+b.h<=ui.layout.bar.h);
            for(auto other:buttons)CHECK(b.x>=other.x+other.w || b.x+b.w<=other.x ||
                                        b.y>=other.y+other.h || b.y+b.h<=other.y);
            for(auto x:{b.x+.5f,b.cx(),b.x+b.w-.5f}){
                auto actual=ui.at(x,b.cy());CHECK(actual && actual->action==hit.action);
            }
            buttons.push_back(b);
        }
    };
    auto hover=[&](Command cmd,std::wstring_view detail,std::wstring_view shot){
        toolbar();
        auto target=ui.find({cmd});
        CHECK(target && target->tip.find(detail)!=std::wstring::npos);
        if(output.empty())return;
        ui.pointer(-1,-1,false);
        auto b=target->box;
        ui.pointer(b.cx(),b.cy(),false);
        std::this_thread::sleep_for(570ms);
        ui.tick();
        // The two preview tooltips stay anchored as the pointer moves.
        if(cmd==Command::Develop||cmd==Command::Embedded)CHECK(!ui.pointer(b.cx()+2,b.cy()-1,false));
        draw();
        auto screen=gpu.readback();
        Frame top;top.w=screen->w;top.h=int((ui.layout.bar.h+ui.layout.tools.h+96)*gpu.scale());
        CHECK(top.h<=screen->h);
        top.pixels.assign(screen->pixels.begin(),screen->pixels.begin()+4*top.w*top.h);
        capture(top,output/(std::wstring(shot)+L".png"));
        CHECK(ui.pointer(-1,-1,false));
    };
    draw(L"native-empty-1366");
    hover(Command::Help,L"F1   ·   v",L"version-tip");
    Action external;
    ui.external=[&](Action a){external=a;};
    click(Command::Menu);draw(L"main-empty");
    CHECK(ui.menuOpen()&&external.id==Command::None&&!ui.find({Command::SelectionMove})->enabled);
    press(VK_DOWN);press(VK_RETURN);draw();CHECK(!ui.menuOpen()&&external.id==Command::OpenFolder);
    press(VK_F10);draw();click(Command::MenuTab,1);draw();
    CHECK(!ui.find({Command::Grid})->enabled&&!ui.find({Command::Jump})->enabled);
    press(VK_RIGHT);draw();CHECK(ui.find({Command::KeyLayout})&&ui.find({Command::MoveRecover}));
    CHECK(ui.find({Command::CheckUpdate})->enabled&&ui.find({Command::AutoUpdate})->enabled);
    click(Command::CheckUpdate);CHECK(!ui.menuOpen()&&external.id==Command::CheckUpdate);
    press(VK_F10);draw();click(Command::MenuTab,2);draw();
    click(Command::AutoUpdate);draw();CHECK(!ui.menuOpen()&&external.id==Command::AutoUpdate);
    external={};click(Command::FolderMenu);draw(L"folders-empty");
    CHECK(ui.find({Command::Subfolders})&&!ui.find({Command::Subfolders})->enabled);
    CHECK(!ui.find({Command::Recent}) && external.id==Command::None);
    press(VK_DOWN);press(VK_RETURN);CHECK(external.id==Command::OpenFolder);
    ui.external={};draw();
    hover(Command::Embedded,L"打开 RAW",L"preview-empty");
    CHECK(ui.find({Command::OpenFolder}));CHECK(ui.find({Command::Library}));
    model.open({gallery/L"DSC02418.ARW"});
    CHECK(model.currentFolder()==gallery);
    wait([&]{return !model.scanning && model.frame;});
    CHECK(model.recentFolders().size()==1 && model.recentFolders()[0].path==gallery);
    CHECK(model.count()==5 && model.index()==3 && model.hasPair());
    CHECK(!model.markable());
    press('5');CHECK(model.mark()==Mark{});
    model.toast.clear();settle();
    CHECK(model.frame->w==7008 && model.focus());
    press(VK_F10);draw(L"main-file");
    CHECK(ui.find({Command::SelectionMove})->enabled);
    click(Command::MenuTab,1);draw(L"main-view");CHECK(ui.find({Command::Jump})->enabled);
    click(Command::MenuTab,2);draw(L"main-tools");click(Command::KeyLayout);
    CHECK(!ui.menuOpen()&&s.classic);
    model.toast.clear();press(VK_F10);draw();click(Command::MenuTab,2);draw(L"main-tools-checked");
    click(Command::KeyLayout);CHECK(!ui.menuOpen()&&!s.classic);
    model.toast.clear();press(VK_F10);draw();click(Command::MenuTab,2);draw();click(Command::StackSettings);draw();
    CHECK(!ui.menuOpen()&&ui.organizing()&&ui.find({Command::StackReset})->enabled);
    press(VK_ESCAPE);draw();CHECK(!ui.organizing());
    press(VK_F10);draw();auto mainIndex=model.index();
    ui.press(10,ui.layout.canvas.cy());ui.release(10,ui.layout.canvas.cy());draw();
    CHECK(!ui.menuOpen()&&model.index()==mainIndex&&!ui.dragging());
    CHECK(s.hand && s.selection.ratio(model.imageSize())==Aspect{3,2});
    CHECK(ui.histogram() && ui.histogram()->count==7008ULL*4672);
    CHECK(model.markable());
    press('4');press('8');press('P');
    CHECK(model.mark()==Mark{4,3,1});
    draw(L"native-arw-1366");
    CHECK(model.modeLabel()==L"机内预览 · 全尺寸");
    hover(Command::Embedded,L"相机 JPEG",L"preview-camera");
    press('J');draw();
    auto l=ui.layout;
    CHECK(s.zoom==1 && l.image.w==7008 && l.image.h==4672);
    auto point=*model.focus();
    CHECK(std::abs(l.image.x+l.image.w*point.cx()-l.canvas.cx())<1);
    CHECK(std::abs(l.image.y+l.image.h*point.cy()-l.canvas.cy())<1);
    draw(L"native-detail-1366");
    click(Command::Jump);CHECK(!s.focusReturn&&s.zoom==0);draw();
    model.zoomAt(1.5f,.39f,.68f);s.focus=false;
    click(Command::Jump);CHECK(s.focusReturn&&s.zoom==1&&s.focus);
    press('J');CHECK(!s.focusReturn&&!s.focus&&s.zoom==1.5f&&s.cx==.39f&&s.cy==.68f);
    s.focus=true;s.fit();press('J');
    CHECK(s.keepZoom);auto lockedX=s.cx,lockedY=s.cy;
    press(VK_LEFT);CHECK(s.zoom==1 && s.cx==lockedX && s.cy==lockedY);
    press(VK_RIGHT);CHECK(s.zoom==1 && s.cx==lockedX && s.cy==lockedY);
    model.toast.clear();settle();
    press('Z');CHECK(s.zoom==0);draw();
    press('Q');draw(); // Temporary regions remain undoable under the mark lock.
    CHECK(!ui.find({Command::HistScope,1})->enabled&&!ui.find({Command::ExitArea}));
    press('Q');CHECK(s.hand);press('Q');draw();
    auto box=ui.layout.image;
    ui.press(box.x+box.w*.14f,box.y+box.h*.13f);
    ui.pointer(box.x+box.w*.48f,box.y+box.h*.6f,true);
    draw();
    ui.release(box.x+box.w*.48f,box.y+box.h*.6f);
    CHECK(s.roi.valid());
    CHECK(std::abs(s.roi.w/s.roi.h*model.imageSize().value()-1.5)<.00001);
    draw();
    CHECK(s.selection.localHistogram && ui.histogram()->count<7008ULL*4672);
    click(Command::HistScope,0);draw();
    CHECK(!s.selection.localHistogram && ui.histogram()->count==7008ULL*4672);
    click(Command::HistScope,1);
    draw(L"native-roi-1366");
    auto area=toPixels(s.roi,model.frame->w,model.frame->h);
    CHECK(ui.histogram() && ui.histogram()->count==uint64_t(area.width())*area.height());
    ui.right(box.cx(),box.cy());CHECK(!s.roi.valid());
    press('L');press('X');press('0');press('Z',true);CHECK(model.mark()==Mark{4,3,1});
    gpu.resize(1024,660,96);
    draw(L"native-locked-1024");
    CHECK(ui.scrollMax()>0);
    CHECK(s.roi.valid()); // The mark lock permits canceling a region clear.
    press('Z',true);CHECK(!s.roi.valid());
    press('Z',true);CHECK(model.index()==2 && s.locked);
    press('Z',true);CHECK(model.index()==3 && s.locked);
    press('Z',true);CHECK(model.mark()==Mark{4,3,1} && !model.canUndo());
    press('L');press('Z',true);CHECK(model.mark()==Mark{4,3,0});
    press('Y',true);CHECK(model.mark()==Mark{4,3,1});
    click(Command::HistScope,0);
    if(s.zoom)press('Z');
    model.toast.clear();
    press(VK_SPACE);settle();CHECK(model.pairedView() && model.frame->w==1616);
    draw(L"native-jpeg-1024");
    hover(Command::Develop,L"同拍 JPEG",L"preview-pair");
    CHECK(!ui.find({Command::Develop})->enabled && !ui.find({Command::Look,4})->enabled);
    bool fallback=false;
    auto meta=model.displayMeta(fallback);
    CHECK(fallback && meta.iso==100 && meta.aperture>0 && !meta.lens.empty());
    CHECK(ui.find({Command::Preset,4})->box.y>ui.find({Command::Preset,2})->box.y);
    ui.wheel(ui.layout.sidebar.cx(),ui.layout.sidebar.cy(),-4,false);
    draw(L"native-scroll-1024");
    ui.wheel(ui.layout.sidebar.cx(),ui.layout.sidebar.cy(),4,false);
    press(VK_SPACE);settle();CHECK(!model.pairedView()&&model.frame->w==7008);
    press(VK_RIGHT);press('X');CHECK(model.mark()==Mark{});
    draw();press('X');press('2');press('6');CHECK(model.mark()==Mark{2,1,-1});
    press(VK_HOME);draw();press('5');press('9');press('P');
    press(VK_RIGHT);draw();press('8');press('3');
    press(VK_RIGHT);draw();press('7');press('4');
    press(VK_RIGHT);settle();CHECK(model.index()==3);
    press('G');gpu.resize(1920,1080,96);model.toast.clear();settle();
    draw(L"native-grid-1920");
    CHECK(!ui.find({Command::Focus})&&!ui.find({Command::Fit})->enabled);
    click(Command::GridDetails);CHECK(s.gridStyle==2);draw();
    for(int i=0;i<3;++i){ui.action({Command::GridSmaller});draw();}
    gpu.resize(800,600,96);draw(L"grid-compact-details");toolbar();
    CHECK(ui.layout.narrowDetails&&ui.find({Command::Select,4}));
    click(Command::GridDetails);CHECK(s.gridStyle==1);
    for(int i=0;i<3;++i)ui.action({Command::GridLarger});
    gpu.resize(1920,1080,96);draw();
    CHECK(s.grid && ui.find({Command::Select,4}));
    click(Command::Select,3,true);CHECK(!s.grid);
    draw();click(Command::StarsFilter,4);CHECK(model.count()==3);
    draw();click(Command::FlagFilter,1);CHECK(model.count()==2);
    draw();click(Command::PairFilter);CHECK(model.count()==1);
    draw();click(Command::ResetFilter);CHECK(model.count()==5);
    press('F',true);ui.input(L"DSC02418");CHECK(model.count()==1);
    draw(L"native-search-1920");
    press('A',true);ui.input(L"不存在");CHECK(model.count()==0);
    draw();press(VK_ESCAPE);press(VK_ESCAPE);CHECK(model.count()==5);
    ui.action({Command::Select,3});settle();
    auto cubePath=cubeFile(temp.path);
    auto missing=temp.path/L"未找到.cube";
    model.loadCube(missing);model.loadCube(cubePath);
    wait([&]{return s.custom!=nullptr;});
    CHECK(s.customName==cubePath.filename().native() && model.toast.empty());
    click(Command::Preset,3);draw(L"native-cube-1920");
    CHECK(model.applied() && s.preset==3 && !s.customName.empty());
    auto compare=ui.find({Command::Compare})->box;
    ui.press(compare.cx(),compare.cy());CHECK(s.compare&&!model.applied());
    ui.release(10,30);CHECK(!s.compare&&model.applied());
    ui.pointer(-1,-1,false);draw();click(Command::ResetGrade);CHECK(!s.hasGrade());
    model.loadCube(cubePath);
    ui.action({Command::ClearCube});
    model.loadCube(missing);
    wait([&]{return model.toast.starts_with(L"LUT 载入失败");});
    CHECK(!s.custom && !s.hasGrade());model.toast.clear();
    model.loadCube(cubePath);
    ui.action({Command::Preset,2});
    wait([&]{return s.custom!=nullptr;});
    CHECK(s.preset==2 && s.customName==cubePath.filename().native());
    CHECK(s.grade->values[100].color.r==makeGrade(0,2,s.custom)->values[100].color.r);
    ui.action({Command::ResetGrade});
    draw();click(Command::Look,6);CHECK(model.developing());
    settle();CHECK(model.frame->quality==Quality::Develop && model.applied());
    gpu.resize(3840,2160,144);draw(L"native-raw-4k150");
    CHECK(ui.layout.all.w==2560 && ui.layout.sidebar.w==320);
    press('J');draw();CHECK(std::abs(ui.layout.image.w*1.5f-model.frame->w)<.1);
    press('Z');press('D');settle();CHECK(model.frame->quality==Quality::Full);
    gpu.resize(1366,768,96);draw();
    auto original=model.primary();
    auto saved=model.mark();
    click(Command::Preset,4);draw();
    CHECK(!model.developing() && s.preset==4 && model.applied());
    click(Command::Develop);settle();
    CHECK(model.developing() && model.frame->quality==Quality::Develop);
    CHECK(model.modeLabel().starts_with(L"RAW预览") && s.preset==4 && model.applied());
    CHECK(model.historyHint(false).find(L"机内预览")!=std::wstring::npos);
    hover(Command::Develop,L"传感器数据",L"preview-raw");
    draw(L"preview-raw-full");
    press('Z',true);CHECK(!model.developing() && model.toast.find(L"机内预览")!=std::wstring::npos);
    press('Z',true,true);CHECK(model.developing() && model.toast.find(L"RAW预览")!=std::wstring::npos);
    draw();click(Command::Embedded);settle();
    CHECK(!model.developing() && model.modeLabel().starts_with(L"机内预览") && s.preset==4);
    press('D');settle();CHECK(model.developing() && s.preset==4);
    click(Command::Look,6);settle();
    CHECK(model.developing() && s.look==6);
    hover(Command::Embedded,L"相机 JPEG",L"preview-from-look");
    press('D');settle();CHECK(!model.developing() && !s.look && s.preset==4 && model.applied());
    CHECK(model.primary()==original && model.mark()==saved);
    click(Command::ResetGrade);draw();
    std::cout<<"PASS preview buttons, D, undo/redo, preset retained, look cleared, same ARW and marks\n";
    gpu.resize(1366,768,96);press(VK_F1);draw(L"native-help-1366");press(VK_ESCAPE);
    press('I');press('B');draw();
    CHECK(!ui.layout.film.valid()&&!ui.layout.sidebar.valid());
    press('I');press('B');draw();
    for(auto [w,h,dpi]:std::array{std::tuple{800,580,96},std::tuple{894,580,96},std::tuple{895,580,96},
            std::tuple{900,580,96},std::tuple{954,580,96},std::tuple{955,580,96},std::tuple{1024,660,96},
            std::tuple{1079,720,96},std::tuple{1080,720,96},std::tuple{1199,740,96},std::tuple{1200,740,96},
            std::tuple{1359,768,96},std::tuple{1360,768,96},std::tuple{1366,768,96},
            std::tuple{1920,1080,96},std::tuple{1125,725,120},std::tuple{1920,1080,120},
            std::tuple{1920,1080,144},std::tuple{3840,2160,144},std::tuple{2048,1320,192}}) {
        gpu.resize(w,h,float(dpi));draw();
        toolbar();
        std::cout<<"PASS "<<w<<"x"<<h<<" @ "<<dpi<<" dpi, preview button width "
                 <<ui.find({Command::Embedded})->box.w<<" DIP, toolbar hit regions disjoint and reachable\n";
        if(w==800)hover(Command::Develop,L"传感器",L"preview-stacked");
        if(w==900)hover(Command::Develop,L"传感器",L"preview-900");
        if(w==1024)hover(Command::Embedded,L"相机 JPEG",L"preview-1024");
        if(w==1125)hover(Command::Embedded,L"相机 JPEG",L"preview-125");
        if(w==1920 && dpi==144)hover(Command::Develop,L"传感器",L"preview-150");
        if(dpi==192)hover(Command::Embedded,L"相机 JPEG",L"preview-200");
        CHECK(ui.layout.canvas.h>=360);
        for(auto& hit:ui.hits())if(hit.enabled && hit.box.valid()){
            auto& b=hit.box;
            CHECK(b.x>=0 && b.y>=0 && b.x+b.w<=ui.layout.all.w+.4f && b.y+b.h<=ui.layout.all.h+.4f);
            if(b.y<ui.layout.bar.h)CHECK(ui.at(b.cx(),b.cy())->action==hit.action);
        }
    }
    model.open({gallery/L"旁观.jpeg"});
    wait([&]{return !model.scanning && model.frame;});
    draw();CHECK(!model.raw()&&!model.markable()&&model.count()==2);
    CHECK(ui.find({Command::FolderMenu})->tip==gallery.native());
    CHECK(model.recentFolders().size()==1 && model.recentFolders()[0].source==Source::Jpeg);
    hover(Command::Embedded,L"独立 JPEG",L"preview-jpeg");
    ui.right(ui.layout.image.cx(),ui.layout.image.cy());draw(L"single-jpeg-menu");
    CHECK(ui.organizing()&&ui.find({Command::SelectionMove})&&ui.find({Command::MoveExisting})&&!ui.find({Command::MoveScope,0}));
    press(VK_ESCAPE);draw();
    press('G');draw();click(Command::GridDetails);draw(L"grid-jpeg-details");
    CHECK(s.gridStyle==2);
    for(int i=0;i<model.count();++i){
        auto& ex=model.item(i)->photo->meta;
        auto cell=ui.find({Command::Select,i});
        CHECK(cell&&cell->tip.find(ex.when.empty()?L"无拍摄时间":ex.when.substr(0,19))!=std::wstring::npos);
    }
    click(Command::GridDetails);press('E');draw();
    model.open({{},Source::Library,{gallery},false,false});
    wait([&]{return !model.scanning && model.frame;});draw();
    CHECK(model.source==Source::Library && model.count()==5 && model.raw());
    click(Command::FolderMenu);draw();
    CHECK(model.browse.recursive()&&!ui.find({Command::Subfolders})->enabled);
    press(VK_ESCAPE);draw();
    CHECK(model.currentFolder().empty() && model.recentFolders().size()==1);
    s.classic=true;
    for(int w:{640,999,1000,1024,1059,1060,1209,1210,1339,1340,1449,1450,1520}){
        gpu.resize(w,768,96);draw();toolbar();
    }
    auto other=temp.path/L"第二天"/L"影集",longName=temp.path/L"春季花展 · 仙人掌温室与多肉植物微距摄影";
    auto openFolder=[&](const fs::path& dir){
        fs::create_directories(dir);
        fs::copy_file(gallery/L"旁观.jpeg",dir/L"test.jpg");
        model.open({dir,Source::Folder,{},false,false});
        wait([&]{return !model.scanning && model.frame;});
    };
    openFolder(longName);settle();
    CHECK(model.thumb(model.index()));
    draw(L"folders-long");
    CHECK(ui.find({Command::FolderMenu})->tip==longName.native());
    openFolder(other);settle();
    click(Command::FolderMenu);draw(L"folders-recent");
    CHECK(ui.find({Command::Recent,0})->tip==other.native());
    CHECK(ui.find({Command::Recent,2})->tip==gallery.native());
    CHECK(!ui.find({Command::Recent,3}));
    click(Command::Recent,2);
    wait([&]{return !model.scanning && model.frame;});draw();
    CHECK(model.currentFolder()==gallery && model.source==Source::Jpeg && model.count()==2);
    CHECK(model.recentFolders().size()==3 && model.recentFolders().front().path==gallery);
    press('G');press('A',true);draw();
    auto active=model.primary();CHECK(model.pickedCount()==2);
    click(Command::FolderMenu);draw();click(Command::Recent,0);draw();
    CHECK(!model.scanning && model.pickedCount()==2 && model.primary()==active);
    click(Command::FolderMenu);draw();press(VK_ESCAPE);draw();
    CHECK(!ui.find({Command::Recent}) && model.pickedCount()==2);
    click(Command::FolderMenu);draw();
    ui.press(680,240);ui.release(680,240);draw();
    CHECK(!ui.find({Command::Recent}) && model.pickedCount()==2);
    fs::rename(longName,temp.path/L"已改名");
    click(Command::FolderMenu);draw();click(Command::Recent,2);draw();
    CHECK(!model.scanning && model.pickedCount()==2 && model.primary()==active && !model.toast.empty());
    click(Command::FolderMenu);draw();press(VK_DOWN);press(VK_RETURN);
    wait([&]{return !model.scanning && model.frame;});
    CHECK(s.grid && model.currentFolder()==other && model.recentFolders().front().path==other);
    for(int i=0;i<8;++i)openFolder(temp.path/std::format(L"照片 {:02}",i));
    CHECK(model.recentFolders().size()==10 && model.recentFolders().back().path==gallery);
    gpu.resize(1600,1160,192);draw();click(Command::FolderMenu);draw(L"folders-200");
    auto subfolders=ui.find({Command::Subfolders});CHECK(subfolders&&subfolders->enabled);
    CHECK(subfolders->box.y+subfolders->box.h<=ui.find({Command::Recent,0})->box.y);
    CHECK(ui.find({Command::Recent,9})->box.cy()<ui.layout.all.h);
    if(!output.empty()){
        auto b=ui.find({Command::Recent,8})->box;
        ui.pointer(b.cx(),b.cy(),false);
        std::this_thread::sleep_for(570ms);
        ui.tick();draw(L"folders-path");
    }
    press(VK_ESCAPE);
    // A 1080p monitor at 200% can leave only 500 logical pixels after the taskbar.
    gpu.resize(1920,1000,192);draw();click(Command::FolderMenu);draw(L"folders-200-short");
    auto last=ui.find({Command::Recent,9});CHECK(last&&last->enabled);
    bool footer=false;
    for(auto& hit:ui.hits())if(hit.action.id==Command::OpenFolder&&hit.box.y>last->box.y){
        CHECK(hit.box.y>=last->box.y+last->box.h&&hit.box.y+hit.box.h<=500);
        auto at=ui.at(hit.box.cx(),hit.box.cy());
        CHECK(at&&at->action==hit.action&&at->enabled);footer=true;
    }
    CHECK(footer);press(VK_ESCAPE);
    CHECK(model.marks.flush());
    model.shutdown();
    Workspace reopened(data);
    CHECK(reopened.recentFolders().size()==10 && reopened.recentFolders().front().path==temp.path/L"照片 07");
    CHECK(reopened.recentFolders().back().path==gallery && reopened.recentFolders().back().source==Source::Jpeg);
    auto oldData=temp.path/L"previous";
    {MarkStore store(oldData);store.setting("recent",gallery.native());}
    Workspace migrated(oldData);
    CHECK(migrated.recentFolders().size()==1 && migrated.recentFolders()[0].path==gallery);
}
int wmain(int argc,wchar_t**argv)try {
    if(argc<2)throw Problem("Usage: c2_ui_tests SAMPLES [CAPTURES]");
    verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    exercise(argv[1],argc>2?argv[2]:fs::path{});
    CoUninitialize();
    std::cout<<"UI checks passed: "<<passes<<"\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
