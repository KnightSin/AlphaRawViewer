#include "ui.hpp"

namespace c2 {
using namespace theme;
// Draw photos with the normal color-managed GPU path. Borders and controls
// are laid on top in the D2D pass. Only one page of fast previews is requested.
void PhotoView::drawSurvey(bool images){
    auto& slots=m.surveyIndices();
    int first=m.surveyStart(),n=std::min(Workspace::surveyPageSize,int(slots.size())-first);
    if(n<1)return;
    auto r=layout.canvas;
    auto tools=layout.tools;
    if(!images&&tools.valid()){
        g().fill(tools,top);
        auto header=std::format(L"筛选视图   ·   {} 张",slots.size());
        if(n<int(slots.size()))header+=std::format(L"    {}–{}   PgUp / PgDn",first+1,first+n);
        g().text(header,inset(tools,13,0),12.5f,accent,Align::Left,true);
        if(tools.w>635)
            g().text(L"单击切换主照片    × 移出选区    双击查看单张",inset(tools,14,0),11.5f,mid,Align::Right);
    }
    // Choose the densest layout for the actual mix of portrait and landscape
    // frames. The current border never changes the layout.
    std::array<float,Workspace::surveyPageSize> aspects{};
    for(int j=0;j<n;++j){
        auto p=m.item(slots[first+j])->photo;
        auto& ex=p->meta;
        Aspect size{ex.width,ex.height};
        if(ex.orientation>=5)size=size.swapped();
        auto shape=m.projection(p).size(size);
        aspects[j]=shape.valid()?float(shape.value()):1.5f;
    }
    constexpr float gap=9,label=24;
    int columns=1;
    float best=-1;
    for(int c=1;c<=n;++c){
        int rows=(n+c-1)/c;
        float w=(r.w-gap)/c-gap,h=(r.h-gap)/rows-gap-label;
        if(h<35||w<64)continue;
        float area=0;
        for(int j=0;j<n;++j){
            float ph=std::min(h,w/aspects[j]);area+=ph*ph*aspects[j];
        }
        if(area>best){columns=c;best=area;}
    }
    int rows=(n+columns-1)/columns;
    float dx=(r.w-gap)/columns,dy=(r.h-gap)/rows;
    for(int j=0;j<n;++j){
        int pos=slots[first+j];
        auto p=m.item(pos)->photo;
        auto picture=m.images.get(p,Quality::Fast);
        int across=std::min(columns,n-j/columns*columns);
        float x=r.x+gap+dx*((columns-across)*.5f+j%columns),y=r.y+gap+dy*(j/columns);
        Box tile{x,y,dx-gap,dy-gap};
        auto bounds=inset(tile,3);bounds.h-=label;
        auto map=m.projection(p);
        float ratio=aspects[j];
        if(picture.frame)ratio=float(map.size({picture.frame->w,picture.frame->h}).value());
        float h=std::min(bounds.h,bounds.w/ratio),w=h*ratio;
        Box photo{bounds.cx()-w/2,bounds.cy()-h/2,w,h};
        if(images){
            if(picture.frame)g().image(*picture.frame,photo,bounds,{},monitor,map);
            continue;
        }
        bool current=pos==m.index();
        hit(tile,{Command::Select,pos},p->path.filename().native()+L"   ·   双击查看单张");
        if(!picture.frame)g().text(picture.error.empty()?L"正在载入…":L"无法显示预览",bounds,12,mid,Align::Middle);
        auto mark=m.marks.get(*p);
        Box caption{x+2,y+tile.h-label-2,tile.w-4,label};
        g().fill(caption,current?0x293d55:top,2);
        float right=caption.x+caption.w;
        Action drop{Command::StackSelect,pos};
        Box remove{right-25,caption.y+1,24,22};
        hit(remove,drop,L"从选区移除，不删除照片");
        if(hot(drop))g().fill(remove,hover,3);
        icon(Icon::Close,remove.cx(),remove.cy(),14,hot(drop)?high:mid);
        right-=28;
        if(mark.flag){icon(mark.flag>0?Icon::Check:Icon::Close,right-9,caption.cy(),14,mark.flag>0?green:red);right-=19;}
        if(mark.color){g().circle(right-7,caption.cy(),4,labels[mark.color]);right-=15;}
        if(mark.stars&&tile.w>150){
            icon(Icon::Star,right-9,caption.cy(),12,amber,1,true);
            g().text(std::to_wstring(mark.stars),{right-26,caption.y,11,label},11,amber,Align::Middle,true);right-=30;
        }
        g().text(p->path.filename().native(),{x+9,caption.y,right-x-12,label},11.5f,
            current?high:mid,Align::Left,current);
        g().stroke(inset(tile,1),current?high:hot({Command::Select,pos})?mid:border,current?2.f:1.f,3);
    }
}
} // namespace c2
