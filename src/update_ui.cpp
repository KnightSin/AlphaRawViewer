#include "host.hpp"
#include <commctrl.h>
#include <ctime>

namespace c2 {
namespace {
// Workers own all their inputs. Closing a viewer never waits for a DNS or proxy timeout.
template<class F> auto background(F worker){
    std::packaged_task<std::invoke_result_t<F>()> task(std::move(worker));
    auto result=task.get_future();
    std::thread(std::move(task)).detach();
    return result;
}
constexpr wchar_t title[]=L"Alpha RAW Viewer · 软件更新";
constexpr int fetch=101,skip=102;
int offer(HWND owner,const update::Release& release,update::Mode mode){
    auto& file=release.package(mode);
    auto heading=L"发现新版本  v"+wide(release.version);
    auto details=std::format(L"当前版本  v{}     ·     {}     ·     {:.2f} MB\n\n{}",
        wide(update::current()),mode==update::Mode::Installer?L"安装版":L"便携版",file.size/1e6,release.notes);
    TASKDIALOG_BUTTON actions[]={{fetch,L"下载更新"},{IDCANCEL,L"稍后提醒"},{skip,L"跳过此版本"}};
    TASKDIALOGCONFIG d{sizeof(d)};
    d.hwndParent=owner;d.pszWindowTitle=title;
    d.dwFlags=TDF_POSITION_RELATIVE_TO_WINDOW|TDF_ALLOW_DIALOG_CANCELLATION;
    d.pszMainInstruction=heading.c_str();d.pszContent=details.c_str();
    d.pButtons=actions;d.cButtons=UINT(std::size(actions));d.nDefaultButton=IDCANCEL;
    d.pszFooter=L"下载完成后将再次确认。更新不会改动照片或选片记录。";
    d.cxWidth=290;
    int selected=IDCANCEL;
    if(FAILED(TaskDialogIndirect(&d,&selected,nullptr,nullptr)))throw Problem("无法显示更新窗口。");
    return selected;
}
}
void Native::toggleUpdate(){
    auto p=updates_;p.automatic=!p.automatic;
    if(!update::save(model_->data,p))throw Problem("无法保存自动检查设置。");
    updates_=p;ui_->autoUpdate=p.automatic;
    if(!p.automatic)KillTimer(window_,autoTimer);
    else SetTimer(window_,autoTimer,8000,nullptr);
    model_->feedback(p.automatic?L"已开启自动检查，每 24 小时最多一次":L"已关闭自动检查更新");
}
void Native::checkUpdate(bool manual){
    if(options_.test||quit_)return;
    if(downloading_.valid()){
        if(manual)transfer_->cancelled=true;
        return;
    }
    if(checking_.valid()){
        if(manual){manual_=true;model_->feedback(L"正在检查更新…");}
        return;
    }
    auto now=std::time(nullptr);
    if(!manual&&!updates_.due(now))return;
    manual_=manual;
    if(manual)model_->feedback(L"正在检查更新…");
    updates_.last=now;
    update::save(model_->data,updates_);
    checking_=background(update::check);
    SetTimer(window_,updateTimer,120,nullptr);
}
void Native::pollUpdate(){
    auto again=[&]{SetTimer(window_,updateTimer,180,nullptr);};
    // Avoid interrupting a folder picker or an active drag.
    if(!IsWindowEnabled(window_)||GetCapture()==window_||IsIconic(window_)){again();return;}
    try{
        if(checking_.valid()){
            if(checking_.wait_for(0ms)!=std::future_status::ready){again();return;}
            auto r=checking_.get();
            if(!manual_&&(!updates_.automatic||updates_.skipped==r.version))return;
            edition_=update::mode();
            if(!update::newer(r.version,update::current())){
                if(manual_){
                    auto msg=std::format(L"已是最新版本  v{}  ·  {}",wide(update::current()),
                        edition_==update::Mode::Installer?L"安装版":L"便携版");
                    MessageBoxW(window_,msg.c_str(),title,MB_OK|MB_ICONINFORMATION);
                }
                return;
            }
            manual_=true;
            auto choice=offer(window_,r,edition_);
            if(choice==skip){
                updates_.skipped=r.version;
                if(!update::save(model_->data,updates_))throw Problem("无法保存跳过设置。");
                model_->feedback(L"已跳过此版本，可随时手动检查");drawSoon();return;
            }
            if(choice!=fetch)return;
            transfer_=std::make_shared<Transfer>();
            downloading_=background([r=std::move(r),state=transfer_,mode=edition_]{
                return update::download(r,mode,[&]{return state->cancelled.load();},state->percent);
            });
            ui_->downloading=true;
        }
        if(!downloading_.valid())return;
        if(downloading_.wait_for(0ms)!=std::future_status::ready){
            model_->feedback(transfer_->cancelled?L"正在取消下载…":
                std::format(L"正在下载更新  {}%   ·   可在「工具」中取消",transfer_->percent.load()),750);
            drawSoon();again();return;
        }
        ui_->downloading=false;
        auto folder=downloading_.get();
        if(transfer_->cancelled)throw Cancelled();
        auto question=edition_==update::Mode::Installer?
            L"安装包已通过校验。现在退出并打开安装向导吗？\n\n请在向导中确认升级，完成后可重新启动。":
            L"便携版已通过校验。现在退出并更新吗？\n\n将备份原程序文件，替换后自动重新启动。";
        if(MessageBoxW(window_,question,title,MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES)
            close(folder);
        else {model_->feedback(L"已取消更新，当前版本保持不变");drawSoon();}
    }catch(const Cancelled&){
        model_->feedback(L"已取消下载");drawSoon();
    }catch(const std::exception& e){
        if(manual_)MessageBoxW(window_,wide(e.what()).c_str(),title,MB_ICONWARNING|MB_OK);
    }
}
} // namespace c2
