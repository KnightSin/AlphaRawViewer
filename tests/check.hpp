#pragma once
#include "core.hpp"
#include <iostream>

namespace test {
using namespace c2;
inline int passes=0;
inline void require(bool ok,const char* msg,int line) {
    if(!ok) throw Problem(std::format("Check failed on line {}: {}",line,msg));
    ++passes;
}
#define CHECK(...) ::test::require(bool(__VA_ARGS__),#__VA_ARGS__,__LINE__)
template<class Function> void rejected(Function f){
    bool failed=false;
    try {f();} catch(const Problem&) {failed=true;}
    CHECK(failed);
}
} // namespace test
