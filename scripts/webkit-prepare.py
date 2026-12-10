#!/usr/bin/env python3
"""XenonWeb: WPE WebKit 2.54.2's sources as OrbisWeb has them, then the Xbox 360's changes.

    webkit-prepare.py <WebKit source tree> <orbisweb/patches/webkit> <port/patches/webkit>

1. OrbisWeb's patches, every one, in order (git apply).
2. OrbisWeb's PS4 changes are behind `defined(__ORBIS__)` (the PS4 compiler's) and the CMake option
   WISP_PS4. Those that are WebKit behaviour (one web process for every page, CPU rendering's frame
   path, memory release, Web Audio, the load log, ...) are turned on for XenonWeb too: in the files listed
   in ENABLED, `defined(__ORBIS__)` becomes `(defined(__ORBIS__) || defined(XENONWEB))`. The ones that call
   the PS4's kernel or its memory pools (wtf/ps4, bmalloc, WebAssembly, the JIT, ANGLE, IPC on the PS4's
   sockets, files read instead of mapped) stay the PS4's.
3. The few lines the Xbox 360 needs on top (FIXES below), then port/patches/webkit/*.patch.
"""
import glob
import os
import subprocess
import sys

SRC, ORBIS_PATCHES, XENON_PATCHES = sys.argv[1:4]

# Files whose __ORBIS__ gates XenonWeb takes (with the OrbisWeb patch that added them)
ENABLED = [
    "Source/WebKit/UIProcess/Launcher/glib/ProcessLauncherGLib.cpp",          # 0001 the app starts the processes
    "Source/WebKit/WPEPlatform/wpe/WPEProcessManager.cpp",                    # 0009
    "Source/WebKit/UIProcess/API/glib/WebKitSettings.cpp",                    # 0005, 0018 CPU rendering on request
    "Source/WebKit/UIProcess/API/glib/WebKitWebContext.cpp",                  # 0006 one web process for every page
    "Source/WebCore/platform/graphics/egl/PlatformDisplaySurfaceless.cpp",    # 0008 no EGL: CPU rendering goes on
    "Source/WebKit/WebProcess/glib/WebProcessGLib.cpp",                       # 0008
    "Source/WTF/wtf/Threading.cpp",                                           # 0012, 0015 thread stacks
    "Source/WebKit/WebProcess/WebPage/CoordinatedGraphics/AcceleratedSurface.h",    # 0012, 0018, 0026, 0053
    "Source/WebKit/WebProcess/WebPage/CoordinatedGraphics/AcceleratedSurface.cpp",  # 0018, 0053 frames
    "Source/WebCore/platform/graphics/skia/FontCustomPlatformDataSkia.cpp",   # 0013
    "Source/WebKit/WebProcess/WebPage/CoordinatedGraphics/DrawingAreaCoordinatedGraphicsGLib.cpp",  # 0013
    "Source/WebKit/WebProcess/WebPage/CoordinatedGraphics/NonCompositedFrameRenderer.cpp",  # 0014, 0018
    "Source/WebKit/WebProcess/WebPage/CoordinatedGraphics/NonCompositedFrameRenderer.h",    # 0018
    "Source/WTF/wtf/ParallelHelperPool.cpp",                                  # 0017 collector threads
    "Source/WebKit/UIProcess/wpe/AcceleratedBackingStore.cpp",                # 0018, 0026
    "Source/WebKit/UIProcess/wpe/AcceleratedBackingStore.h",                  # 0026
    "Source/WebCore/page/NavigatorBase.cpp",                                  # 0020 navigator.platform
    "Source/WebKit/UIProcess/WebPageProxy.cpp",                               # 0023 every page in one process
    "Source/WebKit/UIProcess/WebProcessPool.cpp",                             # 0023
    "Source/WebCore/dom/Document.cpp",                                        # 0024 view transitions
    "Source/WebKit/WebProcess/WebProcess.cpp",                                # 0025, 0052 memory release
    "Source/WebCore/page/MemoryRelease.cpp",                                  # 0052
    "Source/WebCore/page/MemoryRelease.h",                                    # 0052
    "Source/WebCore/loader/CrossOriginEmbedderPolicy.cpp",                    # 0037
    "Source/WebCore/loader/SubresourceLoader.cpp",                            # 0038 the load log
    "Source/WebKit/NetworkProcess/NetworkResourceLoader.cpp",                 # 0041
    "Source/JavaScriptCore/runtime/WaiterListManager.cpp",                    # 0043, 0046
    "Source/WebKit/UIProcess/WebsiteData/WebsiteDataStoreConfiguration.cpp",  # 0045
    "Source/WebCore/Modules/webaudio/AsyncAudioDecoder.cpp",                  # 0048 Web Audio
    "Source/WebCore/platform/audio/gstreamer/AudioFileReaderGStreamer.cpp",   # 0048
    "Source/WebCore/Modules/webaudio/BaseAudioContext.cpp",                   # 0049
    "Source/WTF/wtf/posix/ThreadingPOSIX.cpp",                                # 0050 thread names
    "Source/WebKit/WebProcess/WebPage/CoordinatedGraphics/ThreadedCompositor.cpp",  # 0050 frame counters
    "Source/WebKit/WebProcess/WebPage/WebPage.cpp",                           # 0050
]

# (file, text, replacement): each must match exactly once
FIXES = [
    # 0004: WPEProcessManager built for XenonWeb as for the PS4 (OrbisWeb's UI starts WebKit's processes)
    ("Source/cmake/OptionsWPE.cmake",
     "    if (WISP_PS4)\n        # PS4 (Wisp): the app starts WebKit's processes as PS4 local processes (WPEProcessManager)",
     "    if (WISP_PS4 OR XENONWEB)\n        # PS4 (Wisp): the app starts WebKit's processes as PS4 local processes (WPEProcessManager)"),
    ("Source/WebKit/WPEPlatform/CMakeLists.txt",
     "if (WISP_PS4)\n    # PS4 (Wisp): the app starts WebKit's processes as PS4 local processes",
     "if (WISP_PS4 OR XENONWEB)\n    # PS4 (Wisp): the app starts WebKit's processes as PS4 local processes"),
    # Skia on the big-endian Xenon: pixels stay 32-bit values 0xAARRGGBB, as Skia computes them on a
    # little-endian processor (its pipelines read and write whole 32-bit words), so N32 is "BGRA" by value.
    # OrbisWeb's UI reads WebKit's frames the same way, and the screen byte-swaps them (port/compat).
    ("Source/ThirdParty/skia/include/core/SkColorType.h",
     "#else\n    #error \"SK_*32_SHIFT values must correspond to BGRA or RGBA byte order\"",
     "#elif defined(SK_CPU_BENDIAN) && defined(XENONWEB)\n"
     "    kN32_SkColorType          = kBGRA_8888_SkColorType,//!< XenonWeb: 0xAARRGGBB values on big-endian\n\n"
     "#else\n    #error \"SK_*32_SHIFT values must correspond to BGRA or RGBA byte order\""),
]

# Appended to files (the PS4 has these in wtf/ps4, which XenonWeb does not build)
APPENDS = [
    ("Source/WebCore/page/MemoryRelease.cpp",
     "\n#if defined(XENONWEB)\n"
     "// XenonWeb: the PS4's page memory figure (WTF/wtf/ps4/OSAllocatorPS4.cpp) has no equal on Linux\n"
     "extern \"C\" __attribute__((weak)) size_t wtf_ps4_page_memory(size_t* held)\n"
     "{\n    if (held)\n        *held = 0;\n    return 0;\n}\n#endif\n"),
    ("Source/WebKit/WebProcess/WebPage/WebPage.cpp",
     "\n#if defined(XENONWEB)\n"
     "// XenonWeb: the frame counters OrbisWeb's memory log reads (on the PS4 in WTF/wtf/ps4/MemoryPS4.cpp)\n"
     "extern \"C\" __attribute__((visibility(\"default\"))) unsigned long long wisp_frame_counters[8] = { };\n#endif\n"),
]


def run(*args):
    subprocess.run(args, cwd=SRC, check=True)


def main():
    marker = os.path.join(SRC, ".xenonweb-prepared")
    if os.path.exists(marker):
        print("webkit-prepare: already prepared")
        return
    patches = sorted(glob.glob(os.path.join(ORBIS_PATCHES, "*.patch")))
    for p in patches:
        run("git", "apply", "--whitespace=nowarn", p)
    print(f"webkit-prepare: {len(patches)} OrbisWeb patches applied")
    gate, xenon_gate = "defined(__ORBIS__)", "(defined(__ORBIS__) || defined(XENONWEB))"
    for rel in ENABLED:
        path = os.path.join(SRC, rel)
        text = open(path, encoding="utf-8").read()
        if gate not in text:
            sys.exit(f"webkit-prepare: no __ORBIS__ gate in {rel}")
        open(path, "w", encoding="utf-8").write(text.replace(gate, xenon_gate))
    print(f"webkit-prepare: OrbisWeb's changes on for XenonWeb in {len(ENABLED)} files")
    for rel, old, new in FIXES:
        path = os.path.join(SRC, rel)
        text = open(path, encoding="utf-8").read()
        if text.count(old) != 1:
            sys.exit(f"webkit-prepare: {rel}: the text to change is there {text.count(old)} times")
        open(path, "w", encoding="utf-8").write(text.replace(old, new))
    for rel, addition in APPENDS:
        with open(os.path.join(SRC, rel), "a", encoding="utf-8") as f:
            f.write(addition)
    xenon = sorted(glob.glob(os.path.join(XENON_PATCHES, "*.patch")))
    for p in xenon:
        run("git", "apply", "--whitespace=nowarn", p)
    print(f"webkit-prepare: {len(FIXES) + len(APPENDS)} fixes and {len(xenon)} XenonWeb patches")
    open(marker, "w").write("prepared\n")


main()
