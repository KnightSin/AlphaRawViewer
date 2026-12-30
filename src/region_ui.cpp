#include "ui.hpp"

namespace c2 {
using namespace theme;
namespace {
constexpr Ink track=0x161b24,outline=0x2a3342;
constexpr std::array<std::wstring_view,int(Guide::Count)> guideNames{L"三分线",L"黄金分割",L"网格",L"无辅助线"};
template<class Line> void guideLines(Box box,Guide guide,Line line){
    int divisions=guide==Guide::Grid?8:guide==Guide::Off?0:3;
    for(int i=1;i<divisions;i++){
        float f=guide==Guide::Golden?(i==1?.381966f:.618034f):float(i)/divisions;
        auto x=box.x+box.w*f,y=box.y+box.h*f;
        line(x,box.y,x,box.y+box.h);
        line(box.x,y,box.x+box.w,y);
    }
}
std::wstring ratioName(const SelectionOptions& option,Aspect extent) {
    if(!option.locked)return L"自由";
    if(!option.preset)return option.reverseSource?L"原图反向":L"原图";
    return ratioText(option.ratio(extent));
}
}

void PhotoView::toggleSwitch(Box slot,Action action,std::wstring_view label,bool on,bool enabled,
    std::wstring_view tip,Align align){
    hit(slot,action,tip,enabled);
    g().fill(slot,enabled&&hot(action)?hover:on&&enabled?0x1a2b44:track,5);
    g().stroke(inset(slot,.5f),on&&enabled?0x4e82c6:outline,1,5);
    float alpha=enabled?1.f:.4f;
    Box sw{slot.x+slot.w-35,slot.cy()-7,28,14};
    float pad=align==Align::Left?10.f:4.f;
    g().text(label,{slot.x+pad,slot.y,slot.w-pad-37,slot.h},11.7f,on?accent:mid,align,true,alpha);
    g().fill(sw,on?0x438bfa:0x3b4656,7,alpha);
    g().circle(sw.x+(on?21:7),sw.cy(),5.2f,on?0xffffff:0xc6ceda,0,alpha);
}

void PhotoView::regionControls(){
    auto r=layout.tools;
    if(!r.valid())return;
    auto& s=m.state;
    auto& option=s.selection;
    const bool ready=m.frame!=nullptr;
    const bool stacked=r.h>40,compact=r.w<810;
    const bool tiny=m.quickCrop()&&r.w<510;
    const bool iconClear=tiny||(m.quickCrop()&&!stacked&&r.w<752);
    g().fill(r,0x0d1015);
    g().line(r.x,r.y+r.h-.5f,r.x+r.w,r.y+r.h-.5f,0x1e242d);
    float end=r.w-10,y=r.y+(stacked?35.f:5.f);
    auto toggle=[&](Box slot,Action action,std::wstring_view label,bool on,std::wstring_view tip,bool available=true){
        toggleSwitch(slot,action,label,on,ready&&available,tip);
    };
    auto place=[&](float w){
        Box b{end-w,y,w,26};
        end-=w+(tiny?4:6);
        return b;
    };
    if(m.browsingRaw()){
        bool cropped=m.hasViewableCrop();
        bool available=cropped&&!s.cropPreview;
        button(place(72),{Command::CropFrame},L"裁切框",Icon::CropFrame,
            available&&s.showCropFrame,ready&&available,
            !cropped?L"没有可显示的裁切框":s.cropPreview?L"关闭裁切预览后，可在全图上显示裁切框":
            L"显示或隐藏只读裁切框   Shift+O   ·   按 R 编辑",accent,11.5f);
        toggle(place(100),{Command::StraightenPreview},L"拉直预览",s.straightenPreview,
            s.cropPreview?L"关闭裁切预览后可切换全图方向。裁切成片始终转正":
            L"全图显示   ·   开启后转正照片，裁切框水平。关闭后保留原图方向，裁切框随角度倾斜",!s.cropPreview);
        toggle(place(100),{Command::CropPreview},L"裁切预览",s.cropPreview,
            !cropped?L"裁切预览   O   ·   当前无可预览的裁切，设置适用于其他照片":
            L"裁切预览   O   ·   开启只看转正后的裁切区域，关闭查看全图");
    }else if(!s.hand || s.roi.valid()){
        if(m.quickCrop()){
            bool enabled=ready&&s.roi.valid()&&drag_!=Drag::Roi&&m.cropProtection().empty();
            button(place(tiny?68.f:86.f),{Command::ExitArea},L"保存裁切",tiny?Icon::None:Icon::Check,true,enabled,
                !s.roi.valid()?L"先在照片上拖出裁切框":!m.cropProtection().empty()?m.cropProtection():
                L"保存裁切并返回浏览   Enter   ·   松手时自动同步 XMP",accent,11.5f);
        }
        if(s.roi.valid()||m.quickCrop()){
            bool crop=m.quickCrop();
            bool enabled=s.roi.valid()&&drag_!=Drag::Roi&&(!crop||m.cropProtection().empty());
            auto clear=place(iconClear?28.f:compact?64.f:88.f);
            Action action{Command::ClearArea};
            hit(clear,action,!s.roi.valid()?L"尚未裁切":!crop?L"清除临时框选   右键":
                s.classic?L"清除 XMP 裁切   Ctrl+Alt+R   ·   Ctrl+Z 撤销":L"清除 XMP 裁切   右键   ·   Ctrl+Z 撤销",enabled);
            float alpha=enabled?1.f:.38f;
            g().fill(clear,hot(action)?hover:control,4,alpha);
            g().stroke(inset(clear,.5f),0x495565,1,4,alpha);
            icon(Icon::Close,iconClear?clear.cx():clear.x+13,clear.cy(),14,high,alpha);
            if(!iconClear)g().text(compact?L"清除":crop?L"清除裁切":L"清除临时框",
                {clear.x+19,y,clear.w-22,26},11.5f,high,Align::Middle,true,alpha);
        }
        if(m.quickCrop()){
            auto slot=place(tiny?32.f:82.f);
            Action menu{Command::GuideMenu};
            bool open=cropPopup_.menu==Command::GuideMenu;
            hit(slot,menu,L"构图辅助线   O   ·   三分线、黄金分割、网格或关闭。仅在裁切框内显示",ready);
            g().fill(slot,open?active:hot(menu)?hover:track,5);
            g().stroke(inset(slot,.5f),open?blue:outline,1,5);
            auto tint=s.guide==Guide::Off?mid:accent;
            if(tiny)icon(Icon::Grid,slot.cx(),slot.cy(),15,tint);
            else{
                g().text(guideNames[int(s.guide)],{slot.x+3,slot.y,slot.w-20,26},11.7f,tint,Align::Middle,true);
                icon(open?Icon::Up:Icon::Down,slot.x+slot.w-12,slot.cy(),14,tint);
            }
        }
        auto extent=m.imageSize();
        auto ratio=option.ratio(extent);
        bool canFlip=ratio.valid()?ratio.w!=ratio.h:s.classic&&s.roi.valid();
        button(place(27),{Command::RatioFlip},L"",Icon::Flip,false,ready&&canFlip,
            s.classic?L"交换宽和高，保留选框中心   X":L"交换宽和高，保留选框中心");
        auto name=ratioName(option,extent);
        Box menu=place(name.size()>7?96.f:78.f);
        Action choose{Command::RatioMenu};
        bool canChoose=ready && option.locked;
        bool edit=m.quickCrop();
        hit(menu,choose,option.locked?L"选择常用比例或自定义宽高":edit?L"开启“裁切比例”后可选预设":L"开启“框选比例”后可选预设",canChoose);
        g().fill(menu,ratioOpen()?active:hot(choose)?hover:track,5);
        g().stroke(inset(menu,.5f),ratioOpen()?blue:outline,1,5);
        g().text(name,{menu.x+4,menu.y,menu.w-22,menu.h},12,canChoose?accent:low,Align::Middle,canChoose);
        icon(Icon::Down,menu.x+menu.w-12,menu.cy(),14,canChoose?accent:low,canChoose?1.f:.5f);
        toggle(place(tiny?78.f:100.f),{Command::RatioLock},tiny?L"比例":edit?L"裁切比例":L"框选比例",option.locked,
            edit?(s.classic?L"锁定裁切比例   A   ·   关闭后自由缩放":L"锁定裁切比例   Shift+R   ·   关闭后自由缩放"):
            s.classic?L"锁定临时框选比例   A   ·   关闭后自由缩放":L"锁定临时框选比例   Shift+R   ·   关闭后自由缩放");
        if(stacked)end=r.w-10;
    }
    auto p=m.display();
    auto mark=m.mark();
    auto name=p->path.filename().native();
    auto status=m.modeLabel();
    float available=std::max(0.f,end-14);
    float markWidth=(mark.flag?23.f:0)+(mark.stars?mark.stars*13.f+5:0)+(mark.color?15.f:0);
    float numWidth=std::min(m.count()>999?116.f:68.f,available*.24f);
    if(available<300 && m.count()<10)numWidth=std::min(numWidth,40.f);
    // Keep a standard DSCxxxxx.ARW name legible before adding the preview source.
    constexpr float fileMin=94,sourceMin=54;
    if(available<16+fileMin+numWidth+markWidth){mark={};markWidth=0;}
    float remaining=std::max(0.f,available-16-markWidth-numWidth);
    float nameLimit=remaining<fileMin+sourceMin?remaining:std::max(fileMin,remaining*.59f);
    float nameWidth=std::min(std::clamp(float(name.size())*8+14,105.f,194.f),nameLimit);
    float modeWidth=std::min(std::max(68.f,float(status.size())*10.f+26),remaining-nameWidth);
    if(modeWidth<sourceMin)modeWidth=0;
    Box hud{10,r.y+5,std::min(available,nameWidth+numWidth+modeWidth+markWidth+16),26};
    // Leave both photo information and selection controls visible during preview hover.
    float gapLeft=hud.x+hud.w+6;
    if(!stacked && end>gapLeft)layout.previewGap={gapLeft,r.y,end-gapLeft,r.h};
    g().fill(hud,0x13171e,5);g().stroke(inset(hud,.5f),border,1,5);
    g().clip(hud);
    float x=hud.x+8;
    g().text(name,{x,hud.y,nameWidth,hud.h},11.5f,high,Align::Left,true);
    hit({x,hud.y,nameWidth,hud.h},{Command::Reveal},p->path.native());x+=nameWidth;
    g().text(std::format(L"{} / {}",m.index()+1,m.count()),{x,hud.y,numWidth-6,hud.h},11,mid,Align::Middle);x+=numWidth;
    if(modeWidth || markWidth)g().line(x,hud.y+6,x,hud.y+20,border);
    if(modeWidth){
        std::wstring_view source=status;
        if(modeWidth<110)source=source.substr(0,source.find(L" ·"));
        g().text(source,{x+3,hud.y,modeWidth-6,hud.h},11,s.compare?amber:mid,Align::Middle);
        hit({x,hud.y,modeWidth,hud.h},{},status,false);x+=modeWidth;
    }
    if(mark.flag){icon(mark.flag>0?Icon::Check:Icon::Close,x+10,hud.cy(),15,mark.flag>0?green:red);x+=23;}
    for(int i=0;i<mark.stars;i++){icon(Icon::Star,x+6,hud.cy(),12,amber,1,true);x+=13;}
    if(mark.color)g().circle(x+11,hud.cy(),4,labels[mark.color]);
    g().unclip();
}

void PhotoView::drawRegion(Box focus){
    auto& s=m.state;
    auto r=layout.canvas;
    auto box=layout.region(s.roi);
    if(!box.valid())return;
    RegionFrame frame(box,0);
    bool rotatable=m.quickCrop()&&m.cropProtection().empty();
    auto handle=rotatable?frame.handle(r):Box{};
    // Paint only outside the ROI, in screen space. No readback, image copy
    // or change to the histogram source. Keep the letterbox at its own tone.
    auto snap=[&](float v){return std::round(v*scale_)/scale_;};
    const float opacity=s.temporary?.36f:drag_==Drag::Roi?.45f:.64f;
    auto image=layout.image;
    if(s.roiAngle)g().dimOutside(layout.photo,box,black,opacity);
    else{
        // Adjacent translucent rectangles must share integer pixel edges.
        // Otherwise antialiasing can leave a faint horizontal seam on the sky.
        float left=snap(box.x),right=snap(box.x+box.w);
        float topY=snap(box.y),bottomY=snap(box.y+box.h);
        auto shade=[&](Box b){if(b.valid())g().fill(b,black,0,opacity);};
        shade({image.x,image.y,image.w,topY-image.y});
        shade({image.x,bottomY,image.w,image.y+image.h-bottomY});
        shade({image.x,topY,left-image.x,bottomY-topY});
        shade({right,topY,image.x+image.w-right,bottomY-topY});
    }
    if(box.x+box.w<r.x || box.y+box.h<r.y || box.x>r.x+r.w || box.y>r.y+r.h)return;
    auto current=drag_==Drag::Roi?regionDrag_.grip:gripAt(px_,py_);
    const bool moving=current.kind==Grip::Move;
    const bool rotating=drag_==Drag::Roi&&current.turning();
    if(m.quickCrop()&&s.guide!=Guide::Off){
        auto guide=rotating?Guide::Grid:s.guide;
        const float strength=(guide==Guide::Grid?.55f:.73f)+(drag_==Drag::Roi?.10f:0.f);
        guideLines(box,guide,[&](float x0,float y0,float x1,float y1){
            g().line(x0,y0,x1,y1,black,2.5f,strength*.54f);
            g().line(x0,y0,x1,y1,0xffffff,1.f,strength);
        });
    }
    g().stroke(box,black,3.5f,0,.8f);
    g().stroke(box,moving?0xd6e9ff:accent,1.5f);
    if(!s.hand){
        auto grip=[&](int dx,int dy,float width,float height){
            auto x=box.cx()+dx*box.w/2,y=box.cy()+dy*box.h/2;
            bool over=current==Grip{Grip::Resize,dx,dy};
            if(over){width+=2;height+=2;}
            Box shape{snap(x-width/2),snap(y-height/2),snap(width),snap(height)};
            g().fill(inset(shape,-1),0x0e2037,1.25f,.96f);
            g().fill(shape,over?blue:0xe5efff,1);
            if(over)g().stroke(inset(shape,.5f),0xffffff,1,.8f);
        };
        float corner=std::clamp(std::min(box.w,box.h)*.36f,3.f,8.f);
        for(int x:{-1,1})for(int y:{-1,1})grip(x,y,corner,corner);
        if(std::min(box.w,box.h)>=28)for(int d:{-1,1}){grip(0,d,10,4);grip(d,0,4,10);}
        if(drag_==Drag::Roi && current.kind==Grip::Resize && symmetric_){
            for(int i=0;i<2;++i){
                Ink c=i?0xe8f2ff:black;float width=i?1.5f:3.5f;
                g().line(box.cx()-5,box.cy(),box.cx()+5,box.cy(),c,width);
                g().line(box.cx(),box.cy()-5,box.cx(),box.cy()+5,c,width);
            }
        }
    }
    if(handle.valid()){
        bool over=current.turning();
        auto stem=frame.point(0,handle.cy()>box.cy()?box.h/2:-box.h/2);
        float x=handle.cx(),y=handle.cy();
        g().line(stem.x,stem.y,x,y,black,3,.8f);
        g().line(stem.x,stem.y,x,y,over?blue:high,1.3f);
        g().circle(x,y,10,black);
        g().circle(x,y,9,over?0x3164ad:0x122744);
        g().circle(x,y,9,over?accent:high,1.35f);
        icon(Icon::Refresh,x,y,14,high);
    }
    auto size=m.imageSize();
    // Local spans can extend beyond the unit square before rotation.
    int w=std::max(1,int(std::round(s.roi.w*size.w))),h=std::max(1,int(std::round(s.roi.h*size.h)));
    std::wstring label=std::format(L"{} × {}",w,h);
    if(s.selection.locked)label=ratioName(s.selection,size)+L"   ·   "+label;
    const float angleW=rotatable?55.f:0.f;
    float width=std::min(std::max(88.f,float(label.size())*6.7f+16)+angleW,r.w-10);
    // Keep the angle target under the cursor as XMP status changes.
    bool room=rotatable&&width+86<r.w-10;
    bool saved=room&&drag_!=Drag::Roi&&s.cropSync==CropSync::Saved;
    if(room)width+=86;
    // Try both ends of each side. Leave the camera's AF tag, crosshair
    // and outline visible even if the region starts just below them.
    auto placeTag=[&]()->Box {
        for(float y:{box.y-28,box.y+box.h+8,box.y+9,box.y+box.h-29}){
            if(y<r.y+3 || y>r.y+r.h-24)continue;
            for(float x:{box.x,box.x+box.w-width}){
                x=std::clamp(x,r.x+5,r.x+r.w-width-5);
                if(handle.valid()&&y+24>handle.y&&y<handle.y+handle.h+4&&x+width+4>handle.x&&x<handle.x+handle.w+4){
                    if(handle.x-width-6>=r.x+5)x=handle.x-width-6;
                    else if(handle.x+handle.w+6+width<=r.x+r.w-5)x=handle.x+handle.w+6;
                    else continue;
                }
                if(focus.valid() && y+23>focus.y-21 && y<focus.y+focus.h+4 &&
                   x+width+4>focus.x && x<focus.x+std::max(41.f,focus.w)+4)continue;
                return {snap(x),snap(y),width,20};
            }
        }
        return {snap(std::clamp(box.x,r.x+5,r.x+r.w-width-5)),
                snap(std::clamp(box.y+9,r.y+4,r.y+r.h-24)),width,20};
    };
    auto tag=placeTag();
    if(room&&!saved)tag.w-=86;
    g().fill(tag,0x112a4b,4,.94f);
    if(saved){
        tag.w-=86;
        g().circle(tag.x+tag.w+5,tag.cy(),3,green);
        g().text(L"已写入 XMP",{tag.x+tag.w+13,tag.y,73,tag.h},11,green,Align::Left,true);
    }
    if(rotatable){
        tag.w-=angleW;
        auto& a=layout.angleTag;
        a={tag.x+tag.w,tag.y,angleW,tag.h};
        bool over=rotating||a.contains(px_,py_);
        if(over)g().fill(a,0x28528b,4);
        g().line(a.x,a.y+4,a.x,a.y+a.h-4,0x4b6585);
        g().text(std::format(L"{:.1f}°",s.roiAngle==0?0.f:s.roiAngle),a,11.5f,
                 over?high:s.roiAngle?accent:mid,Align::Middle,true);
    }
    g().text(label,tag,11,0xe1eeff,Align::Middle,true);
}

void PhotoView::drawGuideMenu(){
    auto anchor=find({Command::GuideMenu});
    if(!anchor||!anchor->enabled){dismissCropMenu();return;}
    constexpr float w=154,h=8+31*int(Guide::Count);
    Box r{anchor->box.x+anchor->box.w-w,anchor->box.y+anchor->box.h+5,w,h};
    cropPopup_.bounds=r;
    hit(r,{},L"",false);
    popupSurface(r);
    for(int i=0;i<int(Guide::Count);++i){
        auto guide=Guide(i);
        bool selected=guide==m.state.guide;
        Box row{r.x+4,r.y+5+31.f*i,r.w-8,29};
        Action action{Command::CropGuide,i};
        hit(row,action);
        bool hoverRow=hot(action)||i==cropPopup_.guideRow;
        if(selected||hoverRow)g().fill(row,selected?active:hover,4);
        Ink color=selected?accent:hoverRow?high:mid;
        Box sample{row.x+9,row.cy()-8,24,16};
        g().stroke(sample,color,1);
        guideLines(sample,guide,[&](float x0,float y0,float x1,float y1){
            g().line(x0,y0,x1,y1,color,.85f,guide==Guide::Grid?.65f:1.f);
        });
        g().text(guideNames[i],{row.x+43,row.y,76,row.h},12,color,Align::Left,selected);
        if(selected)icon(Icon::Check,row.x+row.w-15,row.cy(),14,accent);
        if(i==cropPopup_.guideRow)g().stroke(inset(row,.5f),blue,1,4);
    }
}

void PhotoView::drawRatioMenu(){
    auto anchor=find({Command::RatioMenu});
    if(!anchor || !anchor->enabled){dismissCropMenu();return;}
    const auto& option=m.state.selection;
    float w=240,h=249;
    Box r{std::clamp(anchor->box.x+anchor->box.w-w,6.f,layout.all.w-w-6),
        std::min(anchor->box.y+anchor->box.h+5,layout.all.h-h-6),w,h};
    cropPopup_.bounds=r;
    hit(r,{},L"",false);
    popupSurface(r);
    float x=r.x+12,y=r.y+7;
    g().text(m.quickCrop()?L"裁切比例":L"框选比例",{x,y,104,23},12.5f,high,Align::Left,true);
    button({r.x+w-34,y,23,22},{Command::RatioMenu,1},L"",Icon::Close,false,true,L"关闭   Esc",accent,11,true);
    y+=30;
    float col=(w-24+4)/4;
    for(int i=0;i<int(commonRatios.size());++i){
        auto label=i?ratioText(commonRatios[i]):std::wstring(L"原图");
        button({x+(i%4)*col,y+(i/4)*30,col-4,26},{Command::RatioPreset,i},label,Icon::None,
            option.locked&&option.preset==i,true,i?L"按此比例调整选框":L"与照片宽高比一致",accent,11.6f);
    }
    y+=125;
    g().line(x,y,r.x+w-12,y,border);
    y+=6;
    bool valid=bool(cropPopup_.parsed());
    g().text(L"自定义",{x,y,57,21},12,option.preset==-1?accent:high,Align::Left,true);
    g().text(L"宽  :  高",{x+64,y,76,21},11,mid);
    y+=25;
    for(int i=0;i<2;i++){
        Box field{x+i*80,y,62,26};
        const auto& text=cropPopup_.text[i];
        bool activeField=cropPopup_.field==i;
        bool correct=parseRatio(text,L"1").has_value();
        hit(field,{Command::RatioField,i},i?L"输入高度比例":L"输入宽度比例");
        g().fill(field,0x0c1016,4);
        g().stroke(inset(field,.5f),!correct?red:activeField?blue:0x344153,1,4);
        if(activeField)g().editText(text,inset(field,4,0),12.2f,high,accent,0x294d7c,cropPopup_.caret,cropPopup_.all,true);
        else g().text(text,field,12.2f,high,Align::Middle,true);
    }
    g().text(L":",{x+62,y,18,26},13,mid,Align::Middle,true);
    button({x+153,y,63,26},{Command::RatioApply},L"应用",Icon::None,true,valid,L"应用自定义比例   Enter",accent,12);
    g().text(valid?L"宽高各填 1–9999   ·   回车应用":L"请输入 1–9999 的正整数",{x,y+29,w-24,19},10.7f,valid?mid:red);
}
} // namespace c2
