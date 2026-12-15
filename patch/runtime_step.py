"""Archipelago hooks in the generated runtime (run by CMake after alon_runtime.py)."""
import sys
from pathlib import Path

from alon_runtime import replace_once

root = Path(sys.argv[1])


def edit(name, *changes):
    path = root / name
    source = path.read_text(encoding='utf-8')
    for old, new in changes:
        source = replace_once(source, old, new)
    path.write_text(source, encoding='utf-8', newline='\n')


# A hook may replace the guest function it is called from.
edit('include/recomp.h',
     ('void recomp_trace_enter(const Ctx *ctx, uint32_t addr);', 'int recomp_trace_enter(Ctx *ctx, uint32_t addr);'),
     ('#define RECOMP_ENTER(ctx, addr) recomp_trace_enter(ctx, addr)',
      '#define RECOMP_ENTER(ctx, addr) do { if (recomp_trace_enter(ctx, addr)) return; } while (0)'))
edit('src/log.cpp',
     ('extern "C" void recomp_trace_enter(const Ctx *ctx, uint32_t addr) {\n'
      '    trace[trace_pos++ % TRACE_LEN] = {addr, ctx->r[14], ctx->r[13]};\n',
      'extern "C" bool sm3dl_ap_active;\nextern "C" int sm3dl_ap_enter(Ctx *ctx, uint32_t addr);\n'
      'extern "C" int recomp_trace_enter(Ctx *ctx, uint32_t addr) {\n'
      '    trace[trace_pos++ % TRACE_LEN] = {addr, ctx->r[14], ctx->r[13]};\n'
      '    return sm3dl_ap_active ? sm3dl_ap_enter(ctx, addr) : 0;\n'))
edit('src/frontend/sdl.cpp',
     ('#include "resolution_menu.h"\n', '#include "resolution_menu.h"\n#include "archipelago.h"\n'),
     ('    ResolutionMenu resolution_menu(window, s);\n', '    ResolutionMenu resolution_menu(window, s);\n    ap::attach(window);\n'),
     ('            if (top_screen_16_by_9()) {\n                const auto flags',
      '            if (ap::event(e)) continue;\n            if (top_screen_16_by_9()) {\n                const auto flags'),
     ('    control.apply(in);\n', '    control.apply(in);\n    ap::filter_input(in);\n'),
     ('        const bool show_overlay = !message.empty() && SDL_GetTicks() < message_until;\n',
      '        const bool show_overlay = !message.empty() && SDL_GetTicks() < message_until;\n'
      '        redraw_requested |= ap::needs_redraw();\n'),
     ('        if (show_overlay) { // in logical units, over the bottom edge\n',
      '        ap::draw(renderer, layout.w, layout.h);\n'
      '        if (show_overlay) { // in logical units, over the bottom edge\n'))
edit('src/video/gpu/gpu.cpp',
     ('#include "hd_texture_pack.h"\n', '#include "hd_texture_pack.h"\n#include "archipelago.h"\n'),
     ('    texture_uploads.push_back(std::move(u));\n    costs.textures++',
      '    ap::paint(fingerprint, w, th, u.rgba);\n    texture_uploads.push_back(std::move(u));\n    costs.textures++'))
