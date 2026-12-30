#include "ui.hpp"
#include <cwctype>

namespace c2 {
Grip PhotoView::gripAt(float x,float y) const {
    auto& s=m.state;
    if(s.hand || s.grid || m.split() || s.help || menuOpen() || organizing() || folderPopup_ || cropPopup_.open() ||
        !m.frame || !layout.canvas.contains(x,y))return {};
    auto box=layout.region(s.roi);
    auto grip=regionHit(box,x,y);
    if(box.valid()&&m.quickCrop()&&!s.locked){
        if(RegionFrame(box,0).handle(layout.canvas).contains(x,y))return {Grip::Rotate};
        if(grip.kind!=Grip::Resize&&layout.angleTag.contains(x,y))return {Grip::Angle};
        // Outside the existing square corner grips, a short arc also turns
        // the frame. The rest of the image still starts a fresh crop.
        float dx=std::abs(x-box.cx())-box.w/2,dy=std::abs(y-box.cy())-box.h/2;
        if(grip.kind==Grip::None&&dx>=0&&dy>=0&&dx*dx+dy*dy<=22*22)return {Grip::Rotate};
    }
    if(grip.editing())return grip;
    auto p=layout.photo.local(x,y);
    return layout.photo.box.contains(p.x,p.y)?Grip{Grip::Create}:Grip{};
}

LPCWSTR PhotoView::regionCursor(float x,float y) const {
    auto grip=drag_==Drag::Roi?regionDrag_.grip:gripAt(x,y);
    if(grip.kind==Grip::Rotate)return IDC_HAND;
    if(grip.kind==Grip::Angle)return IDC_SIZEWE;
    if(grip.kind==Grip::Move)return IDC_SIZEALL;
    if(grip.kind==Grip::Resize){
        if(!grip.x)return IDC_SIZENS;
        if(!grip.y)return IDC_SIZEWE;
        return grip.x==grip.y?IDC_SIZENWSE:IDC_SIZENESW;
    }
    return grip.kind==Grip::Create?IDC_CROSS:IDC_ARROW;
}
bool PhotoView::sameRegionPhoto() const {
    auto p=m.display();
    return p && p->cache==regionPhoto_ && !m.state.grid && regionGeometry_==m.state.geometryRevision;
}
bool PhotoView::modifier(bool shift){
    if(drag_!=Drag::Roi || (regionDrag_.grip.kind!=Grip::Resize&&!regionDrag_.grip.turning()) || shift==symmetric_)return false;
    return pointer(px_,py_,true,shift);
}

void PhotoView::ratioField(int index) {
    cropPopup_.field=index;
    cropPopup_.all=true;
    cropPopup_.caret=int(cropPopup_.text[index].size());
}

void PhotoView::ratioAction(Action a){
    auto& options=m.state.selection;
    if(a.id==Command::RatioMenu) {
        if(ratioOpen()){dismissCropMenu();return;}
        if(!m.frame || m.state.grid || m.split() || !options.locked)return;
        cropPopup_={};cropPopup_.menu=Command::RatioMenu;
        cropPopup_.text={std::to_wstring(options.custom.w),std::to_wstring(options.custom.h)};
        return;
    }
    if(a.id==Command::RatioField){
        if(ratioOpen() && (a.value==0 || a.value==1))ratioField(a.value);
        return;
    }
    if(a.id==Command::RatioApply){
        if(!ratioOpen())return;
        auto value=cropPopup_.parsed();
        if(!value){
            ratioField(parseRatio(cropPopup_.text[0],L"1")?1:0);return;
        }
        m.customRatio(*value);
    }else m.run(a);
    dismissCropMenu();
}

void PhotoView::ratioInput(std::wstring_view input){
    if(cropPopup_.field<0)ratioField(0);
    // Also accept a whole pasted pair, e.g. 1920:1080 or 4 × 5.
    std::wstring value;
    for(wchar_t c:input){
        if(iswspace(c))continue;
        if(c>=L'０' && c<=L'９')c=wchar_t(L'0'+c-L'０');
        if(c==L'×' || c==L'x' || c==L'X' || c==L'：' || c==L'/')c=L':';
        if((c>=L'0' && c<=L'9') || c==L':' || c==L'-' || c==L'.' || c==L',')value.push_back(c);
        else return;
    }
    if(value.empty())return;
    if(value==L":"){ratioField(1);return;}
    auto split=value.find(L':');
    if(split!=value.npos) {
        cropPopup_.text={value.substr(0,std::min<size_t>(split,6)),value.substr(split+1,6)};
        ratioField(1);
        return;
    }
    auto& text=cropPopup_.text[cropPopup_.field];
    if(cropPopup_.all){text.clear();cropPopup_.all=false;cropPopup_.caret=0;}
    value.resize(std::min(value.size(),6-text.size()));
    text.insert(cropPopup_.caret,value);
    cropPopup_.caret+=int(value.size());
}

bool PhotoView::ratioKey(unsigned k,bool ctrl,bool shift){
    if(k==VK_ESCAPE){dismissCropMenu();return true;}
    if(k==VK_RETURN){
        if(cropPopup_.field<0)dismissCropMenu();
        else ratioAction({Command::RatioApply});
        return true;
    }
    if(k==VK_TAB) {
        ratioField(cropPopup_.field<0?int(shift):1-cropPopup_.field);
        return true;
    }
    if(ctrl && k=='V'){
        if(OpenClipboard(nullptr)){
            if(auto data=GetClipboardData(CF_UNICODETEXT)){
                size_t limit=std::min<size_t>(64,GlobalSize(data)/sizeof(wchar_t));
                if(auto ptr=static_cast<const wchar_t*>(GlobalLock(data))){
                    ratioInput(std::wstring_view(ptr,wcsnlen(ptr,limit)));
                    GlobalUnlock(data);
                }
            }
            CloseClipboard();
        }
        return true;
    }
    if(cropPopup_.field<0)return true;
    auto& text=cropPopup_.text[cropPopup_.field];
    auto& cursor=cropPopup_.caret;
    if(ctrl && k=='A'){ratioField(cropPopup_.field);return true;}
    if(k==VK_BACK || k==VK_DELETE) {
        if(cropPopup_.all || ctrl){text.clear();cursor=0;}
        else if(k==VK_BACK && cursor>0)text.erase(--cursor,1);
        else if(k==VK_DELETE && cursor<int(text.size()))text.erase(cursor,1);
    }else if(k==VK_HOME || k==VK_END || k==VK_LEFT || k==VK_RIGHT){
        if(k==VK_HOME || (k==VK_LEFT && (ctrl || cropPopup_.all)))cursor=0;
        else if(k==VK_END || (k==VK_RIGHT && (ctrl || cropPopup_.all)))cursor=int(text.size());
        else cursor=std::clamp(cursor+(k==VK_LEFT?-1:1),0,int(text.size()));
    }else return true; // Numeric characters arrive in WM_CHAR. Do not rate a photo.
    cropPopup_.all=false;
    return true;
}
} // namespace c2
