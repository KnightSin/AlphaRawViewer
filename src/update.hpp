#pragma once
#include "core.hpp"

namespace c2::update {
enum class Mode { Portable, Installer };
struct Package {
    std::wstring name;
    size_t size=0;
    std::string sha256;
};
struct Release {
    std::string version,document;
    std::wstring notes;
    Package portable,installer;
    const Package& package(Mode mode) const {return mode==Mode::Installer?installer:portable;}
};
struct Preferences {
    bool automatic=true;
    int64_t last=0;
    std::string skipped;
    bool due(int64_t now) const {return automatic&&(last<=0||now<last||now-last>=86400);}
};
Preferences load(const fs::path& data);
bool save(const fs::path& data,const Preferences&);
const char* current();
bool newer(std::string_view candidate,std::string_view installed);
Mode modeAt(const fs::path& dir,const fs::path& registered);
Mode mode();
std::string hash(std::string_view bytes);
Release parse(std::string document);
Release check();
void verify(const Package&,std::string_view bytes);
fs::path download(const Release&,Mode,const Cancel& cancel,std::atomic<int>& percent);
void launch(const fs::path& work,Mode);
void applyPortable(DWORD parent,const fs::path& target);
void replacePortable(const fs::path& source,const fs::path& target,const fs::path& backup);
} // namespace c2::update
