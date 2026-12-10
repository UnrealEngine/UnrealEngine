# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Fallback for Windows folder-mounted volumes not registered with Mount Manager
# (e.g. EpicVFS <= 0.48.0.0 creates an IO_REPARSE_TAG_MOUNT_POINT without
# sending IOCTL_MOUNTMGR_VOLUME_MOUNT_POINT_CREATED). Without registration,
# GetFinalPathNameByHandleW(..., VOLUME_NAME_DOS) fails with WinError 3, so
# ntpath.realpath() / Path.resolve() raises under strict=True or strips '\\?\'
# from the os.readlink() fallback and returns an invalid 'Volume{...}\...' path.
# Always tries the original realpath() first; only falls back on failure.

import os

_installed = False

#-------------------------------------------------------------------------------
def install():
    global _installed
    if _installed or os.name != "nt":
        return
    _installed = True

    import nt
    import ntpath

    orig_realpath = ntpath.realpath
    vol_str = ("Volume{", "\\\\?\\Volume{")
    vol_bytes = (b"Volume{", b"\\\\?\\Volume{")
    k32_api = None

    def get_k32():
        nonlocal k32_api
        api = k32_api
        if api is None:
            import ctypes
            # Use a private WinDLL instance so argtypes/restype never collide
            # with other callers using the global ctypes.windll.kernel32.
            k32 = ctypes.WinDLL("kernel32", use_last_error=False)
            create_file = k32.CreateFileW
            create_file.argtypes = (
                ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p,
                ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p,
            )
            create_file.restype = ctypes.c_void_p
            final_path = k32.GetFinalPathNameByHandleW
            final_path.argtypes = (
                ctypes.c_void_p, ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32,
            )
            final_path.restype = ctypes.c_uint32
            vol_name = k32.GetVolumeNameForVolumeMountPointW
            vol_name.argtypes = (ctypes.c_wchar_p, ctypes.c_wchar_p, ctypes.c_uint32)
            vol_name.restype = ctypes.c_int
            close_handle = k32.CloseHandle
            close_handle.argtypes = (ctypes.c_void_p,)
            close_handle.restype = ctypes.c_int
            api = (
                ctypes.create_unicode_buffer,
                create_file,
                final_path,
                vol_name,
                close_handle,
                ctypes.c_void_p(-1).value,
            )
            k32_api = api
        return api

    def resolve_existing(abs_str):
        make_buf, create_file, final_path, vol_name, close_handle, invalid = get_k32()
        open_path = "\\\\?\\" + abs_str if len(abs_str) >= 248 and not abs_str.startswith("\\\\") else abs_str
        h = create_file(open_path, 0, 7, None, 3, 0x02000000, None) # FILE_FLAG_BACKUP_SEMANTICS
        if not h or h == invalid:
            return None
        try:
            buf = make_buf(1024)
            n = final_path(h, buf, 1024, 0x1) # VOLUME_NAME_GUID
            if n >= 1024:
                buf = make_buf(n + 1)
                n = final_path(h, buf, n + 1, 0x1)
            if not n:
                return abs_str
            guid_path = buf.value
        finally:
            close_handle(h)

        try:
            vol_root = nt._getvolumepathname(abs_str)
        except OSError:
            return abs_str

        vol_root_slash = vol_root if vol_root.endswith("\\") else vol_root + "\\"
        vol_buf = make_buf(128)
        if not vol_name(vol_root_slash, vol_buf, 128):
            return abs_str

        # Only splice the canonical inner path onto mount_root if both belong
        # to the same volume (avoids fabricating a wrong path for cross-volume links).
        mount_guid = vol_buf.value
        if not guid_path[:len(mount_guid)].lower() == mount_guid.lower():
            return abs_str

        rel = guid_path[len(mount_guid):].lstrip("\\")
        mount_root = vol_root_slash.rstrip("\\")
        parent, leaf = ntpath.split(mount_root)
        if parent and leaf:
            try:
                canon_parent = orig_realpath(parent)
                if not canon_parent.startswith(vol_str):
                    mount_root = ntpath.join(canon_parent, leaf)
            except OSError:
                pass
        return ntpath.join(mount_root, rel) if rel else mount_root

    def fallback(path, require_exists):
        raw = os.fspath(path)
        is_bytes = isinstance(raw, bytes)
        abs_str = ntpath.abspath(os.fsdecode(raw))

        resolved = resolve_existing(abs_str)
        if resolved is None:
            if os.path.exists(abs_str):
                resolved = abs_str
            elif require_exists:
                return None
            else:
                cur, tail = abs_str, []
                while True:
                    parent, leaf = ntpath.split(cur)
                    if not leaf or parent == cur:
                        resolved = abs_str
                        break
                    tail.append(leaf)
                    cur = parent
                    base = resolve_existing(cur)
                    if base is not None:
                        resolved = ntpath.join(base, *reversed(tail))
                        break

        return os.fsencode(resolved) if is_bytes else resolved

    def fixed_realpath(path, *, strict=False):
        try:
            res = orig_realpath(path, strict=strict)
        except OSError as ex:
            winerr = getattr(ex, "winerror", None)
            if winerr == 3 or (winerr == 4390 and strict is not True):
                recovered = fallback(path, strict is True)
                if recovered is not None:
                    return recovered
            raise

        prefixes = vol_str if isinstance(res, str) else vol_bytes
        if res.startswith(prefixes):
            raw = os.fspath(path)
            orig = os.fsdecode(raw) if isinstance(res, str) else os.fsencode(raw)
            if not orig.startswith(prefixes):
                recovered = fallback(path, strict is True)
                if recovered is not None:
                    return recovered
        return res

    ntpath.realpath = fixed_realpath
    os.path.realpath = fixed_realpath
