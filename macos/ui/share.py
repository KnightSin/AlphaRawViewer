"""Compile the v3.2.0 draw routines without including the Win32/D3D headers.

The release keeps UI, window management and editing in the same translation
units. Select declarations and whole methods by name, splice only at explicit
platform boundaries. The originals are read-only. Never edit them in place.
"""
import argparse
import hashlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# SHA-256 of LF-normalized release sources. Reject drift instead of silently
# extracting a different region after a Windows source change.
RELEASE = {
    "version_badge.hpp": "3974ecd1ceecf3a5a7f285f227cd636c90ebd0076f39b9c91848d157d752d466",
    "ui.hpp": "0ca3ead9d90a9f635d72ee28a5e5ee0149c0461f171da97b299e33856a8595dc",
    "view.cpp": "7ea85ee071e53eefad8e53dc5dd310c1b7c13cd58a7acee8253528d6e45971f4",
    "workspace.hpp": "70e4372053ddb4df5845d6bc8917c00ea88479b520aab980fe5f94b7c525916e",
    "color.cpp": "55723cca269d91c8e65b8ac128dc1d9a5d23ca74d0d87c6cb8758b954af8fa9c",
    "color.hpp": "3a43a270474c53ccc8acda14b35801a59fe78b70dbbbdcd6c933056222399ddf",
    "graphics.hpp": "09bf5c9e8d3437bbfe4e33f3bcfb3672461dd213c18cc9af377dc11f9e900920",
    "region_ui.cpp": "ea455bfc3d48625810d7aece9af9612c305f84b8ca218bc57eb3ea100b8ac212",
    "collection.cpp": "b135df0dc2d75b28128e40bd6777903ad74b767e10cec6de12385200c6e6ed71",
    "sidebar.cpp": "a260e9d8451cbd14d4be57ca5784280d6cfa554c4029f41d0fccfa20adbf52b1",
    "icons.cpp": "a236b86e7aa15a483cad6e26dfc0218f698b1d7c7c97f0342209eaf528f43294",
}


def extract():
    stock = {}
    for name, expected in RELEASE.items():
        source = (ROOT / "src" / name).read_text(encoding="utf-8")
        if hashlib.sha256(source.encode()).hexdigest() != expected:
            raise ValueError(f"src/{name} differs from Windows v3.2.0")
        stock[name] = source

    def section(name, start, stop):
        source = stock[name]
        at = source.index(start)
        line = source.count("\n", 0, at) + 1
        return f'#line {line} "src/{name}"\n' + source[at:source.index(stop, at)].rstrip() + "\n"

    def method(name, signature):
        return section(name, signature, "\n}") + "}\n"

    def splice(source, start, end, hook):
        a = source.index(start)
        return source[:a] + hook + source[source.index(end, a):]

    def change(source, before, after):
        if source.count(before) != 1:
            raise ValueError(f"unexpected occurrence count for {before!r}")
        return source.replace(before, after)

    types = (section("graphics.hpp", "enum class Align", "void verify(")
             + section("workspace.hpp", "enum class Command", "// The image on screen")
             + section("ui.hpp", "namespace theme {", "class PhotoView"))
    projection = section("view.cpp", "    auto project=[&](Box r,Aspect source)->Box{",
                         "    l.image=project(")
    draw = [method("view.cpp", "void Layout::arrange(")]
    # The AppKit caption already owns close/minimize/zoom. Keep their reserved
    # width and let the host supply application commands in those slots.
    header = method("view.cpp", "void PhotoView::header(")
    header = splice(header, "    if(!fullscreen)", "    end-=28;button", "    end=windowTools(r,y);\n")
    header = header.replace("folder.native()", "pathText(folder)")
    draw.extend([method("view.cpp", "void PhotoView::segmentedPair("), header])
    draw.extend([method("icons.cpp", "void PhotoView::" + name + "(")
                 for name in ("icon", "hit", "keycap")])
    button = method("icons.cpp", "void PhotoView::button(")
    draw.append(change(button, "    hit(r,a,tip,enabled);",
                       "    enabled=enabled && available(a);\n    hit(r,a,tip,enabled);"))
    draw.append(section("region_ui.cpp", "constexpr Ink track", "constexpr std::array"))
    draw.append(method("region_ui.cpp", "void PhotoView::toggleSwitch("))
    # Share the filename, mode, index, flags, stars and label. The crop editor
    # and its XMP write path are not part of this host.
    hud = method("region_ui.cpp", "void PhotoView::regionControls(")
    hud = splice(hud, "    auto& option=", "    auto p=m.display();",
                 "    bool stacked=false;\n    float end=previewTools(r);\n")
    draw.append(hud)
    draw.append(section("version_badge.hpp", "inline constexpr float versionWidth", "} // namespace"))
    welcome = method("view.cpp", "void PhotoView::empty(")
    welcome = splice(welcome, "    button({x,y,w,36},{m.scanning?", "    y+=47;\n    if(recent)",
                     "    welcomeActions({x,y,w,36});\n")
    draw.append(welcome.replace("path.native()", "pathText(path)"))
    draw.extend([method("view.cpp", "Box Layout::region("),
                 method("view.cpp", "Box PhotoView::focusFrame("),
                 method("view.cpp", "void PhotoView::drawFocus(")])
    split = method("view.cpp", "void PhotoView::splitOverlay(")
    draw.append(change(split, "        if(picture)drawFocus(focusFrame(other),r,p);",
                       "        // The Metal surface owns the photograph and its overlays."))
    # Keep the original tile layout, captions, marks and frames. Supply oriented
    # thumbnails directly. Stack membership is not yet available on this host.
    tile = method("collection.cpp", "void PhotoView::tile(")
    tile = splice(tile, "    auto stack=m.stack(pos);", "    bool picked=", "")
    tile = splice(tile, "    if(stack &&", "    g().fill(r,control", "")
    tile = splice(tile, "    if(stack){", "    if(picked&&!paired)", "")
    tile = splice(tile, "        auto map=m.projection", "        if(draw.h*ratio",
                  "        float ratio=float(thumbnail->w)/thumbnail->h;\n")
    tile = change(tile, "g().thumb(*thumbnail,draw,mark.flag<0?.44f:1.f,map);",
                  "g().thumb(thumbnail,draw,mark.flag<0?.44f:1.f);")
    draw.extend([tile, method("collection.cpp", "void PhotoView::filmstrip(")])
    bar = method("collection.cpp", "void PhotoView::filterBar(")
    bar = splice(bar, "        auto label=w<80?", "    }\n    if(m.state.grid",
                 "        pauseButton({end,y,w-3,23});\n")
    bar = splice(bar, "    auto input=Box", "    if(!f.query.empty()){",
                 "    // The native field owns editing, IME, selection and clear.\n")
    draw.append(bar)
    # Retain the stock undo group. The save/scan status must describe the real
    # macOS queue and failures, not the Windows catalog.
    draw.append(section("collection.cpp", "void PhotoView::footer(", "    float leftWidth=")
                + "    status(r,edge);\n}\n")
    draw.append(section("sidebar.cpp", "constexpr std::array<Ink,4>", "\n}"))
    for name in ("sidebar", "plot", "infoPanel", "markPanel", "tonePanel", "metaPanel"):
        body = method("sidebar.cpp", "void PhotoView::" + name + "(")
        if name == "markPanel":
            body = change(body, "bool enabled=m.raw()&&!locked&&!m.deselected();",
                          "bool enabled=m.editable();")
        draw.append(body)

    # std::filesystem uses UTF-8 bytes on Darwin, UTF-16 code units on Windows.
    body = "\n".join(draw)
    for path in ("p->path.filename()", "p->path.stem()", "p->path"):
        body = body.replace(path + ".native()", f"pathText({path})")
    if ".native()" in body:
        raise ValueError("unhandled platform-specific string")
    colors = change(stock["color.cpp"], "path.extension().native()", "pathText(path.extension())")
    colors = '#include "ui/decimal.hpp"\n' + change(colors, "std::from_chars(", "desktop::parseNumber(")
    return {"release_types.inc": types, "release_draw.inc": body, "release_color.cpp": colors,
            "release_projection.inc": projection}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    for filename, code in extract().items():
        print(f"v3.2.0 {filename}  {len(code.splitlines())} lines")
        if args.out:
            dest = args.out.resolve()
            if dest == ROOT or (ROOT / "src") in (dest, *dest.parents):
                raise ValueError("use a dedicated build directory")
            dest.mkdir(parents=True, exist_ok=True)
            target = dest / filename
            if not target.exists() or target.read_text(encoding="utf-8") != code:
                target.write_text(code, encoding="utf-8")
