# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# An emscripten port with no library, passed to every Wasm link (WasmToolChain.cs). It sets CAN_ADDRESS_2GB for a wasm64
# link lowered to 32-bit memory (-sMEMORY64=2) with a maximum heap over 2 GB, which emscripten sets only for wasm32 and a
# link cannot pass. Without it the glue indexes heap views with a signed shift and addresses at 2 GB or more go negative.
#
# Rule for JS that reaches the heap: pass addresses as Number (double, or Number(BigInt)) and divide rather than >> them;
# the unsigning pass makes every heap index `ptr >>> 0`, which throws for a BigInt.
# LEGACY_GL_EMULATION and MAIN_MODULE test the flag before MEMORY64, so those links fail here. When the emsdk sets the flag
# for every MEMORY64 other than 1, this port does nothing and can go.

TWO_GIB = 2 * 1024 * 1024 * 1024


def get(ports, settings, shared):
    return []


def clear(ports, settings, shared):
    pass


def show():
    return 'unsigned_heap_offsets: 2 GB heap addressing for lowered Memory64 links (no library)'


def linker_setup(ports, settings):
    # Public settings first: only a lowered link with a maximum heap over 2 GB reads the internal flag or loads diagnostics
    if settings.MEMORY64 != 2 or settings.MAXIMUM_MEMORY <= TWO_GIB:
        return
    if getattr(settings, 'CAN_ADDRESS_2GB', 0):
        return
    for name in ('LEGACY_GL_EMULATION', 'MAIN_MODULE'):
        if getattr(settings, name, 0):
            from tools import diagnostics
            diagnostics.error(f'unsigned_heap_offsets: -s{name} is not supported with a lowered Memory64 maximum heap '
                              'over 2 GB (emscripten tests CAN_ADDRESS_2GB before MEMORY64 there)')
    settings.CAN_ADDRESS_2GB = 1
    # Rounded up to whole MB, so a maximum just over 2 GB never prints as 2048 MB
    print(f'unsigned_heap_offsets: 2 GB heap addressing on (lowered Memory64, maximum heap '
          f'{-(-settings.MAXIMUM_MEMORY // (1024 * 1024))} MB)')
