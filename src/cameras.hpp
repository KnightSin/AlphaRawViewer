#pragma once
#include "core.hpp"
#include <libraw/libraw.h>

namespace c2 {
inline int openRawFile(libraw_data_t* raw,const fs::path& path) {
#ifdef _WIN32
    return libraw_open_wfile(raw,extendedPath(path).c_str());
#else
    return libraw_open_file(raw,path.c_str());
#endif
}

// Sony keeps the dedicated bounded TIFF reader. Other containers are opened
// by LibRaw for metadata only. JPEG pixels still go through the shared decoder.
void readCamera(const fs::path& path,const Input& file,Meta& meta);
void validateCamera(const libraw_data_t& data,const Meta& meta);
unsigned cameraCrop(const libraw_image_sizes_t& sizes,int width,int height);
void readCameraFocus(Meta& meta,const libraw_afinfo_item_t& af);
} // namespace c2
