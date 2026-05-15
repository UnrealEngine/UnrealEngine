// Copyright Epic Games, Inc. All Rights Reserved.
// glibc-static detour bridge implementation. See UbaGlibc.h for the contract.

#include <stddef.h>

#include "UbaGlibc.h"
#include "UbaDetoursShared.h"
#include "UbaDirectoryTable.h"
#include "UbaDetoursFileMappingTable.h"
#include "PosixOS/UbaDetoursSharedPosix.h"

#ifndef AT_FDCWD
#define AT_FDCWD (-100)
#endif

// Linux x86-64 syscall numbers.
#define SYS_NR_READ      0
#define SYS_NR_WRITE     1
#define SYS_NR_CLOSE     3
#define SYS_NR_FSTAT     5
#define SYS_NR_MMAP      9
#define SYS_NR_ACCESS    21
#define SYS_NR_DUP       32
#define SYS_NR_OPENAT    257
#define SYS_NR_MKDIRAT   258
#define SYS_NR_NEWFSTATAT 262
#define SYS_NR_UNLINKAT  263
#define SYS_NR_RENAMEAT  264
#define SYS_NR_RENAMEAT2 316
#define SYS_NR_LSEEK     8
#define SYS_NR_WRITE_FD2 1   // stderr fd for abort messages
#define SYS_NR_EXIT_GROUP 231

#ifndef MAP_FAILED
#define MAP_FAILED ((void*)-1)
#endif

#ifndef AT_REMOVEDIR
#define AT_REMOVEDIR 0x200
#endif

#ifndef AT_SYMLINK_NOFOLLOW
#define AT_SYMLINK_NOFOLLOW 0x100
#endif

extern "C" uba::u32 g_initDone; // stub-init flag; handlers passthrough pre-init (dirtable empty)
namespace uba { void SendExitRpc(uba::u32 exitCode); }

// NOT weak — stub linker drops .got so weak-ref guard would read 0.
extern "C" int* __errno_location(void);

namespace
{
	inline long ubg_raw_syscall1(long num, long a)
	{
		long r;
		__asm__ volatile("syscall"
			: "=a"(r)
			: "0"(num), "D"(a)
			: "rcx", "r11", "memory");
		return r;
	}

	inline long ubg_raw_syscall2(long num, long a, long b)
	{
		long r;
		__asm__ volatile("syscall"
			: "=a"(r)
			: "0"(num), "D"(a), "S"(b)
			: "rcx", "r11", "memory");
		return r;
	}

	inline long ubg_raw_syscall3(long num, long a, long b, long c)
	{
		long r;
		__asm__ volatile("syscall"
			: "=a"(r)
			: "0"(num), "D"(a), "S"(b), "d"(c)
			: "rcx", "r11", "memory");
		return r;
	}

	inline long ubg_raw_syscall4(long num, long a, long b, long c, long d)
	{
		long r;
		register long r10 __asm__("r10") = d;
		__asm__ volatile("syscall"
			: "=a"(r)
			: "0"(num), "D"(a), "S"(b), "d"(c), "r"(r10)
			: "rcx", "r11", "memory");
		return r;
	}

	__attribute__((unused))
	inline long ubg_raw_syscall5(long num, long a, long b, long c, long d, long e)
	{
		long r;
		register long r10 __asm__("r10") = d;
		register long r8  __asm__("r8")  = e;
		__asm__ volatile("syscall"
			: "=a"(r)
			: "0"(num), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8)
			: "rcx", "r11", "memory");
		return r;
	}

	__attribute__((unused))
	inline long ubg_raw_syscall6(long num, long a, long b, long c, long d, long e, long f)
	{
		long r;
		register long r10 __asm__("r10") = d;
		register long r8  __asm__("r8")  = e;
		register long r9  __asm__("r9")  = f;
		__asm__ volatile("syscall"
			: "=a"(r)
			: "0"(num), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
			: "rcx", "r11", "memory");
		return r;
	}

	// r in [-4095,-1] → errno=-r and return -1.
	inline long ubg_translate_errno(long r)
	{
		if (r < 0 && r >= -4095)
		{
			int* errp = __errno_location();
			if (errp) *errp = (int)(-r);
			return -1;
		}
		return r;
	}

	inline bool ubg_path_is_absolute(const char* p)
	{
		return p && p[0] == '/';
	}
}

namespace
{
	__attribute__((noreturn, noinline, unused))
	void ubg_not_reached(const char* what, size_t whatLen)
	{
		static const char pre[] __attribute__((section(".text"))) = "[uba_stub] glibc-handler not-reached: ";
		static const char nl[]  __attribute__((section(".text"))) = "\n";
		ubg_raw_syscall3(SYS_NR_WRITE_FD2, 2, (long)pre,  sizeof(pre) - 1);
		ubg_raw_syscall3(SYS_NR_WRITE_FD2, 2, (long)what, (long)whatLen);
		ubg_raw_syscall3(SYS_NR_WRITE_FD2, 2, (long)nl,   sizeof(nl) - 1);
		ubg_raw_syscall1(SYS_NR_EXIT_GROUP, 134);   // SIGABRT-ish
		__builtin_unreachable();
	}

	__attribute__((noreturn, noinline, unused))
	void ubg_abort_unsupported(const char* op, size_t opLen)
	{
		static const char pre[] __attribute__((section(".text"))) =
			"[uba_stub] unsupported glibc call: ";
		static const char post[] __attribute__((section(".text"))) =
			" — add a handler or teach the patcher to skip it\n";
		ubg_raw_syscall3(SYS_NR_WRITE_FD2, 2, (long)pre,  sizeof(pre) - 1);
		ubg_raw_syscall3(SYS_NR_WRITE_FD2, 2, (long)op,   (long)opLen);
		ubg_raw_syscall3(SYS_NR_WRITE_FD2, 2, (long)post, sizeof(post) - 1);
		ubg_raw_syscall1(SYS_NR_EXIT_GROUP, 134);
		__builtin_unreachable();
	}
}

#define STUB_NOT_REACHED(label) do {                                           \
		static const char _stub_msg[] __attribute__((section(".text"))) = label; \
		ubg_not_reached(_stub_msg, sizeof(_stub_msg) - 1);                        \
	} while (0)

#define STUB_ABORT_UNSUPPORTED(op) do {                                        \
		static const char _stub_op[] __attribute__((section(".text"))) = #op;    \
		ubg_abort_unsupported(_stub_op, sizeof(_stub_op) - 1);                    \
	} while (0)

extern "C" __attribute__((used))
int uba_glibc_open(const char* path, int flags, int mode)
{
	using uba::u32;

	auto trueOpen = [](const char* p, int fl, int m) -> long {
		return ubg_raw_syscall4(SYS_NR_OPENAT, (long)AT_FDCWD, (long)p, (long)fl, (long)m);
	};

	if (!path || !__atomic_load_n(&g_initDone, __ATOMIC_ACQUIRE))
	{
		long r = trueOpen(path, flags, mode);
		int  fd = (int)ubg_translate_errno(r);
		DEBUG_LOG(TC("__libc_open: %s (flags=0x%x mode=0%o) -> %d (pre-init passthrough)"),
			path ? path : "(null)", (u32)flags, (u32)mode, fd);
		return fd;
	}

	uba::SharedOpenPrep prep;
	uba::Shared_prepareOpen("open", path, flags, mode, trueOpen, prep);

	long r;
	switch (prep.action)
	{
	case uba::SharedOpenAction::Error:
		r = -(long)prep.err;
		break;

	case uba::SharedOpenAction::NoDetourFallback:
		r = trueOpen(path, flags, mode);
		DEBUG_LOG(TC("__libc_open: %s NODETOUR -> %ld"), path, r);
		uba::Shared_postNoDetourFallback((int)r, prep);
		break;

	case uba::SharedOpenAction::ProcFallback:
		r = trueOpen(path, flags, mode);
		DEBUG_LOG(TC("__libc_open: %s PROC -> %ld"), path, r);
		break;

	case uba::SharedOpenAction::DirectoryFd:
		r = uba::CreateDirFd(prep, flags, "open", trueOpen); // /dev/null backing fd + DirInfo from dirtable; getdents64 hooked elsewhere
		DEBUG_LOG(TC("__libc_open: %s DIR -> %ld"), path, r);
		break;

	case uba::SharedOpenAction::UnsupportedFail:
		DEBUG_LOG(TC("__libc_open: %s — UnsupportedFail"), path);
		STUB_NOT_REACHED("open UnsupportedFail");

	case uba::SharedOpenAction::NormalOpen:
	{
		const char* tempPath = prep.tempFileName ? prep.tempFileName : path;
		r = trueOpen(tempPath, prep.trueFlags, prep.trueMode);
		DEBUG_LOG(TC("__libc_open: %s (-> %s) flags=0x%x mode=0%o -> %ld closeId=%u"),
			path, tempPath, (u32)prep.trueFlags, (u32)prep.trueMode, r, (u32)prep.closeId);

		if (r >= 0)
		{
			uba::Shared_postOpenSuccess((int)r, prep,
				[](int fd, const uba::SharedOpenPrep& p)
				{
					uba::CreateFileTableEntry(fd, p, /*isDirectory=*/false, "open", p.tempFileName);
				});
		}
		break;
	}
	}

	return (int)ubg_translate_errno(r);
}

// AT_FDCWD or absolute → Shared_prepareOpen; dirfd-relative → kernel passthrough.
extern "C" __attribute__((used))
int uba_glibc_openat(int dirfd, const char* path, int flags, int mode)
{
	using uba::u32;

	auto trueOpen = [](const char* p, int fl, int m) -> long {
		return ubg_raw_syscall4(SYS_NR_OPENAT, (long)AT_FDCWD, (long)p, (long)fl, (long)m);
	};

	bool absolute   = ubg_path_is_absolute(path);
	bool atFdCwd    = (dirfd == AT_FDCWD);
	bool ubaHandles = atFdCwd || absolute;

	if (!path || !ubaHandles || !__atomic_load_n(&g_initDone, __ATOMIC_ACQUIRE))
	{
		long r = ubg_raw_syscall4(SYS_NR_OPENAT, (long)dirfd, (long)path, (long)flags, (long)mode);
		long ret = ubg_translate_errno(r);
		DEBUG_LOG_TRUE("__libc_openat", "NODETOUR(dirfd=%d, kernel) (%s) -> %ld",
			dirfd, path ? path : "(null)", ret);
		return (int)ret;
	}

	uba::SharedOpenPrep prep;
	uba::Shared_prepareOpen("__libc_openat", path, flags, mode, trueOpen, prep);

	long r;
	switch (prep.action)
	{
	case uba::SharedOpenAction::Error:
		r = -(long)prep.err;
		break;

	case uba::SharedOpenAction::NoDetourFallback:
	{
		r = trueOpen(path, flags, mode);
		DEBUG_LOG_TRUE("__libc_openat", "NODETOUR (%s) -> %ld", path, r);
		uba::Shared_postNoDetourFallback((int)r, prep);
		break;
	}

	case uba::SharedOpenAction::ProcFallback:
	{
		r = trueOpen(path, flags, mode);
		DEBUG_LOG_TRUE("__libc_openat", "NODETOUR (%s) -> %ld", path, r);
		break;
	}

	case uba::SharedOpenAction::DirectoryFd:
	{
		r = uba::CreateDirFd(prep, flags, "__libc_openat", trueOpen);
		break;
	}

	case uba::SharedOpenAction::UnsupportedFail:
	{
		STUB_NOT_REACHED("openat UnsupportedFail");
	}

	case uba::SharedOpenAction::NormalOpen:
	{
		const char* tempPath = prep.tempFileName ? prep.tempFileName : path;
		r = trueOpen(tempPath, prep.trueFlags, prep.trueMode);
		DEBUG_LOG_TRUE("__libc_openat", "%s (%s) %s %i -> %ld",
			path, tempPath, uba::OpenFlagsToString(prep.trueFlags).data, (int)prep.trueMode, r);

		if (r >= 0)
		{
			uba::Shared_postOpenSuccess((int)r, prep,
				[](int fd, const uba::SharedOpenPrep& p)
				{
					uba::CreateFileTableEntry(fd, p, /*isDirectory=*/false, "openat", p.tempFileName);
				});
		}
		break;
	}
	}

	return (int)ubg_translate_errno(r);
}

extern "C" __attribute__((used))
long uba_glibc_read(int fd, void* buf, unsigned long n)
{
	long r = ubg_raw_syscall3(SYS_NR_READ, (long)fd, (long)buf, (long)n);
	long ret = ubg_translate_errno(r);
	DEBUG_LOG(TC("__libc_read: fd=%d n=%lu -> %lld"), fd, (unsigned long)n, (long long)ret);
	return ret;
}

extern "C" __attribute__((used))
long uba_glibc_write(int fd, const void* buf, unsigned long n)
{
	long r = ubg_raw_syscall3(SYS_NR_WRITE, (long)fd, (long)buf, (long)n);
	long ret = ubg_translate_errno(r);
	DEBUG_LOG(TC("__libc_write: fd=%d n=%lu -> %lld"), fd, (unsigned long)n, (long long)ret);
	return ret;
}

extern "C" __attribute__((used))
int uba_glibc_close(int fd)
{
	using uba::u32;
	using uba::u64;

	if (!__atomic_load_n(&g_initDone, __ATOMIC_ACQUIRE))
	{
		long r = ubg_raw_syscall1(SYS_NR_CLOSE, (long)fd);
		return (int)ubg_translate_errno(r);
	}

	auto trueClose = [&]() -> int {
		long r = ubg_raw_syscall1(SYS_NR_CLOSE, (long)fd);
		return (r < 0 && r >= -4095) ? -1 : 0;
	};

	auto trueSnapshot = [](int targetFd, u64& outSize, u64& outLastWritten, u32& outAttrs) -> bool
	{
		long dupFd = ubg_raw_syscall1(SYS_NR_DUP, (long)targetFd);
		if (dupFd < 0)
			return false;
		alignas(8) unsigned char sb[144] = {0};
		long r = ubg_raw_syscall2(SYS_NR_FSTAT, dupFd, (long)sb);
		(void)ubg_raw_syscall1(SYS_NR_CLOSE, dupFd);
		if (r != 0)
			return false;
		outAttrs        = *(const u32*)(sb + 24);  // st_mode
		outSize         = *(const u64*)(sb + 48);  // st_size
		u64 mtimeSec    = *(const u64*)(sb + 88);  // st_mtime
		u64 mtimeNsec   = *(const u64*)(sb + 96);  // st_mtime_nsec
		outLastWritten  = mtimeSec * 10000000ull + mtimeNsec / 100;
		return true;
	};

	int rc = uba::Shared_close("close", fd, trueClose, trueSnapshot);
	DEBUG_LOG(TC("__libc_close: fd=%d -> %d"), fd, rc);
	return rc;
}

extern "C" __attribute__((used))
long uba_glibc_lseek(int fd, long off, int whence)
{
	long r = ubg_raw_syscall3(SYS_NR_LSEEK, (long)fd, off, (long)whence);
	long ret = ubg_translate_errno(r);
	DEBUG_LOG(TC("__libc_lseek: fd=%d off=%lld whence=%d -> %lld"),
		fd, (long long)off, whence, (long long)ret);
	return ret;
}

// TODO: synth from dirtable via fd→path instead of SYS_fstat passthrough.
extern "C" __attribute__((used))
int uba_glibc_fxstat(int ver, int fd, void* statbuf)
{
	(void)ver;
	long r = ubg_raw_syscall2(SYS_NR_FSTAT, (long)fd, (long)statbuf);
	long ret = ubg_translate_errno(r);
	DEBUG_LOG(TC("__fxstat: ver=%d fd=%d -> %lld (passthrough)"),
		ver, fd, (long long)ret);
	return (int)ret;
}

extern "C" __attribute__((used))
void* uba_glibc_mmap(void* addr, unsigned long len, int prot, int flags, int fd, long off)
{
	long r = ubg_raw_syscall6(SYS_NR_MMAP,
		(long)addr, (long)len, (long)prot, (long)flags, (long)fd, (long)off);

	void* result;
	if (r < 0 && r >= -4095)
	{
		(void)ubg_translate_errno(r);
		result = MAP_FAILED;
	}
	else
		result = (void*)r;

	DEBUG_LOG(TC("__libc_mmap: addr=%p len=%lu prot=0x%x flags=0x%x fd=%d off=%lld -> %p"),
		addr, (unsigned long)len, (unsigned)prot, (unsigned)flags, (int)fd, (long long)off, result);
	return result;
}

extern "C" __attribute__((used))
int uba_glibc_access(const char* path, int mode)
{
	if (path && __atomic_load_n(&g_initDone, __ATOMIC_ACQUIRE))
	{
		uba::u64 plen = 0;
		while (path[plen] && plen < 4096) ++plen;
		if (plen > 0)
		{
			uba::StringView view(path, (uba::u32)plen);
			uba::StringKey  key  = uba::ToStringKeyNoCheck(path, plen);
			uba::DirectoryTableEntryInformation info;
			if (uba::Rpc_GetEntryInformation(info, key, view, /*checkIfDir=*/false))
			{
				DEBUG_LOG(TC("__libc_access: %s mode=0x%x -> 0 (UBA exists, attr=0x%x)"),
					path, (unsigned)mode, (uba::u32)info.attributes);
				return 0;
			}
		}
	}

	long r = ubg_raw_syscall2(SYS_NR_ACCESS, (long)path, (long)mode);
	int ret = (int)ubg_translate_errno(r);
	DEBUG_LOG(TC("__libc_access: %s mode=0x%x -> %d (passthrough)"),
		path ? path : "(null)", (unsigned)mode, ret);
	return ret;
}

extern "C" __attribute__((noreturn, used))
void uba_glibc_exit(int status)
{
	DEBUG_LOG(TC("__libc_exit: status=%d"), status);
	if (__atomic_load_n(&g_initDone, __ATOMIC_ACQUIRE))
		uba::SendExitRpc((uba::u32)status);
	for (;;) // loop so compiler can't fall through to adjacent code
		ubg_raw_syscall1(SYS_NR_EXIT_GROUP, (long)status);
}

// stat/lstat/fstatat: mirror SYS_nr_newfstatat (FixPath/Devirt/dirtable; ENOENT on miss). Legacy
// `__xstat(int ver, ...)` vs modern `stat(...)` is autodetected by ubg_looks_like_xstat_ver.

namespace
{
	// Fill 144-byte kernel x86-64 struct stat. Keep in sync with SYS_nr_newfstatat.
	void ubg_synth_stat_from_entry(void* sbOut, const uba::DirectoryTable::EntryInformation& info)
	{
		using uba::u32;
		using uba::u64;
		u64 reportedSize = (info.size == uba::InvalidValue) ? 0 : info.size;
		unsigned char* sb = (unsigned char*)sbOut;
		for (u64 i = 0; i < 144; ++i) sb[i] = 0;
		*(u64*)(sb +   0) = info.volumeSerial;
		*(u64*)(sb +   8) = info.fileIndex;
		*(u64*)(sb +  16) = 1;                  // st_nlink
		*(u32*)(sb +  24) = info.attributes;    // st_mode
		*(u64*)(sb +  48) = reportedSize;
		*(u64*)(sb +  56) = 4096;               // st_blksize
		*(u64*)(sb +  64) = (reportedSize + 511) / 512;  // st_blocks
		u64 sec  = info.lastWrite / 10000000ull;
		u64 nsec = (info.lastWrite % 10000000ull) * 100;
		*(u64*)(sb +  72) = sec;  *(u64*)(sb +  80) = nsec;  // atime
		*(u64*)(sb +  88) = sec;  *(u64*)(sb +  96) = nsec;  // mtime
		*(u64*)(sb + 104) = sec;  *(u64*)(sb + 112) = nsec;  // ctime
	}

	// Returns kernel-style 0/-errno; caller translates. followSymlink unused — Rpc_GetEntryInformation resolves chains; kept for parity.
	long ubg_stat_path(const char* funcName, const char* path, void* sbOut, bool followSymlink)
	{
		(void)followSymlink;
		auto trueStatPath = [](const char* p, void* sb) -> long {
			return ubg_raw_syscall4(SYS_NR_NEWFSTATAT, (long)AT_FDCWD, (long)p, (long)sb, 0);
		};
		auto trueLstatPath = [](const char* p, void* sb) -> long {
			return ubg_raw_syscall4(SYS_NR_NEWFSTATAT, (long)AT_FDCWD, (long)p, (long)sb, (long)AT_SYMLINK_NOFOLLOW);
		};

		if (!path || !sbOut || !__atomic_load_n(&g_initDone, __ATOMIC_ACQUIRE))
		{
			long r = followSymlink ? trueStatPath(path, sbOut) : trueLstatPath(path, sbOut);
			DEBUG_LOG(TC("%hs: %s (pre-init/null) -> %lld"), funcName, path ? path : "(null)", (long long)r);
			return r;
		}

		path = uba::ResolveProcSelfFd(path);

		uba::StringBuffer<> fixedFile;
		if (!FixPath(fixedFile, path) || !CanDetour2(fixedFile))
		{
			long r = followSymlink ? trueStatPath(path, sbOut) : trueLstatPath(path, sbOut);
			DEBUG_LOG(TC("%hs: %s NODETOUR -> %lld"), funcName, path, (long long)r);
			return r;
		}
		uba::StringBuffer<> preDevirt(fixedFile); // pre-Devirt form for IsVfsParentDir

		uba::DevirtualizePath(fixedFile);

		uba::StringKey key = uba::ToFilenameKey(fixedFile);
		uba::DirectoryTableEntryInformation info;
		if (uba::Rpc_GetEntryInformation(info, key, fixedFile, /*checkIfDir=*/false))
		{
			ubg_synth_stat_from_entry(sbOut, info);
			DEBUG_LOG(TC("%hs: %s (-> %s size=%llu attr=0x%x) -> 0 (synthesized)"),
				funcName, path, fixedFile.data,
				(uba::u64)((info.size == uba::InvalidValue) ? 0 : info.size),
				(uba::u32)info.attributes);
			return 0;
		}

		// Unbound bind-mount parent: synth dir attrs so Go os.Getwd → stat(".") doesn't ENOENT.
		if (uba::IsVfsParentDir(preDevirt))
		{
			__builtin_memset(sbOut, 0, 144);
			*(uba::u64*)((char*)sbOut + 16) = 2;       // st_nlink
			*(uba::u32*)((char*)sbOut + 24) = 040755;  // st_mode = S_IFDIR | 0755
			DEBUG_LOG(TC("%hs: %s (-> %s) DIRTABLE -> 0 (vfs-parent synth)"), funcName, path, fixedFile.data);
			return 0;
		}

		DEBUG_LOG(TC("%hs: %s (-> %s) DIRTABLE -> -1 (ENOENT)"), funcName, path, fixedFile.data);
		return -ENOENT;
	}

	// _STAT_VER is 0..3 so no real char* lives there — discriminates __xstat(ver,...) from stat(...).
	inline bool ubg_looks_like_xstat_ver(long maybeVer)
	{
		return (maybeVer >= 0) && (maybeVer < 16);
	}
}

// Patches __xstat / __xstat64 / stat / stat64.
extern "C" __attribute__((used))
int uba_glibc_stat(long arg1, void* arg2, void* arg3)
{
	const char* path;
	void* sb;
	if (ubg_looks_like_xstat_ver(arg1)) { path = (const char*)arg2; sb = arg3; }   // __xstat(ver,file,buf)
	else                                { path = (const char*)arg1; sb = arg2; }  // stat(file,buf)
	long r = ubg_stat_path("__xstat", path, sb, /*followSymlink=*/true);
	return (int)ubg_translate_errno(r);
}

// Patches __lxstat / __lxstat64 / lstat / lstat64.
extern "C" __attribute__((used))
int uba_glibc_lstat(long arg1, void* arg2, void* arg3)
{
	const char* path;
	void* sb;
	if (ubg_looks_like_xstat_ver(arg1)) { path = (const char*)arg2; sb = arg3; }
	else                                { path = (const char*)arg1; sb = arg2; }
	long r = ubg_stat_path("__lxstat", path, sb, /*followSymlink=*/false);
	return (int)ubg_translate_errno(r);
}

// Patches __fxstatat / __fxstatat64 / fstatat / newfstatat.
extern "C" __attribute__((used))
int uba_glibc_fstatat(long arg1, long arg2, void* arg3, void* arg4, int arg5)
{
	int dirfd; const char* path; void* sb; int flags;
	if (ubg_looks_like_xstat_ver(arg1)) // __fxstatat(ver, dirfd, path, buf, flags)
		{ dirfd = (int)arg2; path = (const char*)arg3; sb = arg4; flags = arg5; }
	else                                // fstatat(dirfd, path, buf, flags)
		{ dirfd = (int)arg1; path = (const char*)arg2; sb = arg3; flags = (int)(long)arg4; }

	auto kernelFstatat = [](int dfd, const char* p, void* s, int fl) -> long {
		return ubg_raw_syscall4(SYS_NR_NEWFSTATAT, (long)dfd, (long)p, (long)s, (long)fl);
	};

	if (!path || !sb || !__atomic_load_n(&g_initDone, __ATOMIC_ACQUIRE))
	{
		long r = kernelFstatat(dirfd, path, sb, flags);
		DEBUG_LOG(TC("__fxstatat: %s (pre-init/null) -> %lld"),
			path ? path : "(null)", (long long)r);
		return (int)ubg_translate_errno(r);
	}

	uba::StringBuffer<> resolvedTemp;
	const char* resolved = uba::ResolvePath(dirfd, path, resolvedTemp);
	if (!resolved)
	{
		long r = kernelFstatat(dirfd, path, sb, flags);
		DEBUG_LOG(TC("__fxstatat: dirfd=%d %s (unresolvable) -> %lld"),
			dirfd, path, (long long)r);
		return (int)ubg_translate_errno(r);
	}
	bool followSymlink = (flags & AT_SYMLINK_NOFOLLOW) == 0;
	long r = ubg_stat_path("__fxstatat", resolved, sb, followSymlink);
	return (int)ubg_translate_errno(r);
}

// AT_REMOVEDIR → Shared_rmdir, else Shared_deleteFile.
namespace
{
	long ubg_unlinkat_body(const char* funcName, int dirfd, const char* path, int flags)
	{
		auto trueUnlinkat = [](int dfd, const char* p, int fl) -> long {
			return ubg_raw_syscall3(SYS_NR_UNLINKAT, (long)dfd, (long)p, (long)fl);
		};

		if (!path || !__atomic_load_n(&g_initDone, __ATOMIC_ACQUIRE))
		{
			long r = trueUnlinkat(dirfd, path, flags);
			DEBUG_LOG(TC("%hs: %s (pre-init/null) -> %lld"),
				funcName, path ? path : "(null)", (long long)r);
			return r;
		}

		uba::StringBuffer<> resolvedTemp;
		const char* resolved = uba::ResolvePath(dirfd, path, resolvedTemp);
		if (!resolved)
		{
			long r = trueUnlinkat(dirfd, path, flags);
			DEBUG_LOG(TC("%hs: dirfd=%d %s (unresolvable) -> %lld"),
				funcName, dirfd, path, (long long)r);
			return r;
		}

		int err = 0;
		int rc;
		if (flags & AT_REMOVEDIR)
		{
			rc = uba::Shared_rmdir(funcName, resolved, err, [&](const char* p) -> int {
				long kr = ubg_raw_syscall3(SYS_NR_UNLINKAT, (long)AT_FDCWD, (long)p, (long)AT_REMOVEDIR);
				DEBUG_LOG(TC("%hs: %s NODETOUR -> %lld"), funcName, p, (long long)kr);
				if (kr < 0 && kr >= -4095) { err = (int)(-kr); return -1; }
				return 0;
			});
		}
		else
		{
			rc = uba::Shared_deleteFile(funcName, resolved, err, [&](const char* p) {
				long kr = ubg_raw_syscall3(SYS_NR_UNLINKAT, (long)AT_FDCWD, (long)p, (long)flags);
				DEBUG_LOG(TC("%hs: %s NODETOUR -> %lld"), funcName, p, (long long)kr);
				if (kr < 0 && kr >= -4095) { err = (int)(-kr); return -1; }
				return 0;
			});
		}
		if (rc == 0)
			return 0;
		if (err == 0) err = EIO; // Shared_* helpers always set err on -1; defensive
		return -(long)err;
	}
}

extern "C" __attribute__((used))
int uba_glibc_unlink(const char* path)
{
	long r = ubg_unlinkat_body("__unlink", AT_FDCWD, path, 0);
	return (int)ubg_translate_errno(r);
}

extern "C" __attribute__((used))
int uba_glibc_unlinkat(int dirfd, const char* path, int flags)
{
	long r = ubg_unlinkat_body("__unlinkat", dirfd, path, flags);
	return (int)ubg_translate_errno(r);
}

// ResolvePath both endpoints → uba::Shared_rename. renameat2 flags ignored, mirroring LD_PRELOAD.
namespace
{
	long ubg_renameat_body(const char* funcName,
		int olddirfd, const char* oldpath,
		int newdirfd, const char* newpath)
	{
		auto trueRenameatPair = [](int odf, const char* op, int ndf, const char* np) -> long {
			return ubg_raw_syscall4(SYS_NR_RENAMEAT, (long)odf, (long)op, (long)ndf, (long)np);
		};

		if (!__atomic_load_n(&g_initDone, __ATOMIC_ACQUIRE))
		{
			long r = trueRenameatPair(olddirfd, oldpath, newdirfd, newpath);
			DEBUG_LOG(TC("%hs: %s -> %s (pre-init) -> %lld"),
				funcName, oldpath ? oldpath : "(null)",
				newpath ? newpath : "(null)", (long long)r);
			return r;
		}

		uba::StringBuffer<> oldTemp;
		const char* resolvedOld = uba::ResolvePath(olddirfd, oldpath, oldTemp);
		uba::StringBuffer<> newTemp;
		const char* resolvedNew = uba::ResolvePath(newdirfd, newpath, newTemp);
		if (!resolvedOld || !resolvedNew)
		{
			long r = trueRenameatPair(olddirfd, oldpath, newdirfd, newpath);
			DEBUG_LOG(TC("%hs: dirfd=%d %s -> dirfd=%d %s (unresolvable) -> %lld"),
				funcName, olddirfd, oldpath ? oldpath : "(null)",
				newdirfd, newpath ? newpath : "(null)", (long long)r);
			return r;
		}

		int err = 0;
		int rc = uba::Shared_rename(funcName, resolvedOld, resolvedNew, err,
			[&](const char* o, const char* n) -> int {
				long kr = ubg_raw_syscall4(SYS_NR_RENAMEAT,
					(long)AT_FDCWD, (long)o, (long)AT_FDCWD, (long)n);
				DEBUG_LOG(TC("%hs: %s -> %s NODETOUR -> %lld"), funcName, o, n, (long long)kr);
				if (kr < 0 && kr >= -4095) { err = (int)(-kr); return -1; }
				return 0;
			});
		if (rc == 0)
			return 0;
		if (err == 0) err = EIO;
		return -(long)err;
	}
}

extern "C" __attribute__((used))
int uba_glibc_rename(const char* oldpath, const char* newpath)
{
	long r = ubg_renameat_body("__rename", AT_FDCWD, oldpath, AT_FDCWD, newpath);
	return (int)ubg_translate_errno(r);
}

extern "C" __attribute__((used))
int uba_glibc_renameat(int olddirfd, const char* oldpath, int newdirfd, const char* newpath)
{
	long r = ubg_renameat_body("__renameat", olddirfd, oldpath, newdirfd, newpath);
	return (int)ubg_translate_errno(r);
}

extern "C" __attribute__((used))
int uba_glibc_renameat2(int olddirfd, const char* oldpath, int newdirfd, const char* newpath, unsigned int flags)
{
	(void)flags;
	long r = ubg_renameat_body("renameat2", olddirfd, oldpath, newdirfd, newpath);
	return (int)ubg_translate_errno(r);
}

namespace
{
	long ubg_mkdirat_body(const char* funcName, int dirfd, const char* path, mode_t mode)
	{
		auto trueMkdirat = [](int dfd, const char* p, mode_t m) -> long {
			return ubg_raw_syscall3(SYS_NR_MKDIRAT, (long)dfd, (long)p, (long)m);
		};

		if (!path || !__atomic_load_n(&g_initDone, __ATOMIC_ACQUIRE))
		{
			long r = trueMkdirat(dirfd, path, mode);
			DEBUG_LOG(TC("%hs: %s (pre-init/null) -> %lld"),
				funcName, path ? path : "(null)", (long long)r);
			return r;
		}

		uba::StringBuffer<> resolvedTemp;
		const char* resolved = uba::ResolvePath(dirfd, path, resolvedTemp);
		if (!resolved)
		{
			long r = trueMkdirat(dirfd, path, mode);
			DEBUG_LOG(TC("%hs: dirfd=%d %s (unresolvable) -> %lld"),
				funcName, dirfd, path, (long long)r);
			return r;
		}

		int err = 0;
		int rc = uba::Shared_mkdir(funcName, resolved, mode, err, [&](const char* p, mode_t m) -> int {
			long kr = ubg_raw_syscall3(SYS_NR_MKDIRAT, (long)AT_FDCWD, (long)p, (long)m);
			DEBUG_LOG(TC("%hs: %s NODETOUR -> %lld"), funcName, p, (long long)kr);
			if (kr < 0 && kr >= -4095) { err = (int)(-kr); return -1; }
			return 0;
		});
		if (rc == 0)
			return 0;
		if (err == 0) err = EIO; // Shared_mkdir always sets err on -1; defensive
		return -(long)err;
	}
}

extern "C" __attribute__((used))
int uba_glibc_mkdir(const char* path, mode_t mode)
{
	long r = ubg_mkdirat_body("__mkdir", AT_FDCWD, path, mode);
	return (int)ubg_translate_errno(r);
}

extern "C" __attribute__((used))
int uba_glibc_mkdirat(int dirfd, const char* path, mode_t mode)
{
	long r = ubg_mkdirat_body("__mkdirat", dirfd, path, mode);
	return (int)ubg_translate_errno(r);
}

// x86-64 has no rmdir syscall; route through unlinkat with AT_REMOVEDIR.
extern "C" __attribute__((used))
int uba_glibc_rmdir(const char* path)
{
	long r = ubg_unlinkat_body("__rmdir", AT_FDCWD, path, AT_REMOVEDIR);
	return (int)ubg_translate_errno(r);
}

// Loud failure beats silent dirtable divergence for any libc op we don't model.
#define UBA_GLIBC_ABORT(name)                                                  \
	extern "C" __attribute__((noreturn, used))                                   \
	void uba_glibc_##name(void) { STUB_ABORT_UNSUPPORTED(name); }

UBA_GLIBC_ABORT(statx) // TODO: add when on the test path

UBA_GLIBC_ABORT(link)
UBA_GLIBC_ABORT(linkat)
UBA_GLIBC_ABORT(symlink)
UBA_GLIBC_ABORT(symlinkat)
UBA_GLIBC_ABORT(readlink)
UBA_GLIBC_ABORT(readlinkat)
UBA_GLIBC_ABORT(truncate)
UBA_GLIBC_ABORT(ftruncate)
UBA_GLIBC_ABORT(fork)
UBA_GLIBC_ABORT(vfork)
UBA_GLIBC_ABORT(clone)
UBA_GLIBC_ABORT(clone3)
UBA_GLIBC_ABORT(execve)
UBA_GLIBC_ABORT(execveat)
UBA_GLIBC_ABORT(dup)
UBA_GLIBC_ABORT(dup2)
UBA_GLIBC_ABORT(dup3)
UBA_GLIBC_ABORT(pipe)
UBA_GLIBC_ABORT(pipe2)
UBA_GLIBC_ABORT(opendir)
UBA_GLIBC_ABORT(fdopendir)
UBA_GLIBC_ABORT(readdir)
UBA_GLIBC_ABORT(closedir)
UBA_GLIBC_ABORT(getdents64)

#undef UBA_GLIBC_ABORT

// glibc-side equivalents of the SYS_nr_chdir / SYS_nr_fchdir handlers; libc-going chdir() must
// reach Shared_chdir or it'd hit the unsupported-op abort.
extern "C" __attribute__((used))
int uba_glibc_chdir(const char* path)
{
	DEBUG_LOG(TC("__libc_chdir: %s"), path ? path : "(null)");
	if (!path || !*path)
	{
		int* errp = __errno_location();
		if (errp) *errp = 2; // ENOENT
		return -1;
	}
	int err = 0;
	int rc = uba::Shared_chdir("chdir", path, err);
	if (rc == 0) return 0;
	int* errp = __errno_location();
	if (errp) *errp = err ? err : 2; // Shared_chdir always sets err; defensive
	return -1;
}

extern "C" __attribute__((used))
int uba_glibc_fchdir(int fd)
{
	DEBUG_LOG(TC("__libc_fchdir: fd=%d"), fd);
	int err = 0;
	int rc = uba::Shared_fchdir(fd, err);
	if (rc == 0) return 0;
	int* errp = __errno_location();
	if (errp) *errp = err ? err : 9; // EBADF; defensive
	return -1;
}

// .text.uba_handlers keeps it early in the blob; patcher scans for kGlibcHandlerTableMagic at u64
// alignment and stamps `offset` post-link via Build.sh.
extern "C" __attribute__((section(".text.uba_handlers"), used))
const GlibcHandlerTable g_glibcHandlerTable = {
	/* magic    */ kGlibcHandlerTableMagic,
	/* count    */ 49,
	/* reserved */ 0,
	/* entries  */ {
		// --- Real handlers (mapped via kGlibcAliasTable in the patcher) ---
		{ "open",              0, GlibcEntry_HandlerHook },
		{ "openat",            0, GlibcEntry_HandlerHook },
		{ "read",              0, GlibcEntry_HandlerHook },
		{ "write",             0, GlibcEntry_HandlerHook },
		{ "close",             0, GlibcEntry_HandlerHook },
		{ "lseek",             0, GlibcEntry_HandlerHook },
		{ "fxstat",            0, GlibcEntry_HandlerHook },
		{ "mmap",              0, GlibcEntry_HandlerHook },
		{ "access",            0, GlibcEntry_HandlerHook },
		{ "exit",              0, GlibcEntry_HandlerHook },

		// --- Abort handlers for unsupported operations ---
		{ "stat",              0, GlibcEntry_HandlerHook },
		{ "lstat",             0, GlibcEntry_HandlerHook },
		{ "fstatat",           0, GlibcEntry_HandlerHook },
		{ "statx",             0, GlibcEntry_HandlerHook },
		{ "unlink",            0, GlibcEntry_HandlerHook },
		{ "unlinkat",          0, GlibcEntry_HandlerHook },
		{ "rename",            0, GlibcEntry_HandlerHook },
		{ "renameat",          0, GlibcEntry_HandlerHook },
		{ "renameat2",         0, GlibcEntry_HandlerHook },
		{ "link",              0, GlibcEntry_HandlerHook },
		{ "linkat",            0, GlibcEntry_HandlerHook },
		{ "symlink",           0, GlibcEntry_HandlerHook },
		{ "symlinkat",         0, GlibcEntry_HandlerHook },
		{ "readlink",          0, GlibcEntry_HandlerHook },
		{ "readlinkat",        0, GlibcEntry_HandlerHook },
		{ "truncate",          0, GlibcEntry_HandlerHook },
		{ "ftruncate",         0, GlibcEntry_HandlerHook },
		{ "mkdir",             0, GlibcEntry_HandlerHook },
		{ "mkdirat",           0, GlibcEntry_HandlerHook },
		{ "rmdir",             0, GlibcEntry_HandlerHook },
		{ "fork",              0, GlibcEntry_HandlerHook },
		{ "vfork",             0, GlibcEntry_HandlerHook },
		{ "clone",             0, GlibcEntry_HandlerHook },
		{ "clone3",            0, GlibcEntry_HandlerHook },
		{ "execve",            0, GlibcEntry_HandlerHook },
		{ "execveat",          0, GlibcEntry_HandlerHook },
		{ "dup",               0, GlibcEntry_HandlerHook },
		{ "dup2",              0, GlibcEntry_HandlerHook },
		{ "dup3",              0, GlibcEntry_HandlerHook },
		{ "pipe",              0, GlibcEntry_HandlerHook },
		{ "pipe2",             0, GlibcEntry_HandlerHook },
		{ "opendir",           0, GlibcEntry_HandlerHook },
		{ "fdopendir",         0, GlibcEntry_HandlerHook },
		{ "readdir",           0, GlibcEntry_HandlerHook },
		{ "closedir",          0, GlibcEntry_HandlerHook },
		{ "getdents64",        0, GlibcEntry_HandlerHook },
		{ "chdir",             0, GlibcEntry_HandlerHook },
		{ "fchdir",            0, GlibcEntry_HandlerHook },

		// --- Import slot (patcher stamps target's VA at blob+offset) ---
		{ "__errno_location",  0, GlibcEntry_ImportSlot  },
	},
};
