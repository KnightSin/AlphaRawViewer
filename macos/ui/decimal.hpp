#pragma once
#include <charconv>
#include <string>
#include <cerrno>
#include <cmath>
#ifdef __APPLE__
#include <xlocale.h>
#endif

namespace desktop {
// Xcode 16's libc++ only exposes integer from_chars. Keep the release
// grammar (decimal, no whitespace, no locale-dependent decimal separator).
template<class T>
std::from_chars_result parseNumber(const char* first,const char* last,T& value){
#ifdef __APPLE__
    if constexpr(std::is_floating_point_v<T>){
        struct Numeric {
            locale_t c=newlocale(LC_NUMERIC_MASK,"C",nullptr);
            ~Numeric(){if(c)freelocale(c);}
        };
        static const Numeric locale;
        auto invalid=std::from_chars_result{first,std::errc::invalid_argument};
        if(!locale.c || first==last || *first=='+' || *first<=' ')return invalid;
        std::string text(first,last);
        if(text.find_first_not_of("0123456789eE+-.")!=std::string::npos)return invalid;
        char* end=nullptr;
        errno=0;
        float n=strtof_l(text.c_str(),&end,locale.c);
        if(end!=text.c_str()+text.size() || !std::isfinite(n) || (errno==ERANGE && !n))return invalid;
        value=n;
        return {last,{}};
    }else
#endif
    return std::from_chars(first,last,value);
}
} // namespace desktop
