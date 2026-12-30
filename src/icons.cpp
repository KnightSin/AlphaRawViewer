#include "ui.hpp"

namespace c2 {
using namespace theme;
void PhotoView::icon(Icon name,float x,float y,float size,Ink c,float a,bool filled) {
    if(name==Icon::None) return;
    float k=size/16;
    auto X=[&](float p){return x+k*p;};
    auto Y=[&](float p){return y+k*p;};
    auto line=[&](float l,float t,float r,float b,float w=1.45f){g().line(X(l),Y(t),X(r),Y(b),c,w*k,a);};
    auto ring=[&](float cx,float cy,float radius,float w=1.35f){g().circle(X(cx),Y(cy),k*radius,c,k*w,a);};
    auto rect=[&](float l,float t,float r,float b,float radius=1.5f){
        g().stroke({X(l),Y(t),(r-l)*k,(b-t)*k},c,1.35f*k,radius*k,a);};
    auto poly=[&](std::initializer_list<Vec> points,bool close=false,float width=1.4f){
        std::array<Vec,16> data{};int n=0;
        for(auto pt:points)data[n++]={X(pt.x),Y(pt.y)};
        g().path(std::span(data).first(n),c,width*k,a,close);};
    switch(name) {
    case Icon::Focus:case Icon::Logo:
        for(float i:{-1.f,1.f})for(float j:{-1.f,1.f}) {
            poly({{3*i,6*j},{6*i,6*j},{6*i,3*j}},false,1.55f);
        }
        if(name==Icon::Logo){ring(0,0,2.9f,1.5f);ring(0,0,.8f,0);}
        else {line(-2.5f,0,2.5f,0);line(0,-2.5f,0,2.5f);}
        break;
    case Icon::Menu:for(float v:{-4.5f,0.f,4.5f})line(-6,v,6,v,1.55f);break;
    case Icon::OpenFolder:
        poly({{-6.5f,5},{-6.5f,-5},{-2,-5},{0,-3},{5,-3},{5,-1}});
        poly({{-6.5f,5},{-4,-1},{7,-1},{4.5f,5}},true);break;
    case Icon::Folder:poly({{-6.5f,-5},{-1.5f,-5},{.5f,-3},{6.5f,-3},{6.5f,5},{-6.5f,5}},true);line(-6.5f,-1,6.5f,-1);break;
    case Icon::Photo:rect(-6,-5.5f,6,5.5f);ring(-2.3f,-2,1,0);poly({{-5.8f,4},{-2,.3f},{0,2},{3,-1.2f},{6,2}});break;
    case Icon::Grid:
        for(int i=-1;i<=1;++i)for(int j=-1;j<=1;++j)
            g().fill({X(5.f*i-1.9f),Y(4.f*j-1.5f),3.8f*k,3.f*k},c,.35f,a);
        break;
    case Icon::Single:rect(-7.3f,-5.5f,7.3f,5.5f,.9f);break;
    case Icon::Survey:
        rect(-8,-6,-1,6,1);rect(1,-6,8,-1,1);rect(1,1,8,6,1);break;
    case Icon::Split:
        rect(-10.5f,-6,10.5f,6,.9f);line(0,-6,0,6,1.1f);
        line(-7.7f,-3,-2.9f,3,1.2f);line(-7.7f,3,-2.9f,-3,1.2f);
        poly({{2.7f,-3},{5.2f,.4f},{7.7f,-3}},false,1.2f);line(5.2f,.4f,5.2f,3,1.2f);
        break;
    case Icon::Info:rect(-6.5f,-5.5f,6.5f,5.5f,1);line(2,-5.5f,2,5.5f);break;
    case Icon::Strip:rect(-6.5f,-5.5f,6.5f,5.5f,1);line(-6.5f,1.5f,6.5f,1.5f);break;
    case Icon::Refresh:poly({{5,-2},{3.5f,-4.5f},{.5f,-5.5f},{-2.5f,-5},{-5,-2.5f},{-5.5f,.5f},{-4,4},{-.5f,5.5f},{2,5},{4.5f,3}});poly({{1,-2},{5.5f,-2},{5.5f,-6.5f}});break;
    case Icon::Crop:
        poly({{-4,-8},{-4,4},{8,4}},false,1.7f);
        poly({{-8,-4},{4,-4},{4,8}},false,1.7f);
        break;
    case Icon::CropFrame:
        for(float i:{-1.f,1.f})for(float j:{-1.f,1.f})
            poly({{2*i,5*j},{6.5f*i,5*j},{6.5f*i,1.6f*j}});
        break;
    case Icon::Move:
        line(-6,0,6,0);line(0,-6,0,6);
        for(float i:{-1.f,1.f}){
            poly({{-2.5f,4*i},{0,6.5f*i},{2.5f,4*i}});poly({{4*i,-2.5f},{6.5f*i,0},{4*i,2.5f}});
        }break;
    case Icon::Lock:case Icon::Unlock:
        rect(-4.8f,-.7f,4.8f,6,1.2f);
        poly({{-3,-1},{-3,-4},{-2,-5.5f},{0,-6.2f},{2,-5.5f},{3,-4},{3,name==Icon::Lock?-.5f:-2.9f}});
        line(0,1.5f,0,4);break;
    case Icon::Help:ring(0,0,6.2f);poly({{-2,-1.3f},{-1.7f,-2.5f},{-.5f,-3.1f},{1,-3},{2,-2.2f},{2,-1},{0,.5f},{0,1.5f}});ring(0,3.4f,.8f,0);break;
    case Icon::Minimize:line(-5,0,5,0,1);break;
    case Icon::Restore:poly({{-3,-3},{-3,-6},{6,-6},{6,3},{3,3}},false,1.05f);rect(-5.5f,-3,3,5.5f,.5f);break;
    case Icon::Maximize:case Icon::Unchecked:rect(-5,-5,5,5,0);break;
    case Icon::Close:line(-5,-5,5,5,1.2f);line(5,-5,-5,5,1.2f);break;
    case Icon::Down:poly({{-4,-2},{0,2},{4,-2}});break;
    case Icon::Up:poly({{-4,2},{0,-2},{4,2}});break;
    case Icon::Flip:
        line(-5.5f,-2.8f,5.5f,-2.8f);poly({{2.5f,-5.8f},{5.5f,-2.8f},{2.5f,.2f}});
        line(5.5f,2.8f,-5.5f,2.8f);poly({{-2.5f,-.2f},{-5.5f,2.8f},{-2.5f,5.8f}});break;
    case Icon::Left:poly({{2.5f,-5},{-2.5f,0},{2.5f,5}});break;
    case Icon::Right:poly({{-2.5f,-5},{2.5f,0},{-2.5f,5}});break;
    case Icon::Check:poly({{-5,0},{-1.75f,3.5f},{5.5f,-4}},false,1.7f);break;
    case Icon::Star:{
        std::array<Vec,10> star{};
        for(int i=0;i<10;i++){
            const float angle=3.14159265f*i/5.f,r=i%2?3.55f:7.f;
            star[i]={X(std::sin(angle)*r),Y(-std::cos(angle)*r)};
        }
        g().path(star,c,filled?0.f:1.2f*k,a,true);break;
    }
    case Icon::Search:ring(-1.2f,-1.2f,4.5f);line(2,2,6,6,1.6f);break;
    case Icon::Pin:
        poly({{-4,-6},{4,-6},{3,-4.5f},{3,-1},{5,1},{5,2},{-5,2},{-5,1},{-3,-1},{-3,-4.5f}},true);
        line(0,2,0,7);break;
    case Icon::Undo:case Icon::Redo:{
        float d=name==Icon::Undo?1.f:-1.f;
        poly({{d*5,3},{d*5,1},{d*4,-1},{d*2,-2},{d*-5,-2}});
        poly({{d*-2,-5},{d*-5,-2},{d*-2,1}});break;
    }
    case Icon::Sort:line(-2.75f,-5,-2.75f,5);poly({{-5.5f,-2},{-2.75f,-5},{0,-2}});line(3,-5,3,5);poly({{.25f,2},{3,5},{5.75f,2}});break;
    case Icon::Disk:poly({{-4.5f,-5.5f},{4.5f,-5.5f},{6.5f,1.5f},{6.5f,5},{-6.5f,5},{-6.5f,1.5f}},true);line(-6,1,6,1);ring(3.6f,3,.7f,0);break;
    case Icon::Plus:line(0,-5,0,5);[[fallthrough]];
    case Icon::Less:line(-5,0,5,0);break;
    case Icon::More:for(float i:{-4.f,0.f,4.f})ring(i,0,1.05f,0);break;
    default:break;
    }
}

void PhotoView::hit(Box box,Action a,std::wstring_view tip,bool enabled) {
    if(!box.valid())return;
    hits_.push_back({box,a,std::wstring(tip),enabled});
}
bool PhotoView::hot(Action a) const {
    if(m.state.help && a.id!=Command::Help)return false;
    if(cropPopup_.open() && a.id!=Command::GuideMenu && a.id!=Command::CropGuide &&
        a.id!=Command::RatioMenu && a.id!=Command::RatioField &&
        a.id!=Command::RatioPreset && a.id!=Command::RatioApply && a.id!=Command::RatioLock && a.id!=Command::RatioFlip)return false;
    return !hits_.empty() && hits_.back().enabled && hits_.back().action==a && hits_.back().box.contains(px_,py_);
}
void PhotoView::keycap(Box box,std::wstring_view key,float alpha) {
    g().fill(box,0x141922,3,alpha);
    g().stroke(inset(box,.5f),0x445065,1,3,alpha);
    g().text(key,box,10,0xb1bbca,Align::Middle,false,alpha);
}
void PhotoView::button(Box r,Action a,std::wstring_view text,Icon glyph,bool activeNow,bool enabled,
    std::wstring_view tip,Ink tint,float font,bool quiet) {
    hit(r,a,tip,enabled);
    bool over=hot(a);
    if(!enabled)activeNow=false;
    float opacity=enabled?1:.35f;
    Ink fg=activeNow?tint:over?high:mid;
    Ink bg=activeNow?active:over?hover:control;
    if(activeNow && tint==green)bg=0x18342b;
    if(activeNow && tint==red)bg=0x432329;
    if(activeNow && tint==amber)bg=0x40321e;
    if(activeNow||over||!quiet)g().fill(r,over&&down_==a?0x333e50:bg,4,opacity);
    if(activeNow)g().stroke(inset(r,.5f),tint,1,4,.45f*opacity);
    if(glyph!=Icon::None) {
        if(text.empty())icon(glyph,r.cx(),r.cy(),15,fg,opacity);
        else {
            icon(glyph,r.x+13,r.cy(),14,fg,opacity);
            r.x+=19;r.w-=22;
        }
    }
    if(!text.empty())g().text(text,r,font,fg,Align::Middle,activeNow,opacity);
}
} // namespace c2
