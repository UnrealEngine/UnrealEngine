// Copyright Epic Games, Inc. All Rights Reserved.
//
// glibc-static detour bridge contract. Patcher locates g_glibcHandlerTable by scanning for kGlibcHandlerTableMagic, then for each entry writes a 5-byte
// JMP rel32 over the libc wrapper's prologue pointing at uba_glibc_<name>, or stamps a function pointer at an ImportSlot offset. Handlers use SysV
// AMD64 directly (no asm shim). Fd tracking uses shared g_fileHandles via uba::CreateFileTableEntry/Shared_close. Unsupported libc ops abort loudly.

#pragma once

#include "UbaBase.h"

namespace uba
{
	using ::uba::u32;
	using ::uba::u64;
}

// HandlerHook: 5-byte JMP rel32 at kGlibcAliasTable[name] → blob_base + offset.
// ImportSlot:  resolve symbol `name`, stamp its 8-byte VA at blob + offset (only __errno_location).

static constexpr uba::u64 kGlibcHandlerTableMagic      = 0x5448424C47414255ULL; // 'UBAGLBHT' LE
static constexpr uba::u32 kGlibcHandlerTableMaxEntries = 64;

enum GlibcEntryKind : uba::u32
{
	GlibcEntry_HandlerHook = 0,
	GlibcEntry_ImportSlot  = 1,
};

struct GlibcHandlerEntry
{
	char       name[24];   // HandlerHook: stripped libc name (e.g. "open"). ImportSlot: exact target symbol name.
	uba::u32   offset;     // bytes from blob base (stamped post-link by Build.sh)
	uba::u32   kind;       // GlibcEntryKind
};

static_assert(sizeof(GlibcHandlerEntry) == 32, "GlibcHandlerEntry must be exactly 32 bytes");

struct GlibcHandlerTable
{
	uba::u64           magic;
	uba::u32           count;
	uba::u32           reserved;
	GlibcHandlerEntry  entries[kGlibcHandlerTableMaxEntries];
};

static_assert(sizeof(GlibcHandlerTable) == 16 + 32 * kGlibcHandlerTableMaxEntries,
	"GlibcHandlerTable must be packed: 16-byte header + 32-byte entries");

extern "C" int   uba_glibc_open(const char* path, int flags, int mode);
extern "C" int   uba_glibc_openat(int dirfd, const char* path, int flags, int mode);
extern "C" long  uba_glibc_read(int fd, void* buf, unsigned long n);
extern "C" long  uba_glibc_write(int fd, const void* buf, unsigned long n);
extern "C" int   uba_glibc_close(int fd);
extern "C" long  uba_glibc_lseek(int fd, long off, int whence);
extern "C" int   uba_glibc_fxstat(int ver, int fd, void* statbuf);
extern "C" void* uba_glibc_mmap(void* addr, unsigned long len, int prot, int flags, int fd, long off);
extern "C" int   uba_glibc_access(const char* path, int mode);
extern "C" __attribute__((noreturn)) void uba_glibc_exit(int status);

// Abort-on-reach handlers: stderr + exit_group(134). Patcher skips entries the target lacks.
// stat/lstat/fstatat ABI varies (__xstat 3-arg vs stat 2-arg); handler autodetects via ubg_looks_like_xstat_ver.
extern "C" int  uba_glibc_stat(long arg1, void* arg2, void* arg3);
extern "C" int  uba_glibc_lstat(long arg1, void* arg2, void* arg3);
extern "C" int  uba_glibc_fstatat(long arg1, long arg2, void* arg3, void* arg4, int arg5);
extern "C" __attribute__((noreturn)) void uba_glibc_statx(void);
extern "C" int  uba_glibc_unlink(const char* path);
extern "C" int  uba_glibc_unlinkat(int dirfd, const char* path, int flags);
extern "C" int  uba_glibc_rename(const char* oldpath, const char* newpath);
extern "C" int  uba_glibc_renameat(int olddirfd, const char* oldpath, int newdirfd, const char* newpath);
extern "C" int  uba_glibc_renameat2(int olddirfd, const char* oldpath, int newdirfd, const char* newpath, unsigned int flags);
extern "C" __attribute__((noreturn)) void uba_glibc_link(void);
extern "C" __attribute__((noreturn)) void uba_glibc_linkat(void);
extern "C" __attribute__((noreturn)) void uba_glibc_symlink(void);
extern "C" __attribute__((noreturn)) void uba_glibc_symlinkat(void);
extern "C" __attribute__((noreturn)) void uba_glibc_readlink(void);
extern "C" __attribute__((noreturn)) void uba_glibc_readlinkat(void);
extern "C" __attribute__((noreturn)) void uba_glibc_truncate(void);
extern "C" __attribute__((noreturn)) void uba_glibc_ftruncate(void);
extern "C" int  uba_glibc_mkdir(const char* path, unsigned int mode); // `unsigned int` avoids pulling in <sys/types.h>; ABI matches libc mode_t.
extern "C" int  uba_glibc_mkdirat(int dirfd, const char* path, unsigned int mode);
extern "C" int  uba_glibc_rmdir(const char* path);
extern "C" __attribute__((noreturn)) void uba_glibc_fork(void);
extern "C" __attribute__((noreturn)) void uba_glibc_vfork(void);
extern "C" __attribute__((noreturn)) void uba_glibc_clone(void);
extern "C" __attribute__((noreturn)) void uba_glibc_clone3(void);
extern "C" __attribute__((noreturn)) void uba_glibc_execve(void);
extern "C" __attribute__((noreturn)) void uba_glibc_execveat(void);
extern "C" __attribute__((noreturn)) void uba_glibc_dup(void);
extern "C" __attribute__((noreturn)) void uba_glibc_dup2(void);
extern "C" __attribute__((noreturn)) void uba_glibc_dup3(void);
extern "C" __attribute__((noreturn)) void uba_glibc_pipe(void);
extern "C" __attribute__((noreturn)) void uba_glibc_pipe2(void);
extern "C" __attribute__((noreturn)) void uba_glibc_opendir(void);
extern "C" __attribute__((noreturn)) void uba_glibc_fdopendir(void);
extern "C" __attribute__((noreturn)) void uba_glibc_readdir(void);
extern "C" __attribute__((noreturn)) void uba_glibc_closedir(void);
extern "C" __attribute__((noreturn)) void uba_glibc_getdents64(void);
extern "C" int uba_glibc_chdir(const char* path);
extern "C" int uba_glibc_fchdir(int fd);

