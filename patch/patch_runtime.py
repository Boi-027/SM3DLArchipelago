"""Add the Archipelago client to a working copy of the 3D Land Recompiled source. Usage: patch_runtime.py SOURCE"""
import shutil
import sys
from pathlib import Path


def edit(path, *changes):
    source = path.read_text(encoding='utf-8')
    for old, new in changes:
        if source.count(old) != 1:
            raise SystemExit(f'{path.name}: expected exactly one match, found {source.count(old)}:\n{old}\n'
                             'This recompiled version changed; the Archipelago patch needs an update.')
        source = source.replace(old, new)
    path.write_text(source, encoding='utf-8', newline='\n')


root = Path(sys.argv[1])
here = Path(__file__).resolve().parent
for file in (here.parent / 'client').iterdir():
    shutil.copy2(file, root / 'src' / file.name)

# The runtime is regenerated from upstream by CMake, so its edits go in a step after alon_runtime.py.
(root / 'tools' / 'archipelago_runtime.py').write_text((here / 'runtime_step.py').read_text(encoding='utf-8'),
                                                       encoding='utf-8', newline='\n')
edit(root / 'CMakeLists.txt',
     ('''            "${UPSTREAM}/clockwork-master/runtime" "${RUNTIME}"
    COMMAND_ERROR_IS_FATAL ANY
)''', '''            "${UPSTREAM}/clockwork-master/runtime" "${RUNTIME}"
    COMMAND_ERROR_IS_FATAL ANY
)
execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/archipelago_runtime.py" "${RUNTIME}"
    COMMAND_ERROR_IS_FATAL ANY
)'''),
     ('tools/prepare_runtime.py tools/alon_runtime.py', 'tools/prepare_runtime.py tools/archipelago_runtime.py tools/alon_runtime.py'),
     ('add_executable(SuperMario3DLand src/main.cpp', 'add_executable(SuperMario3DLand src/main.cpp src/archipelago.cpp'),
     ('PRIVATE ws2_32 bcrypt ole32 windowscodecs)', 'PRIVATE ws2_32 bcrypt ole32 windowscodecs winhttp gdi32)'))

edit(root / 'src' / 'main.cpp',
     ('#include "dump.h"\n', '#include "archipelago.h"\n#include "dump.h"\n'),
     ('    open_dump(image);\n', '    open_dump(image);\n    if (const char *base = SDL_GetBasePath())\n'
      '        dump().apply_romfs_mod(std::filesystem::u8path(base) / "archipelago"); // the Star Medal model\n'),
     ('    log_cfg::init();\n    if (verify)', '    if (!verify) ap::startup();\n    log_cfg::init();\n    if (verify)'))

popup = '''        ap_ = CreatePopupMenu();
        if (!ap_ || !AppendMenuW(bar_, MF_POPUP, reinterpret_cast<UINT_PTR>(ap_), ap::menu_label(ap::MenuItems))) {
            if (ap_) DestroyMenu(ap_);
            DestroyMenu(bar_);
            bar_ = nullptr;
            return;
        }
        for (int i = 0; i < ap::MenuItems; ++i) AppendMenuW(ap_, MF_STRING, first_ap + i, ap::menu_label(i));
'''
edit(root / 'src' / 'resolution_menu.h',
     ('#include "frontend/settings.h"\n', '#include "archipelago.h"\n#include "frontend/settings.h"\n'),
     ('        if (!AppendMenuW(choices_, MF_STRING, first_command, scale_labels[0]) ||',
      popup + '        if (!AppendMenuW(choices_, MF_STRING, first_command, scale_labels[0]) ||'),
     ('        for (UINT i = 0; i < 4; ++i) {\n            title.fMask |= MIIM_ID;',
      '        for (UINT i = 0; i < 5; ++i) {\n            title.fMask |= MIIM_ID;'),
     ('        for (UINT i = 0; i < 2; ++i) SetMenuItemInfoW(fps_, i, TRUE, &title);\n',
      '        for (UINT i = 0; i < 2; ++i) SetMenuItemInfoW(fps_, i, TRUE, &title);\n'
      '        for (UINT i = 0; i < ap::MenuItems; ++i) SetMenuItemInfoW(ap_, i, TRUE, &title);\n'),
     ('    static constexpr UINT first_fps = 0x5140;\n',
      '    static constexpr UINT first_fps = 0x5140;\n    static constexpr UINT first_ap = 0x5150;\n'),
     ('    static bool is_choice(UINT item) {\n',
      '    static bool is_ap(UINT item) { return item >= first_ap && item < first_ap + ap::MenuItems; }\n'
      '    static bool is_choice(UINT item) {\n'),
     ('item == layout_command || is_hd(item) || is_fps(item);', 'item == layout_command || is_hd(item) || is_fps(item) || is_ap(item);'),
     ('        if (item == first_title + 2) return L"&HD";\n',
      '        if (is_ap(item)) return ap::menu_label(int(item - first_ap));\n'
      '        if (item == first_title + 4) return ap::menu_label(ap::MenuItems);\n'
      '        if (item == first_title + 2) return L"&HD";\n'),
     ('        CheckMenuItem(aspects_, layout_command,\n',
      '        for (int i = 0; i < ap::MenuItems; ++i)\n'
      '            CheckMenuItem(ap_, first_ap + i, MF_BYCOMMAND | (ap::menu_checked(i) ? MF_CHECKED : MF_UNCHECKED));\n'
      '        CheckMenuItem(aspects_, layout_command,\n'),
     ('                for (UINT i = 0; i < 4; ++i) {\n                    const wchar_t *label',
      '                for (UINT i = 0; i < 5; ++i) {\n                    const wchar_t *label'),
     ('            if (is_fps(command)) {\n',
      '            if (is_ap(command)) {\n                ap::menu_command(int(command - first_ap));\n                return 0;\n            }\n'
      '            if (is_fps(command)) {\n'),
     ('    HMENU fps_ = nullptr;\n', '    HMENU fps_ = nullptr;\n    HMENU ap_ = nullptr;\n'))
print('Archipelago client added to', root)
