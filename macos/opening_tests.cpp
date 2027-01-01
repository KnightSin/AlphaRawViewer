#include "opening.hpp"
#include "display_queue.hpp"
#include "mip_levels.hpp"
#include <atomic>
#include <iostream>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <thread>

namespace {
void check(bool ok,const char* message){
    if(!ok)throw std::runtime_error(message);
}
void roll(int size,int split){
    alpha::OpeningQueue<int> delivery;
    std::vector<int> posted;
    auto enqueue=[&](int i){posted.push_back(i);};
    auto send=[&](int i){if(!delivery.hold(i))enqueue(i);};
    for(int i=0;i<split;++i)send(i);
    auto immediate=delivery.attach(enqueue);
    check(int(immediate.size())==(split<=3?split:1),"inline work was not bounded");
    for(int i=split;i<size;++i)send(i);
    check(delivery.attach(enqueue).empty(),"an update was delivered twice");
    immediate.insert(immediate.end(),posted.begin(),posted.end());
    std::vector<int> expected(size);
    std::iota(expected.begin(),expected.end(),0);
    check(immediate==expected,"missing or reordered scan results");
}
}
int main()try{
    for(int count:{0,1,2,3,4,80})for(int i=0;i<=count;++i)roll(count,i);
    for(int n=0;n<64;++n){
        alpha::OpeningQueue<int> queue;
        std::atomic<int> published{0};
        std::vector<int> posted;
        // hold() and attach() serialize the transition to asynchronous
        // delivery. A single producer handles all updates after that point.
        auto enqueue=[&](int i){posted.push_back(i);};
        std::thread worker([&]{
            for(int i=0;i<1024;++i){
                if(!queue.hold(i))enqueue(i);
                ++published;
            }
        });
        while(published.load()<n)std::this_thread::yield();
        auto prefix=queue.attach(enqueue);
        worker.join();
        check(prefix.size()<=3,"too much inline work");
        prefix.insert(prefix.end(),posted.begin(),posted.end());
        check(prefix.size()==1024,"lost result at handoff");
        for(int i=0;i<1024;++i)check(prefix[i]==i,"out-of-order handoff");
    }
    std::weak_ptr<int> sample;
    {
        alpha::OpeningQueue<std::shared_ptr<int>> abandoned;
        auto item=std::make_shared<int>(1);
        sample=item;
        check(abandoned.hold(item),"queue already attached");
        item.reset();
        check(!sample.expired(),"released before attachment");
    }
    check(sample.expired(),"retained abandoned launch");
    std::cout<<"PASS empty, early, partial, large and abandoned opens, 64 concurrent handoffs\n";
    using namespace std::chrono_literals;
    const auto start=std::chrono::steady_clock::time_point{};
    alpha::DetailDeadline detail;
    check(detail.next(1,start)<0,"unarmed detail timer");
    detail.select(1,start,180,true);
    check(detail.next(1,start+180ms)==420,"detail started behind a blocked preview");
    check(detail.preview(1,start+250ms),"lost delayed preview");
    check(!detail.preview(1,start+350ms),"duplicate draw postponed detail");
    check(detail.next(1,start+429ms+500us)==1,"rounded down the final quiet interval");
    check(detail.next(1,start+430ms)==0 && detail.next(1,start+431ms)<0,"repeat detail request");
    detail.select(2,start,180,true);
    detail.select(3,start+100ms,70,true);
    check(!detail.preview(2,start+120ms) && detail.next(2,start+600ms)<0,"stale selection");
    check(detail.preview(3,start+150ms) && detail.next(3,start+180ms)==40,
          "old timer promoted current frame");
    check(detail.next(3,start+220ms)==0,"missing automatic detail");
    detail.select(4,start,180,true);
    check(!detail.preview(4,start+570ms) && detail.next(4,start+600ms)==0,"unbounded late display");
    detail.select(5,start,70,true);
    check(detail.next(5,start+600ms)==0,"missing display fallback");
    detail.select(6,start,70,false);
    check(!detail.preview(6,start+50ms) && detail.next(6,start+70ms)==0,"delayed existing preview");
    std::cout<<"PASS detail follows the first submitted preview, cancellation, quiet time and fallback\n";

    using alpha::mipLevels;
    static_assert(mipLevels(2128,1416,800,520,true)==5);
    static_assert(mipLevels(1620,1080,800,520,true)==5);
    static_assert(mipLevels(2128,1416,800,520,false)==12);
    static_assert(mipLevels(1620,1080,800,520,false)==11);
    static_assert(mipLevels(1,1,1,1,true)==1 && mipLevels(7,3,8,8,true)==3);
    static_assert(mipLevels(128,64,16,8,true)==5);
    static_assert(mipLevels(128,64,15.99f,8,true)==8);
    static_assert(mipLevels(64,128,8,15.99f,true)==8);
    static_assert(mipLevels(64,128,0,0,true)==8);
    std::cout<<"PASS preview mip levels, threshold, tiny and portrait images\n";

    alpha::PaintOrder paint;
    check(!paint.starting(start),"opening window priority");
    check(!paint.useLayer(start,false,1) && !paint.useLayer(start,true,0) &&
          !paint.useLayer(start,true,1),"startup lost its immediate request");
    paint.step(start);
    check(paint.starting(start),"missing first key");
    for(int t=10;t<=2000;t+=10){
        paint.step(start+std::chrono::milliseconds(t));
        check(paint.starting(start+std::chrono::milliseconds(t))==(t<100),
              "held key extended priority or lost the initial burst");
    }
    paint.step(start+2149ms);
    check(!paint.starting(start+2149ms),"short pause reset the burst");
    paint.step(start+2299ms);
    check(paint.starting(start+2398ms) && !paint.starting(start+2399ms),"missing restart after idle");
    check(!paint.useLayer(start+2399ms,true,31),"idle GPU waited for another layer pass");
    paint.blocked(31);
    check(!paint.useLayer(start+2398ms,true,31) && paint.useLayer(start+2399ms,true,31) &&
          !paint.useLayer(start+2399ms,false,31) && !paint.useLayer(start+2399ms,true,32),
          "wrong steady navigation delivery");
    paint.blocked(32);
    check(!paint.useLayer(start+2400ms,true,31) && paint.useLayer(start+2400ms,true,32),
          "stale queue pressure affected a new submission");
    std::cout<<"PASS only the congested ticket yields a compositor turn\n";
    std::cout<<"PASS steady layer delivery after priority window, immediate first preview\n";
    check(!paint.yieldToPhoto(false) && !paint.restore(),"first paint postponed");
    check(paint.yieldToPhoto(true) && paint.restore() && !paint.restore(),"lost desktop repaint");
    check(!paint.yieldToPhoto(true),"continuous navigation starved the desktop");
    check(paint.yieldToPhoto(true) && !paint.yieldToPhoto(false) && !paint.restore(),
          "resize or mode switch did not paint");
    for(int i=0;i<140;++i){
        bool held=paint.yieldToPhoto(true);
        check(held==(i%2==0) && paint.restore()==held,"repaint did not make progress");
    }
    std::cout<<"PASS bounded preview priority and desktop progress\n";

    alpha::DesktopRefresh chrome;
    check(chrome.request(start)==0,"first desktop paint delayed");
    chrome.painted(start,60);
    check(chrome.request(start+1ms)==15666666,"display interval");
    for(int i=2;i<=16;++i)
        check(chrome.request(start+i*1ms)==-1,"rearmed a pending paint");
    check(chrome.fire() && !chrome.fire(),"missed or repeated desktop wake");
    chrome.painted(start+17ms,120);
    check(chrome.request(start+18ms)==7333333,"high refresh screen");
    chrome.painted(start+20ms,120);
    check(!chrome.fire(),"ordinary paint did not supersede the timer");
    chrome.painted(start+30ms,0);
    check(chrome.request(start+40ms)>0 && chrome.request(start+47ms)==0 &&
          !chrome.fire(),"late timer lost priority or duplicated a paint");
    chrome.painted(start+50ms,60);
    check(chrome.request(start+51ms)>0,"missing new refresh");
    chrome.painted(start+55ms,60);
    check(chrome.request(start+56ms)==-1 && chrome.fire(),"lost latest request");
    chrome.painted(start+80ms,60);
    check(chrome.request(start+81ms,70)==0 && chrome.request(start+82ms,70)>0,
          "selection or repeated thumbnail refresh");
    check(chrome.request(start+83ms,71)==0 && !chrome.fire(),
          "new selection did not supersede pending thumbnail paint");
    check(chrome.request(start+84ms,71)>0 && chrome.fire(),
          "lost trailing refresh of selected photo");
    std::cout<<"PASS first refresh per selection and trailing thumbnail update\n";
    std::cout<<"PASS desktop refresh interval, supersession and progress on late callbacks\n";

    alpha::DisplayQueue display;
    check(display.idle() && !display.deferIfBusy(1),"first frame incorrectly deferred");
    display.submitted();
    check(!display.idle() && !display.deferIfBusy(2),"second drawable unavailable");
    display.submitted();
    check(display.deferIfBusy(3) && display.deferIfBusy(4),"missing deferral");
    check(display.completed()==4 && !display.idle(),"stale selection or missed retry");
    check(display.completed()==0 && display.idle(),"duplicate retry");
    check(!display.ready(0) && !display.ready(3) && display.ready(4),"wrong queued ticket");
    check(!display.takeReady(3) && display.ready(4),"old callback consumed newer request");
    display.submitted();
    display.submitted();
    check(display.deferIfBusy(5) && !display.ready(5),"premature wakeup");
    check(display.completed()==5 && !display.takeReady(4),"replaced wake was delivered");
    check(display.takeReady(5) && !display.takeReady(5) && !display.ready(5),"duplicate delivery");
    check(display.completed()==0 && display.idle(),"leaked busy slot");
    const alpha::PreviewStamp preview{17,2,1366,768,10,20,832,512};
    check(!display.pending(preview,preview),"idle display suppressed a repaint");
    display.submitted();
    check(display.pending(preview,preview),"duplicate preview used a second slot");
    auto moved=preview;
    for(auto field:{&alpha::PreviewStamp::x,&alpha::PreviewStamp::y,
                    &alpha::PreviewStamp::w,&alpha::PreviewStamp::h}){
        moved=preview;
        ++(moved.*field);
        check(!display.pending(preview,moved),"lost pan or zoom");
    }
    moved=preview; ++moved.width;
    check(!display.pending(preview,moved),"lost resize");
    moved=preview; ++moved.height;
    check(!display.pending(preview,moved),"lost scale change");
    moved=preview; ++moved.grade;
    check(!display.pending(preview,moved),"lost grading change");
    moved=preview; ++moved.frame;
    check(!display.pending(preview,moved) && !display.deferIfBusy(6),"blocked a ready preview");
    display.submitted();
    check(display.deferIfBusy(7),"failed to register a retry");
    display.submitted(); // A detail pass bypassed the fast-preview limit.
    check(display.completed()==0 && display.deferIfBusy(8),"retry ran with both slots full");
    check(display.completed()==8 && display.completed()==0 && display.idle(),"retry was not coalesced");
    check(display.takeReady(8),"missing queued retry");
    std::cout<<"PASS pending preview identity, pan, zoom, grading and completion capacity\n";
    // One AppKit request can arrive just after a manual draw has already
    // completed. Never reuse a stale, failed or mismatched submission.
    auto first=display.submitted();
    check(!display.takeDuplicate(preview,preview),"consumed unfinished frame");
    check(!display.completed(first) && !display.takeDuplicate(preview,moved),"changed frame suppressed");
    check(display.takeDuplicate(preview,preview) && !display.takeDuplicate(preview,preview),
          "completed preview not consumed once");
    first=display.submitted();
    auto second=display.submitted();
    check(!display.completed(first) && !display.completed(),"unexpected retry after failure");
    check(!display.takeDuplicate(preview,preview),"failed second frame used earlier success");
    first=display.submitted();
    second=display.submitted();
    check(!display.completed(second) && !display.completed(first) && !display.takeDuplicate(preview,preview),
          "late completion of older frame hid later redraw");
    first=display.submitted();
    second=display.submitted();
    check(display.deferIfBusy(9) && display.completed(first)==9 && !display.completed(second),
          "completion receipt interfered with retry");
    check(display.takeReady(9) && display.takeDuplicate(preview,preview),"independent notification state");
    std::cout<<"PASS single completed preview duplicate, failure, ordering and separate GPU wake\n";
    first=display.submitted();
    second=display.submitted();
    check(display.overlapping() && display.deferIfBusy(10) && display.deferIfBusy(11),"missing event wait");
    check(!display.takeProgress(first) && display.takeProgress(second)==11 && !display.takeProgress(second),
          "old or repeated progress signal");
    check(!display.idle() && !display.deferIfBusy(11),"signal failed to open a single slot");
    auto third=display.submitted();
    check(display.deferIfBusy(12) && !display.takeProgress(second) && !display.takeProgress(third),
          "progress allowed unbounded submissions");
    check(!display.completed(first) && display.completed(second)==12 && display.takeReady(12),
          "fallback completion lost pending notification");
    check(!display.completed(third) && display.idle(),"event released a live reader");
    first=display.submitted();
    second=display.submitted();
    check(display.deferIfBusy(13) && display.completed(first)==13 && !display.takeProgress(second),
          "both paths claimed a ticket");
    check(display.takeReady(13) && !display.completed(second) && display.idle(),"fallback failed to drain");
    std::cout<<"PASS GPU progress, superseded signal, bounded credits and completion race\n";
    check(!display.followIfBusy(14),"idle follow blocked display");
    first=display.submitted();
    check(display.followIfBusy(14) && display.followIfBusy(15),"missing optional notification");
    check(!display.deferIfBusy(15),"optional notification blocked AppKit");
    check(display.completed(first)==15 && display.takeReady(15) && !display.takeReady(15),
          "one active command did not deliver latest request");
    first=display.submitted();
    check(display.followIfBusy(16),"could not follow command");
    second=display.submitted();
    check(!display.completed(first) && !display.completed(second) && !display.ready(16),
          "layer was repainted after AppKit already submitted");
    first=display.submitted();
    second=display.submitted();
    check(display.followIfBusy(17) && display.deferIfBusy(18) && display.followIfBusy(19),
          "full queue did not accept the latest request");
    check(display.takeProgress(second)==19 && !display.completed(first) && !display.completed(second)
          && !display.ready(17) && display.idle(),"optional and required wake overlapped");
    std::cout<<"PASS early completion for dirty layer, AppKit cancellation and one hard retry\n";
    for(int n=0;n<128;++n){
        display.submitted();
        display.submitted();
        uint64_t delivered=0;
        std::thread driver([&]{delivered=display.completed();});
        bool deferred=display.deferIfBusy(5);
        driver.join();
        check(delivered==(deferred?5:0),"lost or spurious completion wakeup");
        check(display.takeReady(5)==deferred && !display.takeReady(5),"queued retry not unique");
        check(display.completed()==0 && display.idle(),"could not drain display");
    }
    std::cout<<"PASS busy display, coalescing and 128 concurrent completion handoffs\n";
    return 0;
}catch(const std::exception& ex){
    std::cerr<<ex.what()<<std::endl;
    return 1;
}
