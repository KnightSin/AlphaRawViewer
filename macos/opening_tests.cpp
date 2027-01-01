#include "opening.hpp"
#include "display_queue.hpp"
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
    alpha::DisplayQueue<int> display;
    check(display.idle() && !display.deferIfBusy(1),"first frame incorrectly deferred");
    display.submitted();
    check(!display.idle() && !display.deferIfBusy(2),"second drawable unavailable");
    display.submitted();
    check(display.deferIfBusy(3) && display.deferIfBusy(4),"missing deferral");
    check(display.completed()==4 && !display.idle(),"stale selection or missed retry");
    check(display.completed()==0 && display.idle(),"duplicate retry");
    for(int n=0;n<128;++n){
        display.submitted();
        display.submitted();
        int delivered=0;
        std::thread driver([&]{delivered=display.completed();});
        bool deferred=display.deferIfBusy(5);
        driver.join();
        check(delivered==(deferred?5:0),"lost or spurious completion wakeup");
        check(display.completed()==0 && display.idle(),"could not drain display");
    }
    std::cout<<"PASS busy display, coalescing and 128 concurrent completion handoffs\n";
    return 0;
}catch(const std::exception& ex){
    std::cerr<<ex.what()<<std::endl;
    return 1;
}
