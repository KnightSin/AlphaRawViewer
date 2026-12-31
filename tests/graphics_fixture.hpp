#pragma once
#include "graphics.hpp"

namespace c2 {
struct GraphicsFixture {
    static void limit(Graphics& g,size_t bytes){g.limit_=bytes;}
    static bool cached(const Graphics& g,const Frame& f){return g.images_.contains(f.serial);}
    static bool background(const Graphics& g){return bool(g.uploads_);}
    static size_t staging(const Graphics& g){return g.stagingBytes();}
    static auto view(Graphics& g,const Frame& f){return g.images_.at(f.serial).view;}
    static size_t thumbs(const Graphics& g){return g.thumbs_.size();}
    static void verifyState(const Graphics& g){
        size_t used=0;
        auto inspect=[&](const auto& bucket,bool detail){
            size_t n=0;
            for(auto it=bucket.lru.begin();it!=bucket.lru.end();++it){
                const auto& surface=g.images_.at(*it);
                if(surface.position!=it || !surface.view || surface.detail!=detail)
                    throw Problem("corrupt GPU texture cache state");
                n+=surface.bytes;
            }
            if(n!=bucket.bytes)throw Problem("GPU texture bucket byte mismatch");
            used+=n;
        };
        inspect(g.details_,true);
        inspect(g.previews_,false);
        if(used!=g.gpuBytes() || g.images_.size()!=g.details_.lru.size()+g.previews_.lru.size())
            throw Problem("GPU texture accounting mismatch");
        if(g.thumbs_.size()!=g.recency_.size())
            throw Problem("GPU thumbnail recency mismatch");
        for(auto it=g.recency_.begin();it!=g.recency_.end();++it){
            const auto& s=g.thumbs_.at(*it);
            if(s.position!=it || !s.bitmap)throw Problem("corrupt GPU thumbnail cache state");
        }
    }
};
}
