// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaDetoursSharedPosix.h" // Must be first

#include "UbaDetoursGoPosix.h"
#include "UbaFileMapping.h"
#include "UbaPlatform.h"
#include "UbaProcessStats.h"
#include "UbaProcessUtils.h"
#include "UbaProtocol.h"
#include "UbaStringBuffer.h"
#include "UbaTimer.h"
#include <sys/wait.h>
#include <dirent.h> 
#include <glob.h>
#include <dlfcn.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/xattr.h>

// undefs for mimalloc
#undef realpath
#undef malloc

#include <signal.h>
#include <ucontext.h>
#include <execinfo.h>
#include <sys/syscall.h>
#include <unistd.h>

#if PLATFORM_LINUX
#include <sys/prctl.h>
#include <sys/sysmacros.h>
#else
#include <crt_externs.h>
extern char** environ;
#endif

#define UBA_DETOUR_DEBUG 0//UBA_DEBUG

namespace uba
{
	#include "UbaFileMapping.inl"

	constexpr bool g_logToScreen = false;

	bool g_isInitialized;
	bool g_isCancelled;
	u32 g_processId;
	pid_t g_pid;
	void Deinit();
	bool TakeLockForRpc();

	SharedMemoryAllocatorHandle g_sharedMemoryAllocator;
	u8* g_sharedMemory;

	extern int g_comFd;
	extern SharedEvent* g_cancelEvent;
	extern SharedEvent* g_readEvent;
	extern SharedEvent* g_writeEvent;
	extern u8* g_messageMappingMem;
}

using namespace uba;

#define UBA_EXPORT __attribute__((visibility("default"))) 

#define DETOURED_FUNCTIONS \
	DETOURED_FUNCTION(chdir) \
	DETOURED_FUNCTION(fchdir) \
	DETOURED_FUNCTION(mkdir) \
	DETOURED_FUNCTION(mkdirat) \
	DETOURED_FUNCTION(rmdir) \
	DETOURED_FUNCTION(chroot) \
	DETOURED_FUNCTION(getcwd) \
	DETOURED_FUNCTION(getenv) \
	DETOURED_FUNCTION(setenv) \
	DETOURED_FUNCTION(unsetenv) \
	DETOURED_FUNCTION(realpath) \
	DETOURED_FUNCTION(readlink) \
	DETOURED_FUNCTION(readlinkat) \
	DETOURED_FUNCTION(read) \
	DETOURED_FUNCTION(pread) \
	DETOURED_FUNCTION(open) \
	DETOURED_FUNCTION(openat) \
	DETOURED_FUNCTION(creat) \
	DETOURED_FUNCTION(dup) \
	DETOURED_FUNCTION(dup2) \
	DETOURED_FUNCTION(close) \
	DETOURED_FUNCTION(fopen) \
	DETOURED_FUNCTION(fdopen) \
	DETOURED_FUNCTION(freopen) \
	DETOURED_FUNCTION(fchmod) \
	DETOURED_FUNCTION(fchmodat) \
	DETOURED_FUNCTION(fstat) \
	DETOURED_FUNCTION(faccessat) \
	DETOURED_FUNCTION(fstatat) \
	DETOURED_FUNCTION(futimens) \
	DETOURED_FUNCTION(fclose) \
	DETOURED_FUNCTION(mkstemp) \
	DETOURED_FUNCTION(mkstemp64) \
	DETOURED_FUNCTION(mkostemp) \
	DETOURED_FUNCTION(mkostemp64) \
	DETOURED_FUNCTION(mkstemps) \
	DETOURED_FUNCTION(mkostemps) \
	DETOURED_FUNCTION(opendir) \
	DETOURED_FUNCTION(fdopendir) \
	DETOURED_FUNCTION(dirfd) \
	DETOURED_FUNCTION(readdir) \
	DETOURED_FUNCTION(rewinddir) \
	DETOURED_FUNCTION(scandir) \
	DETOURED_FUNCTION(seekdir) \
	DETOURED_FUNCTION(telldir) \
	DETOURED_FUNCTION(closedir) \
	DETOURED_FUNCTION(stat) \
	DETOURED_FUNCTION(truncate) \
	DETOURED_FUNCTION(lstat) \
	DETOURED_FUNCTION(lseek) \
	DETOURED_FUNCTION(glob) \
	DETOURED_FUNCTION(chmod) \
	DETOURED_FUNCTION(rename) \
	DETOURED_FUNCTION(renameat) \
	DETOURED_FUNCTION(utimensat) \
	DETOURED_FUNCTION(remove) \
	DETOURED_FUNCTION(link) \
	DETOURED_FUNCTION(linkat) \
	DETOURED_FUNCTION(unlink) \
	DETOURED_FUNCTION(unlinkat) \
	DETOURED_FUNCTION(symlink) \
	DETOURED_FUNCTION(access) \
	DETOURED_FUNCTION(eaccess) \
	DETOURED_FUNCTION(posix_spawn) \
	DETOURED_FUNCTION(posix_spawnp) \
	DETOURED_FUNCTION(wait) \
	DETOURED_FUNCTION(waitpid) \
	DETOURED_FUNCTION(waitid) \
	DETOURED_FUNCTION(wait3) \
	DETOURED_FUNCTION(wait4) \
	DETOURED_FUNCTION(system) \
	DETOURED_FUNCTION(dlopen) \
	DETOURED_FUNCTION(dladdr) \
	DETOURED_FUNCTION(execv) \
	DETOURED_FUNCTION(execve) \
	DETOURED_FUNCTION(execvp) \
	DETOURED_FUNCTION(execl) \
	DETOURED_FUNCTION(execle) \
	DETOURED_FUNCTION(execlp) \
	DETOURED_FUNCTION(fork) \
	DETOURED_FUNCTION(vfork) \
	DETOURED_FUNCTION(popen) \
	DETOURED_FUNCTION(fgets) \
	DETOURED_FUNCTION(pclose) \
	DETOURED_FUNCTION(kill) \
	DETOURED_FUNCTION(exit) \
	DETOURED_FUNCTION(_exit) \
	DETOURED_FUNCTION(_Exit) \
	DETOURED_FUNCTION(sigaction) \
	DETOURED_FUNCTION_DEBUG \
	DETOURED_FUNCTION_LINUX \
	DETOURED_FUNCTION_MACOS \
	
// Used by cp and might need detour
// fadvise64
// copy_file_range

#if UBA_DETOUR_DEBUG && PLATFORM_LINUX
#define DETOURED_FUNCTION_DEBUG \
	DETOURED_FUNCTION(write) \
	DETOURED_FUNCTION(fwrite) \

#else
#define DETOURED_FUNCTION_DEBUG
#endif

#if PLATFORM_LINUX
#define DETOURED_FUNCTION_MACOS
#define DETOURED_FUNCTION_LINUX \
	DETOURED_FUNCTION(dup3) \
	DETOURED_FUNCTION(clone) \
	DETOURED_FUNCTION(fexecve) \
	DETOURED_FUNCTION(get_current_dir_name) \
	DETOURED_FUNCTION(fopen64) \
	DETOURED_FUNCTION(freopen64) \
	DETOURED_FUNCTION(secure_getenv) \
	DETOURED_FUNCTION(fcntl) \
	DETOURED_FUNCTION(fcntl64) \
	DETOURED_FUNCTION(__xstat) \
	DETOURED_FUNCTION(__xstat64) \
	DETOURED_FUNCTION(__lxstat) \
	DETOURED_FUNCTION(__lxstat64) \
	DETOURED_FUNCTION(__fxstat) \
	DETOURED_FUNCTION(__fxstat64) \
	DETOURED_FUNCTION(__fxstatat) \
	DETOURED_FUNCTION(__fxstatat64) \
	DETOURED_FUNCTION(pread64) \
	DETOURED_FUNCTION(open64) \
	DETOURED_FUNCTION(openat64) \
	DETOURED_FUNCTION(creat64) \
	DETOURED_FUNCTION(__open_2) \
	DETOURED_FUNCTION(__openat_2) \
	DETOURED_FUNCTION(__open64_2) \
	DETOURED_FUNCTION(__openat64_2) \
	DETOURED_FUNCTION(listxattr) \
	DETOURED_FUNCTION(stat64) \
	DETOURED_FUNCTION(lstat64) \
	DETOURED_FUNCTION(fstat64) \
	DETOURED_FUNCTION(scandir64) \
	DETOURED_FUNCTION(readdir64) \
	DETOURED_FUNCTION(fstatat64) \
	DETOURED_FUNCTION(fpathconf) \
	DETOURED_FUNCTION(pathconf) \
	DETOURED_FUNCTION(renameat2) \
	DETOURED_FUNCTION(syscall) \
	DETOURED_FUNCTION(statx) \

#else
#define DETOURED_FUNCTION_LINUX
#define DETOURED_FUNCTION_MACOS \
	DETOURED_FUNCTION(_NSGetExecutablePath) \
	DETOURED_FUNCTION(execvP) \

#endif

#if (PLATFORM_MAC)
	// On Apple platforms when interposing, we need to have a unique name of our function
	// While on Linux we need to use original name
	// This macro will prepend "uba_" to the mac versions of the functions
	// so they can be used with the interpose macro 
	#define UBA_WRAPPER(func) uba_##func
	#define TRUE_WRAPPER(func) func

	// This magic macro that actually does the hooking, aka interposing on Apple platforms
	#ifndef DYLD_INTERPOSE
	#define DYLD_INTERPOSE(_replacement,_replacee) \
		__attribute__((used)) static struct{ const void* replacement; const void* replacee; } _interpose_##_replacee \
			__attribute__ ((section ("__DATA,__interpose"))) = { (const void*)(unsigned long)&_replacement, (const void*)(unsigned long)&_replacee };
	#endif // DYLD_INTERPOSE
#else
	// Linux LD_PRELOAD path: UBA_WRAPPER(func) is `func` itself. Our exported
	// symbol shadows libc's, and True_<func> is populated via dlsym(RTLD_NEXT)
	// in PreInit().
	#define UBA_WRAPPER(func) func
	#define TRUE_WRAPPER(func) True_##func

	// Forward decls for glibc's _FORTIFY_SOURCE-rewrite targets. The libc headers redirect open()/openat() WITHOUT a mode arg to these names (bits/fcntl2.h). They're real exported libc symbols (T __open_2 et
	// al. in libc.so.6) but no public header declares them, so the `decltype(func)` in DETOURED_FUNCTION needs an explicit prototype.
	extern "C" int __open_2(const char* pathname, int flags);
	extern "C" int __openat_2(int dirfd, const char* pathname, int flags);
	extern "C" int __open64_2(const char* pathname, int flags);
	extern "C" int __openat64_2(int dirfd, const char* pathname, int flags);

	#define DETOURED_FUNCTION(func) \
		using Symbol_##func = decltype(func); \
		Symbol_##func* True_##func;
	DETOURED_FUNCTIONS
	#undef DETOURED_FUNCTION
#endif

#include "UbaBinaryParser.h"
#include "UbaDetoursGoPosix.h"

#if 0
#define	EPERM		 1	/* Operation not permitted */
#define	ENOENT		 2	/* No such file or directory */
#define	ESRCH		 3	/* No such process */
#define	EINTR		 4	/* Interrupted system call */
#define	EIO			 5	/* I/O error */
#define	ENXIO		 6	/* No such device or address */
#define	E2BIG		 7	/* Argument list too long */
#define	ENOEXEC		 8	/* Exec format error */
#define	EBADF		 9	/* Bad file number */
#define	ECHILD		10	/* No child processes */
#define	EAGAIN		11	/* Try again */
#define	ENOMEM		12	/* Out of memory */
#define	EACCES		13	/* Permission denied */
#define	EFAULT		14	/* Bad address */
#define	ENOTBLK		15	/* Block device required */
#define	EBUSY		16	/* Device or resource busy */
#define	EEXIST		17	/* File exists */
#define	EXDEV		18	/* Cross-device link */
#define	ENODEV		19	/* No such device */
#define	ENOTDIR		20	/* Not a directory */
#define	EISDIR		21	/* Is a directory */
#define	EINVAL		22	/* Invalid argument */
#define	ENFILE		23	/* File table overflow */
#define	EMFILE		24	/* Too many open files */
#define	ENOTTY		25	/* Not a typewriter */
#define	ETXTBSY		26	/* Text file busy */
#define	EFBIG		27	/* File too large */
#define	ENOSPC		28	/* No space left on device */
#define	ESPIPE		29	/* Illegal seek */
#define	EROFS		30	/* Read-only file system */
#define	EMLINK		31	/* Too many links */
#define	EPIPE		32	/* Broken pipe */
#define	EDOM		33	/* Math argument out of domain of func */
#define	ERANGE		34	/* Math result not representable */
#endif

void CloseCom();

namespace uba
{
	template<typename TrueFunc>
	void InitDetour(TrueFunc*& trueFunc, const char* func)
	{
		if (trueFunc)
			return;
		trueFunc = (TrueFunc*)dlsym(RTLD_NEXT, func);
		if (trueFunc)
			return;
		printf("dlsym failed on %s: %s\n", func, dlerror());
	}

#if PLATFORM_LINUX
	// t_disallowDetour is now a TLS-free expression (expands to DisallowDetourDepth()),
	// so it is safe to call on goroutine OS threads that lack a glibc TCB.
	#define UBA_INIT_DETOUR(func, ...) \
		if (!g_isDetouring || t_disallowDetour) \
		{ \
			InitDetour(True_##func, #func); \
			return TRUE_WRAPPER(func)(__VA_ARGS__); \
		}
#elif PLATFORM_MAC
	#define UBA_INIT_DETOUR(func, ...) \
		if (!g_isDetouring || t_disallowDetour) \
		{ \
			return TRUE_WRAPPER(func)(__VA_ARGS__); \
		}
#endif


	bool CanDetour(StringView file)
	{
		if (t_disallowDetour)
			return false;
		return g_rules->CanDetour(file, g_runningRemote);
	}

}




namespace uba {

int CreateDirFd(const SharedOpenPrep& prep, int flags, const char* funcName)
{
	StringBuffer<> forHash(prep.fileName);
	if (forHash.count == 1)
		forHash.Resize(0);
	if (CaseInsensitiveFs)
		forHash.MakeLower();
	DirHash hash(forHash);

	DirInfo* newDirInfo = new DirInfo();
	{
		SCOPED_WRITE_LOCK(g_directoryTable.m_lookupLock, lookLock);
		auto dirInsres = g_directoryTable.m_lookup.try_emplace(hash.key, g_memoryBlock);
		DirectoryTable::Directory& dir = dirInsres.first->second;
		if (dirInsres.second)
			if (g_directoryTable.EntryExistsNoLock(hash.key, forHash) != DirectoryTable::Exists_No)
				Rpc_UpdateDirectory(hash.key, prep.fileName.data, prep.fileName.count, false);
		g_directoryTable.PopulateDirectory(hash.open, dir);

		SCOPED_READ_LOCK(dir.lock, dirLock);
		newDirInfo->fileTableOffsets.resize(dir.files.size());
		u32 i = 0;
		for (auto& pair : dir.files)
			newDirInfo->fileTableOffsets[i++] = pair.second;
	}

	int fd = TRUE_WRAPPER(open)("/dev/null", O_RDONLY);

	auto& dh = CreateFileTableEntry(fd, prep, true, funcName, prep.fileName.data);
	dh.fileObject->dirInfo = newDirInfo;
	DEBUG_LOG_DETOURED(funcName, "(DIR) %s (%s) -> %i", prep.fileName.data, OpenFlagsToString(flags).data, fd);
	return fd;
}
} // namespace uba



template<typename TrueOpen>
FILE* Shared_fopen(const char* funcName, const char* path, const char* mode, const char* trueOpenName, const TrueOpen& trueOpen)
{
	bool p = strchr(mode, '+');
	//bool b = strchr(mode, 'b');
	//bool t = strchr(mode, 't');

	int flags = 0;
	if (strchr(mode, 'r'))
	{
		if (p)
			flags = O_RDWR;
		else
			flags = O_RDONLY | O_NONBLOCK;
	}
	else if (strchr(mode, 'w'))
	{
		flags = O_CREAT | O_TRUNC;
		if (p)
			flags |= O_RDWR;
		else
			flags |= O_WRONLY;
	}
	else if (strchr(mode, 'a'))
	{
		flags = O_CREAT | O_APPEND;
		if (p)
			flags |= O_RDWR;
		else
			flags |= O_WRONLY;
	}

	int openMode = S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH;
	int fd = Shared_open(trueOpenName, path, flags, openMode, trueOpen);
	if (fd == -1)
	{
		DEBUG_LOG_DETOURED(funcName, "(%s) -> FAILED", path);
		return nullptr;
	}


	TimerScope ts(g_kernelStats.createFile);
	FILE* res = TRUE_WRAPPER(fdopen)(fd, mode);
	ts.Leave();

	DEBUG_LOG_TRUE(funcName, "%i (%s %s) -> %p", fd, path, mode, res);
	return res;
}

// LD_PRELOAD's snapshot lambda for Shared_close: dup → fstat → close(dup)
// using the libc TRUE_WRAPPERs so it observes any post-close fflush traffic
// and runs unmolested by recursive detour entry. Returns false if anything
// failed (caller proceeds with best-effort defaults).
inline bool ldpreload_snapshot(int fd, u64& outSize, u64& outLastWritten, u32& outAttributes)
{
	int dupFd = TRUE_WRAPPER(dup)(fd);
	if (dupFd == -1)
		return false;
	struct stat attr;
	int rc = TRUE_WRAPPER(fstat)(dupFd, &attr);
	TRUE_WRAPPER(close)(dupFd);
	if (rc != 0)
		return false;
	outSize = attr.st_size;
	outLastWritten = FromTimeSpec(attr.st_mtimespec);
	outAttributes = attr.st_mode;
	return true;
}

// Shared_freopen implements the bookkeeping half of POSIX freopen.
//
// freopen preserves the caller's FILE* identity while closing the old fd and
// opening a new one — we cannot decompose it as close+fopen without mutating
// the pointer. So we reuse Shared_prepareOpen's decision tree (path
// normalization, dirtable checks, remote staging-path translation via
// Rpc_CreateFileW, preload for O_APPEND/O_RDWR) and then dispatch to the
// real freopen with prep.tempFileName — the same translated path Shared_open
// would have used. This is what makes freopen work remotely.
//
// Sequence:
//   1. Flush the stream and retire the old fd's UBA bookkeeping via
//      Shared_close with a no-op trueClose — glibc's freopen performs the
//      actual close of oldFd internally.
//   2. Run Shared_prepareOpen on (file, flags-derived-from-mode).
//   3. Dispatch on prep.action:
//        Error        -> errno + nullptr
//        NoDetour     -> trueFreopen(file, mode, stream), TrackInput
//        Proc         -> trueFreopen(file, mode, stream)
//        DirectoryFd  -> EISDIR + nullptr (freopen cannot yield a dir stream)
//        Unsupported  -> nullptr (UBA_ASSERTF already fired in prepare)
//        NormalOpen   -> trueFreopen(prep.tempFileName, mode, stream),
//                        write preload to raw fd (matching Shared_open),
//                        TrackInput, CreateFileTableEntry on fileno(result),
//                        Rpc_RegisterFileForWrite if isWrite.
template<typename TrueFreopen, typename TrueOpen>
FILE* Shared_freopen(const char* funcName, const char* file, const char* mode, FILE* stream, const TrueFreopen& trueFreopen, const TrueOpen& trueOpen)
{
	// Derive kernel-flag intent from the mode string (same mapping as Shared_fopen).
	bool p = strchr(mode, '+');
	int flags = 0;
	if (strchr(mode, 'r'))
		flags = p ? O_RDWR : (O_RDONLY | O_NONBLOCK);
	else if (strchr(mode, 'w'))
		flags = O_CREAT | O_TRUNC | (p ? O_RDWR : O_WRONLY);
	else if (strchr(mode, 'a'))
		flags = O_CREAT | O_APPEND | (p ? O_RDWR : O_WRONLY);

	int openMode = S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH;

	// Flush stdio buffers and retire old fd's UBA bookkeeping before the real
	// freopen closes it. Shared_close with a no-op trueClose — glibc will
	// close oldFd itself once we call trueFreopen below.
	int oldFd = fileno(stream);
	fflush(stream);
	Shared_close(funcName, oldFd, []() { return 0; }, ldpreload_snapshot);

	SharedOpenPrep prep;
	Shared_prepareOpen(funcName, file, flags, openMode, trueOpen, prep);

	#if UBA_DEBUG_LOG_ENABLED
	const char* isWriteStr = prep.isWrite ? " WRITE" : ""; (void)isWriteStr;
	#endif

	switch (prep.action)
	{
	case SharedOpenAction::Error:
		errno = prep.err;
		return nullptr;

	case SharedOpenAction::NoDetourFallback:
	{
		TimerScope ts(g_kernelStats.createFile);
		FILE* res = trueFreopen(file, mode, stream);
		ts.Leave();
		DEBUG_LOG_TRUE(funcName, "NODETOUR%s (%s, %s) -> %p", isWriteStr, file, mode, res);
		if (res)
			TrackInput(prep.fileName);
		return res;
	}

	case SharedOpenAction::ProcFallback:
	{
		FILE* res = trueFreopen(file, mode, stream);
		DEBUG_LOG_TRUE(funcName, "NODETOUR (%s, %s) -> %p", file, mode, res);
		return res;
	}

	case SharedOpenAction::DirectoryFd:
	{
		errno = EISDIR;
		DEBUG_LOG_DETOURED(funcName, "(DIR-REJECT) %s -> nullptr (EISDIR)", prep.fileName.data);
		return nullptr;
	}

	case SharedOpenAction::UnsupportedFail:
		return nullptr;

	case SharedOpenAction::NormalOpen:
	{
		// Writes MUST carry a closeId — without it Shared_close silently skips
		// Rpc_UpdateCloseHandle and the staging file never gets finalized (content
		// appears truncated or empty from the build's point of view).
		UBA_ASSERTF(!prep.isWrite || prep.closeId != 0,
			"%s: NormalOpen write path produced closeId=0 for %s (mode=%s) — Rpc_UpdateCloseHandle will be skipped",
			funcName, prep.fileName.data, mode);

		TimerScope ts(g_kernelStats.createFile);
		FILE* res = trueFreopen(prep.tempFileName, mode, stream);
		ts.Leave();

		if (!res)
		{
			DEBUG_LOG_TRUE(funcName, "%s%s (%s) %s -> nullptr (%s)", file, isWriteStr, prep.tempFileName, mode, strerror(errno));
			return nullptr;
		}

		int fd = fileno(res);
		DEBUG_LOG_TRUE(funcName, "%s%s (%s) %s -> %p fd=%i closeId=%i", file, isWriteStr, prep.tempFileName, mode, res, fd, prep.closeId);

		// glibc's freopen is specified to preserve the FILE* identity; Linux
		// typically preserves the fd number too (via dup2 internally). If glibc's
		// internal dup2/close went through our detours we'd have a ghost entry
		// at `fd` already — CreateFileTableEntry's collision assert will catch it,
		// but we verify up front so the message points at freopen.
		{
			SCOPED_READ_LOCK(g_fileHandlesLock, lock);
			UBA_ASSERTF(g_fileHandles.find(fd) == g_fileHandles.end(),
				"%s: fd=%i already has a g_fileHandles entry after trueFreopen (%s) — "
				"glibc's internal open/dup2/close went through detours and double-registered",
				funcName, fd, prep.tempFileName);
		}

		if (auto toWrite = prep.dataToWrite.size())
		{
			int wrres = write(fd, prep.dataToWrite.data(), toWrite);
			UBA_ASSERT(wrres == (int)toWrite);
		}

		TrackInput(prep.fileName);
		CreateFileTableEntry(fd, prep, false, funcName, prep.tempFileName);
		if (prep.isWrite)
			Rpc_RegisterFileForWrite(prep.fileName, prep.fileNameKey);

		return res;
	}
	}
	return nullptr;
}

template<typename True_fstat>
int Shared_fstat(const char* funcName, int fd, struct stat* attr, const True_fstat& trueFstat)
{
	//if (!g_isDetouring || t_disallowDetour)
	//	return trueFstat(fd, attr);

	SCOPED_READ_LOCK(g_fileHandlesLock, lock);
	auto findIt = g_fileHandles.find(fd);
	if (findIt == g_fileHandles.end())
	{
		TimerScope ts(g_kernelStats.getFileInfo);
		int res = trueFstat(fd, attr);
		ts.Leave();
		DEBUG_LOG_TRUE(funcName, "(%i) NODETOUR (size: %llu) -> %i (%s)", fd, attr->st_size, res, StrError(res, errno));
		return res;
	}

	FileObject& fo = *findIt->second.fileObject;
	FileInfo& fi = *fo.fileInfo;

	if (fo.desiredAccess & AccessFlag_Write)
	{
		TimerScope ts(g_kernelStats.getFileInfo);
		int res = trueFstat(fd, attr);
		ts.Leave();
		DEBUG_LOG_TRUE(funcName, "(%i) AFW (%s size: %llu) -> %i (%s)", fd, fi.originalName, attr->st_size, res, StrError(res, errno));
		return res;
	}

	FileAttributes fileAttr = {};
	const char* realName = Shared_GetFileAttributes(fileAttr, ToView(fi.originalName));

	int res = fileAttr.lastError == 0 ? 0 : -1;

	DEBUG_LOG_DETOURED(funcName, "(%i) (%s size: %llu id: %llu dev: %u) -> %i (%s)", fd, fi.originalName, fileAttr.data.st_size, fileAttr.data.st_ino, fileAttr.data.st_dev, res, StrError(res, fileAttr.lastError));

#if UBA_SUPPORT_SYMLINKS
	UBA_ASSERT(!IsSymlink(fileAttr.data.st_mode));
#endif

	errno = fileAttr.lastError;
	if (res == 0)
		memcpy(attr, &fileAttr.data, sizeof(struct stat));

	// Dirtable overlay marks files currently open-for-write with size =
	// InvalidValue (= 0x7ffffffff, ~34 GiB) as a "size unknown" sentinel
	// (see UbaDirectoryTableHolder::AddOverlayFile). Letting that escape
	// to userspace makes GNU cp's sparse-aware fast-path ftruncate the
	// destination to 34 GiB, propagating the sentinel to other readers
	// and tripping Rpc_UpdateCloseHandle's `fileSize != InvalidValue`
	// assert when the destination is closed (selinux/sed-cp chain exit
	// 245). Fall back to the kernel's real fstat — by the time we're
	// reading the file, the writer has typically closed and the on-disk
	// size is correct; if not, the partial-write content is what cp
	// would copy regardless.
	if (res == 0 && attr->st_size == (off_t)InvalidValue)
	{
		struct stat realAttr;
		if (trueFstat(fd, &realAttr) == 0)
		{
			attr->st_size = realAttr.st_size;
			DEBUG_LOG_DETOURED(funcName, "(%i) overlay-size=InvalidValue, kernel size=%lld", fd, (long long)attr->st_size);
		}
		else
		{
			attr->st_size = 0;
			DEBUG_LOG_DETOURED(funcName, "(%i) overlay-size=InvalidValue, kernel fstat failed -> 0", fd);
		}
	}

	// Diagnostic: catch the case where the dirtable overstates a file's size.
	// If clang (or any reader) fstats and gets size N, then mmap()s N bytes,
	// kernel mapping = ceil(N/page) pages. If the *real* file is smaller,
	// reading bytes past the real EOF SIGBUSes with BUS_ADRERR — exactly the
	// pattern we see on `*_extension_atoms.pb.o` compiles. Compare to the
	// kernel's truth on every detoured fstat that returns success and yell
	// loudly on mismatch (only when UBA's value is LARGER — kernel-larger is
	// fine, just exposes less of the file). Skipped under VFS / remote.
	//
	// Diagnose-only: emit to the per-process UBA debug log via
	// DEBUG_LOG_DETOURED. Do NOT open() any /tmp file from here. We're
	// holding a READ lock on g_fileHandlesLock (line 603); ::open routes
	// through Shared_open -> CreateFileTableEntry which takes the WRITE
	// lock on the same RW lock. Same-thread reader-to-writer = deadlock.
	// (py3-launcher hung in ReaderWriterLock::EnterSlow chasing this.)
	if (res == 0 && !g_runningRemote && !IsVfsEnabled() && !S_ISDIR(attr->st_mode))
	{
		struct stat truthAttr;
		if (trueFstat(fd, &truthAttr) == 0 && attr->st_size > truthAttr.st_size)
		{
			DEBUG_LOG_DETOURED(funcName, "(%i) UBA size %lld > kernel size %lld for %s — mmap past EOF will SIGBUS",
				fd, (long long)attr->st_size, (long long)truthAttr.st_size, fi.originalName);
		}
	}

	#if UBA_DEBUG_VALIDATE
	if (!g_runningRemote && !IsVfsEnabled())
	{
		struct stat attr2;
		int res2 = trueFstat(fd, &attr2);
		UBA_ASSERTF(res == res2, "fstat: return value differs for %s (%i vs %i)", fi.originalName, res, res2);
		if (res != -1)
		{
			bool isDir = S_ISDIR(attr->st_mode);
			UBA_ASSERTF(isDir == S_ISDIR(attr2.st_mode), "fstat: isDir not matching");
			//UBA_ASSERT(attr->st_mode == attr2.st_mode);
			//UBA_ASSERT(attr->st_dev == attr2.st_dev)
			UBA_ASSERTF(attr->st_ino == attr2.st_ino, "fstat: st_ino mismatch for %s (%llu vs %llu)", fi.originalName, attr->st_ino, attr2.st_ino);
			UBA_ASSERTF(isDir || attr->st_size == attr2.st_size, "fstat: size not matching");
			UBA_ASSERTF(isDir || FromTimeSpec(attr->st_mtimespec) == FromTimeSpec(attr2.st_mtimespec), "fstat: st_mtim mismatch for %s (%llu vs %llu)", fi.originalName, FromTimeSpec(attr->st_mtimespec), FromTimeSpec(attr2.st_mtimespec));
		}
		else
		{
			UBA_ASSERTF(fileAttr.lastError == errno, "fstat: error not matching");
		}
	}
	#endif

	return res;
}

template<typename True_stat>
int Shared_stat(const char* funcName, const char* file, struct stat* attr, const True_stat& trueStat, bool followSymlink = true)
{
	file = ResolveProcSelfFd(file);
	StringBuffer<> fixedFile;
	bool fixPathOk = FixPath(fixedFile, file);
	if (!fixPathOk || fixedFile.Equals("/") || !CanDetour2(fixedFile))
	{
		TimerScope ts(g_kernelStats.getFileInfo);
		// Hand the kernel an absolute path when one is available; only
		// fall back to the raw user path when FixPath itself failed.
		const char* kernelPath = fixPathOk ? fixedFile.data : file;
		int res = trueStat(kernelPath, attr);
		return res;
	}

	UBA_ASSERTF(fixedFile.count, "FixPath failed with %s", file);

	if (g_runningRemote && fixedFile.StartsWith(g_exeDir.data))
	{
		StringBuffer<> temp;
		temp.Append(g_virtualApplicationDir).Append(fixedFile.data + g_exeDir.count);
		fixedFile.Clear().Append(temp);
	}

	DevirtualizePath(fixedFile);

	FileAttributes fileAttr;
	const char* realName = Shared_GetFileAttributes(fileAttr, fixedFile, followSymlink);

	int res = fileAttr.lastError == 0 ? 0 : -1;

	DEBUG_LOG_DETOURED(funcName, "%s (%s size: %llu id: %llu dev: %u mode: %u)-> %i (%s)", file, realName, fileAttr.data.st_size, fileAttr.data.st_ino, fileAttr.data.st_dev, fileAttr.data.st_mode, res, StrError(res, fileAttr.lastError));

	if (res == 0) // If success and original path had ".." in path, we need to verify that the path that leads to the ".." actually exists.
	{
#if UBA_SUPPORT_SYMLINKS
		UBA_ASSERT(!IsSymlink(fileAttr.data.st_mode));
#endif

		// TODO: handle multiple ".." spread out in the path
		const tchar* dotdot;
		if (Contains(file, "..", false, &dotdot))
		{
			StringBuffer<> tempPath;
			tempPath.Append(file, dotdot - file);
			struct stat tempAttr;
			int tempRes = Shared_stat("stat(dotdot)", tempPath.data, &tempAttr, trueStat);
			if (tempRes != 0)
				return tempRes;
		}

	}

	errno = fileAttr.lastError;

	if (res == 0) // This check is important.. dont write to attr unless success. (some programs rely on that)
		memcpy(attr, &fileAttr.data, sizeof(fileAttr.data));

	// Same InvalidValue-sentinel fallback as Shared_fstat — see comment
	// there. Stat-by-path here also goes through Rpc_GetEntryInformation,
	// so an overlay entry with size=InvalidValue lands here as st_size =
	// 0x7ffffffff. Fall back to the kernel's view via trueStat.
	if (res == 0 && attr->st_size == (off_t)InvalidValue)
	{
		struct stat realAttr;
		if (trueStat(file, &realAttr) == 0)
		{
			attr->st_size = realAttr.st_size;
			DEBUG_LOG_DETOURED(funcName, "%s overlay-size=InvalidValue, kernel size=%lld", file, (long long)attr->st_size);
		}
		else
		{
			attr->st_size = 0;
			DEBUG_LOG_DETOURED(funcName, "%s overlay-size=InvalidValue, kernel stat failed -> 0", file);
		}
	}

	#if UBA_DEBUG_VALIDATE
	if (!g_runningRemote && !IsVfsEnabled() && *file)
	{
		struct stat attr2;
		int res2 = trueStat(file, &attr2);
		UBA_ASSERTF(res == res2, "%s: return value differs for %s (cached %i vs actual %i) [fixed: %s]", funcName, file, res, res2, fixedFile.data, StrError(res2, errno));
		if (res == 0)
		{
			bool isDir = S_ISDIR(attr->st_mode);
			UBA_ASSERT(isDir == S_ISDIR(attr2.st_mode));
			//UBA_ASSERT(attr->st_mode == attr2.st_mode);
			//UBA_ASSERT(attr->st_dev == attr2.st_dev)
			UBA_ASSERTF(attr->st_ino == attr2.st_ino, "stat: st_ino mismatch for %s (%llu vs %llu)", file, attr->st_ino, attr2.st_ino);
			UBA_ASSERT(isDir || attr->st_size == attr2.st_size);
			UBA_ASSERTF(isDir || FromTimeSpec(attr->st_mtimespec) == FromTimeSpec(attr2.st_mtimespec), "stat: st_mtim mismatch for %s (%llu vs %llu)", file, FromTimeSpec(attr->st_mtimespec), FromTimeSpec(attr2.st_mtimespec));
		}
		else
		{
			UBA_ASSERTF(fileAttr.lastError == errno || ((fileAttr.lastError == ENOTDIR || fileAttr.lastError == ENOENT) && (errno == ENOTDIR || errno == ENOENT))
				, "Detoured stat returned a different error. Returned %i (%s) but should return %i (%s)", fileAttr.lastError, strerror(fileAttr.lastError), errno, strerror(errno));
		}
	}
	#endif
	return res;
}


#if PLATFORM_LINUX
int Shared_statx(const char* funcName, int dirfd, const char* pathname, int flags, unsigned int mask, struct statx* statxbuf)
{
	pathname = ResolveProcSelfFd(pathname);
	StringBuffer<> temp;
	const char* resolvedPath = ResolvePath(dirfd, pathname, temp);
	if (!resolvedPath)
	{
		int res = (int)TRUE_WRAPPER(syscall)(SYS_statx, dirfd, pathname, flags, mask, statxbuf);
		DEBUG_LOG_TRUE("syscall.statx", "(NODETOUR) %s -> %d", pathname, res);
		return res;
	}
	bool trueStatCalled = false;
	struct stat st;
	int res = Shared_stat(funcName, resolvedPath, &st, [&](const char* path, struct stat*) -> int
		{
			trueStatCalled = true;
			return (int)TRUE_WRAPPER(syscall)(SYS_statx, AT_FDCWD, path, flags, mask, statxbuf);
		});
	if (trueStatCalled)
		return res;
	if (res != 0)
		return res;

	memset(statxbuf, 0, sizeof(*statxbuf));
	statxbuf->stx_mask       = STATX_BASIC_STATS;
	statxbuf->stx_blksize    = (u32)st.st_blksize;
	statxbuf->stx_nlink      = (u32)st.st_nlink;
	statxbuf->stx_uid        = st.st_uid;
	statxbuf->stx_gid        = st.st_gid;
	statxbuf->stx_mode       = (u16)st.st_mode;
	statxbuf->stx_ino        = st.st_ino;
	statxbuf->stx_size       = (u64)st.st_size;
	statxbuf->stx_blocks     = (u64)st.st_blocks;
	statxbuf->stx_atime      = { st.st_atim.tv_sec, (u32)st.st_atim.tv_nsec };
	statxbuf->stx_mtime      = { st.st_mtim.tv_sec, (u32)st.st_mtim.tv_nsec };
	statxbuf->stx_ctime      = { st.st_ctim.tv_sec, (u32)st.st_ctim.tv_nsec };
	statxbuf->stx_rdev_major = major(st.st_rdev);
	statxbuf->stx_rdev_minor = minor(st.st_rdev);
	statxbuf->stx_dev_major  = major(st.st_dev);
	statxbuf->stx_dev_minor  = minor(st.st_dev);
	return res;
}
#endif

//template<typename True_stat>
// strict=true honours R_OK/W_OK/X_OK against the directory-table mode bits as POSIX
// access(2)/eaccess(3) require. Used by the eaccess wrapper because callers (notably
// bash's PATH search) rely on X_OK actually rejecting non-executable files.
int Shared_access(const char* funcName, const char* pathname, int mode, bool strict = false)
{
	pathname = ResolveProcSelfFd(pathname);
	StringView original(ToView(pathname));

	StringBuffer<> fixedPath;
	bool fixPathOk = FixPath(fixedPath, original);
	if (!fixPathOk || fixedPath.StartsWith("/proc") || !CanDetour2(fixedPath))
	{
		TimerScope ts(g_kernelStats.getFileInfo);
		// If FixPath produced an absolute path, hand that to the kernel
		// (kernel cwd may differ from g_virtualWorkingDir). Only fall back
		// to the raw user path when FixPath itself failed — there's no
		// absolute form available in that case.
		const char* kernelPath = fixPathOk ? fixedPath.data : original.data;
		auto res = TRUE_WRAPPER(access)(kernelPath, mode);
		ts.Leave();
		DEBUG_LOG_TRUE(funcName, "%s %i -> %i (%s)", kernelPath, mode, res, StrError(res, errno));
		return res;
	}

	bool checkIfDir = false;
	StringBuffer<> temp;
	if (g_runningRemote && fixedPath.StartsWith(g_exeDir.data))
	{
		temp.Append(g_virtualApplicationDir).Append(fixedPath.data + g_exeDir.count);

		if (temp.count == g_virtualApplicationDir.count) // Remove last slash from temp if this is a access call for the actual applicaiton directory
		{
			checkIfDir = true;
			temp.Resize(temp.count - 1);
		}
		fixedPath.Clear().Append(temp);
	}

	DevirtualizePath(fixedPath);

	if (!CanDetour(original))
	{
		TimerScope ts(g_kernelStats.getFileInfo);
		// fixedPath has been FixPath'd + DevirtualizePath'd above; pass it.
		auto res = TRUE_WRAPPER(access)(fixedPath.data, mode);
		ts.Leave();
		DEBUG_LOG_TRUE(funcName, "%s %i -> %i (%s)", fixedPath.data, mode, res, StrError(res, errno));
		return res;
	}

	FileAttributes attr;
	bool followSymlink = true;
	const char* realName = Shared_GetFileAttributes(attr, fixedPath, followSymlink, checkIfDir);

	int res = attr.lastError == 0 ? 0 : -1;

	// Strict mode (eaccess): apply each requested permission bit against st_mode the way
	// POSIX access(2) does. UBA's directory table fills st_uid/st_gid with the current
	// process's uid/gid, so the owner bits are what apply for every check (matches what
	// a real eaccess would compute when the caller owns the file). Skip the check for
	// directories — caller wants traverse permission, which we always grant for entries
	// in the table.
	if (strict && res == 0 && S_ISREG(attr.data.st_mode))
	{
		const u32 m = attr.data.st_mode;
		bool deny = false;
		if ((mode & X_OK) && !(m & (S_IXUSR | S_IXGRP | S_IXOTH))) deny = true;
		if ((mode & R_OK) && !(m & (S_IRUSR | S_IRGRP | S_IROTH))) deny = true;
		if ((mode & W_OK) && !(m & (S_IWUSR | S_IWGRP | S_IWOTH))) deny = true;
		if (deny)
		{
			errno = EACCES;
			DEBUG_LOG_DETOURED(funcName, "%s %i (%s mode: %o) -> -1 (EACCES)", original.data, mode, realName, m);
			return -1;
		}
	}

	DEBUG_LOG_DETOURED(funcName, "%s %i (%s mode: %o) -> %i %s", original.data, mode, realName, attr.data.st_mode, res, StrError(res, attr.lastError));

	#if UBA_DEBUG_VALIDATE
	if (!g_runningRemote)
	{
		//errno = 0;
		auto res2 = TRUE_WRAPPER(access)(realName, mode);
		//int eo = errno;
		
		DEBUG_LOG_DETOURED(funcName, "%s %i (%s) -> %i %s", original.data, mode, realName, res, StrError(res, attr.lastError));
		
		UBA_ASSERTF(res2 == res, "MISMATCH OF RESULTS for %s - %i %i (err = %s) (exedir %s)", realName, res2, res, StrError(res, attr.lastError), g_exeDir.data);
		//UBA_ASSERTF(eo == attr.lastError, "MISMATCH OF ERRORS for %s - %i %i", realName, eo, attr.lastError);
	}
	#endif
	
	errno = attr.lastError;
	return res;
}


// Detoured functions
#if PLATFORM_MAC
//extern "C" {
//char* realpath$DARWIN_EXTSN(const char* path, char* resolved_path);
//}
UBA_EXPORT int UBA_WRAPPER(_NSGetExecutablePath)(char* buf, uint32_t* bufsize)
{
	if (!g_isDetouring)
	{
		DEBUG_LOG_TRUE("NSGetExecutablePath", "");
		return TRUE_WRAPPER(_NSGetExecutablePath)(buf, bufsize);
	}
	if (bufsize == nullptr)
		return -1;
	const uint32_t requiredBufsize = g_virtualApplication.count + 1;
	const uint32_t initialBufsize = *bufsize;
	*bufsize = requiredBufsize;
	if (initialBufsize < requiredBufsize)
		return -1;
	if (buf != nullptr)
		memcpy(buf, g_virtualApplication.data, requiredBufsize);
	DEBUG_LOG_DETOURED("NSGetExecutablePath", "%s", buf);
	return 0;
}

//UBA_EXPORT int UBA_WRAPPER(_NSGetEnviron)(char* buf, uint32_t* bufsize)
//{
//int res = TRUE_WRAPPER(_NSGetEnviron)(buf, bufsize);
//printf("%s for %s\n", __func__, buf);
//return TRUE_WRAPPER(_NSGetEnviron)(buf, bufsize);
//}
//extern "C" char* UBA_WRAPPER(realpath$DARWIN_EXTSN)(const char* path, char* resolved_path)
//{
//printf(">>>>>> uba_realpathDARWIN: %s\n", path);
//char* res = TRUE_WRAPPER(realpath$DARWIN_EXTSN)(path, resolved_path);
//printf("<<<<< uba_realpathDARWIN: %s\n", strlen(resolved_path) > 0 ? resolved_path : "(NULL)");
//
//return res;
//}
#endif


UBA_EXPORT int UBA_WRAPPER(chdir)(const char* path)
{
	UBA_INIT_DETOUR(chdir, path);
	if (path == nullptr || *path == '\0')
	{
		errno = ENOENT;
		DEBUG_LOG_TRUE("chdir", "(BAD_PATH) -> -1");
		return -1;
	}
	return Shared_chdir("chdir", path, errno);
}

UBA_EXPORT int UBA_WRAPPER(fchdir)(int fd)
{
	UBA_INIT_DETOUR(fchdir, fd);
	return Shared_fchdir(fd, errno);
}

UBA_EXPORT int UBA_WRAPPER(mkdir)(const char* path, mode_t mode)
{
	UBA_INIT_DETOUR(mkdir, path, mode);
	int err = 0;
	int rc = Shared_mkdir("mkdir", path, mode, err, [](const char* p, mode_t m) { return TRUE_WRAPPER(mkdir)(p, m); });
	if (rc == -1 && err)
		errno = err;
	return rc;
}

UBA_EXPORT int UBA_WRAPPER(mkdirat)(int dirfd, const char* path, mode_t mode)
{
	UBA_INIT_DETOUR(mkdirat, dirfd, path, mode);
	StringBuffer<> temp;
	if (const char* resolved = ResolvePath(dirfd, path, temp))
	{
		int err = 0;
		int rc = Shared_mkdir("mkdirat", resolved, mode, err, [](const char* p, mode_t m) { return TRUE_WRAPPER(mkdir)(p, m); });
		if (rc == -1 && err)
			errno = err;
		return rc;
	}
	UBA_ASSERT(!g_runningRemote);
	int res = TRUE_WRAPPER(mkdirat)(dirfd, path, mode);
	DEBUG_LOG_TRUE("mkdirat", "(%i) %s -> %i", dirfd, path, res);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(rmdir)(const char* path)
{
	UBA_INIT_DETOUR(rmdir, path);
	int err = 0;
	int rc = Shared_rmdir("rmdir", path, err, [](const char* p) { return TRUE_WRAPPER(rmdir)(p); });
	if (rc == -1 && err)
		errno = err;
	return rc;
}

UBA_EXPORT int UBA_WRAPPER(chroot)(const char* path)
{
	UBA_INIT_DETOUR(chroot, path);
	UBA_ASSERTF(false, "chroot not implemented");
	return TRUE_WRAPPER(chroot)(path);
}

UBA_EXPORT char* UBA_WRAPPER(getcwd)(char* buf, size_t size)
{
	UBA_INIT_DETOUR(getcwd, buf, size);

	// g_virtualWorkingDir always ends with '/' (required by FixPath2), but
	// POSIX getcwd() must NOT return a trailing slash except for root "/".
	u32 len = g_virtualWorkingDir.count;
	if (len > 1 && g_virtualWorkingDir.data[len - 1] == '/')
		--len;

	if (size == 0)
	{
		if (buf == nullptr)
		{
			buf = (char*)malloc(len + 1);
			memcpy(buf, g_virtualWorkingDir.data, len);
			buf[len] = 0;
			DEBUG_LOG_DETOURED("getcwd", "(null) -> %s ", buf);
			return buf;
		}

		errno = EINVAL;
		DEBUG_LOG_DETOURED("getcwd", "(null) -> null (EINVAL)");
		return nullptr;
	}
	if (size < len + 1)
	{
		DEBUG_LOG_DETOURED("getcwd", "-> null (Buffer too small: %u)", u32(size));
		errno = ERANGE;
		return nullptr;
	}
	if (!buf)
		buf = (char*)malloc(size);

	memcpy(buf, g_virtualWorkingDir.data, len);
	buf[len] = 0;
	DEBUG_LOG_DETOURED("getcwd", "%s -> %p", buf, buf);
	return buf;
}

UBA_EXPORT char* UBA_WRAPPER(getenv)(const char* name)
{
	UBA_INIT_DETOUR(getenv, name);
	auto res = TRUE_WRAPPER(getenv)(name);
	DEBUG_LOG_TRUE("getenv", "(%s) -> %s", name, res ? res : "<null>");
	return res;
}

UBA_EXPORT int UBA_WRAPPER(setenv)(const char* name, const char* value, int replace)
{
	UBA_INIT_DETOUR(setenv, name, value, replace);
	auto res = TRUE_WRAPPER(setenv)(name, value, replace);
	DEBUG_LOG_TRUE("setenv", "(%s) -> %s (%i)", name, value, res);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(unsetenv)(const char* name)
{
	UBA_INIT_DETOUR(unsetenv, name);
	auto res = TRUE_WRAPPER(unsetenv)(name);
	DEBUG_LOG_TRUE("unsetenv", "(%s) -> (%i)", name, res);
	return res;
}

UBA_EXPORT char* UBA_WRAPPER(realpath)(const char* path, char* resolved_path)
{
	UBA_INIT_DETOUR(realpath, path, resolved_path);

	if (!g_runningRemote && !IsVfsEnabled())
	{
		if (!resolved_path) // TODO: This is weird.. it seems like newly built uba uses old glibc?
			resolved_path  = (char*)malloc(PATH_MAX);
		auto res = TRUE_WRAPPER(realpath)(path, resolved_path);
		DEBUG_LOG_TRUE("realpath", "(%s) -> %s (%s)", path, res, StrError(res == 0 ? -1 : 0, errno));
		return res;
	}

	// TODO
	// TODO We know this might blow up... it doesn't really resolve any links
	// TODO
	StringBuffer<> fixedPath;
	FixPath(fixedPath, path);

	StringBuffer<> devirtualizedPath(fixedPath);
	DevirtualizePath(devirtualizedPath);

	FileAttributes fileAttr;
	Shared_GetFileAttributes(fileAttr, devirtualizedPath);

	if (!fileAttr.exists)
	{
		errno = ENOENT;
		DEBUG_LOG_DETOURED("realpath", "(%s) -> nullptr (ENOENT)", path);
		return nullptr;
	}

	if (!resolved_path)
		resolved_path = (char*)malloc(fixedPath.count + 1);
	memcpy(resolved_path, fixedPath.data, fixedPath.count + 1);
	DEBUG_LOG_DETOURED("realpath", "(%s) -> %s", path, resolved_path);
	return resolved_path;
}

UBA_EXPORT ssize_t UBA_WRAPPER(readlink)(const char* pathname, char* buf, size_t bufsiz)
{
	UBA_INIT_DETOUR(readlink, pathname, buf, bufsiz);

	// Beautiful hack. Some of our tools use je_malloc and dlsym do memory allocation so we end up in a deadlock when initializing detour (since detour use dlsym to figure out true function)
	if (!g_isDetouring && Equals(pathname, "/etc/je_malloc.conf"))
	{
		errno = ENOENT;
		return -1;
	}

	UBA_INIT_DETOUR(readlink, pathname, buf, bufsiz);

	{
		u64 outLen = 0;
		switch (Shared_prepareReadlink("readlink", pathname, buf, bufsiz, outLen, errno))
		{
		case SharedReadlinkAction::Synthesized:
			return (ssize_t)outLen;
		case SharedReadlinkAction::Error:
			return -1;
		case SharedReadlinkAction::Passthrough:
			break;
		}
	}

	auto res = TRUE_WRAPPER(readlink)(pathname, buf, bufsiz);
	DEBUG_LOG_TRUE("readlink", "(%s) (%s) -> %lli (%s)", pathname, buf, res, StrError(int(res), errno));

	if (res && res < bufsiz && IsVfsEnabled())
	{
		StringBuffer<> temp(buf);
		UBA_ASSERT(!DevirtualizePath(temp));
	}

	return res;
}

UBA_EXPORT ssize_t UBA_WRAPPER(readlinkat)(int dirfd, const char* pathname, char* buf, size_t bufsiz)
{
	UBA_INIT_DETOUR(readlinkat, dirfd, pathname, buf, bufsiz);

	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
	{
		u64 outLen = 0;
		switch (Shared_prepareReadlink("readlinkat", resolvedPath, buf, bufsiz, outLen, errno))
		{
		case SharedReadlinkAction::Synthesized:
			return (ssize_t)outLen;
		case SharedReadlinkAction::Error:
			return -1;
		case SharedReadlinkAction::Passthrough:
			break;
		}
	}

	UBA_ASSERT(!g_runningRemote);
	auto res = TRUE_WRAPPER(readlinkat)(dirfd, pathname, buf, bufsiz);
	DEBUG_LOG_TRUE("readlinkat", "(%i %s) -> %lli (%s)", dirfd, pathname, (long long)res, StrError(int(res), errno));
	return res;
}

UBA_EXPORT int UBA_WRAPPER(fcntl)(int fd, int cmd, ...)
{
	va_list ap;
	va_start(ap, cmd);
	void* arg = va_arg(ap, void*);
	va_end(ap);
	UBA_INIT_DETOUR(fcntl, fd, cmd, arg);
	int res = TRUE_WRAPPER(fcntl)(fd, cmd, arg);
	if (res != -1 && (cmd == F_DUPFD || cmd == F_DUPFD_CLOEXEC))
		DuplicateFd(fd, res);
	DEBUG_LOG_TRUE("fcntl", "(%i, %i) -> %i", fd, cmd, res);
	return res;
}

#if PLATFORM_LINUX

UBA_EXPORT int UBA_WRAPPER(fcntl64)(int fd, int cmd, ...)
{
	va_list ap;
	va_start(ap, cmd);
	void* arg = va_arg(ap, void*);
	va_end(ap);
	UBA_INIT_DETOUR(fcntl64, fd, cmd, arg);
	int res = TRUE_WRAPPER(fcntl64)(fd, cmd, arg);
	if (res != -1 && (cmd == F_DUPFD || cmd == F_DUPFD_CLOEXEC))
		DuplicateFd(fd, res);
	DEBUG_LOG_TRUE("fcntl64", "(%i, %i) -> %i", fd, cmd, res);
	return res;
}

UBA_EXPORT ssize_t UBA_WRAPPER(pread64)(int __fd, void * __buf, size_t __nbyte, off_t __offset)
{
	return TRUE_WRAPPER(pread64)(__fd, __buf, __nbyte, __offset);
}

UBA_EXPORT int UBA_WRAPPER(open64)(const char* file, int flags, ...)
{
	va_list args;
	va_start(args, flags);
	int mode = va_arg(args, int);
	va_end(args);
	UBA_INIT_DETOUR(open64, file, flags, mode);
	return Shared_open("open64", file, flags, mode, [](const char* realFile, int flags, int mode) { return TRUE_WRAPPER(open64)(realFile, flags, mode); });
}
UBA_EXPORT int UBA_WRAPPER(creat64)(const char *path, mode_t mode)
{
	UBA_INIT_DETOUR(creat64, path, mode);
	return Shared_open("creat64", path, O_WRONLY | O_CREAT | O_TRUNC, mode, [](const char* p, int f, int m) { return TRUE_WRAPPER(open64)(p, f, m); });
}
UBA_EXPORT char* UBA_WRAPPER(secure_getenv)(const char* name)
{
	UBA_INIT_DETOUR(secure_getenv, name);
	auto res = TRUE_WRAPPER(secure_getenv)(name);
	DEBUG_LOG_TRUE("secure_getenv", "(%s) -> %s", name, res ? res : "<null>");
	return res;
}

#endif

// sigaction shim: when the host process (e.g. clang.real) installs its own
// SIGBUS / SIGSEGV / SIGILL handler over the one libUbaDetours installed in
// PreInit, we'd lose the crash backtrace. Forward the user's handler to a
// wrapper that runs UBA's segfault_sigaction first (which dumps to
// /tmp/uba_crash.<pid>.log) THEN chains to the user's handler. For other
// signals, pass through unchanged.
//
// All I/O inside the handler goes through RawSyscallDirect (raw inline
// SYSCALL instruction, see UbaDetoursGoPosix.h). That bypasses both glibc
// AND libUbaDetours' own open/write/read/close wrappers, so the handler
// can never re-enter the comm channel mid-RPC. The earlier `::open` /
// `::write` version desynced the dirtable stream because every diagnostic
// syscall was itself a detoured syscall that issued Rpc_CreateFileW.
#if PLATFORM_LINUX
namespace {
	struct ChainedHandler { struct sigaction user{}; bool valid = false; };
	static ChainedHandler g_chainedHandlers[NSIG];
	static bool g_isCrashSignal(int sig) {
		return sig == SIGBUS || sig == SIGSEGV || sig == SIGILL || sig == SIGFPE;
	}

	// Append decimal repr of v to *p. Returns advanced p. Async-signal-safe;
	// no malloc, no varargs. Used to build paths and short status lines
	// without snprintf so the handler can run in any context.
	static char* appendDec(char* p, unsigned int v) {
		char digs[16]; int dl = 0;
		if (!v) digs[dl++] = '0';
		while (v) { digs[dl++] = (char)('0' + v % 10); v /= 10; }
		while (dl--) *p++ = digs[dl];
		return p;
	}

	// Append hex repr of a pointer-sized value as 0x[0-9a-f]+.
	static char* appendHex(char* p, unsigned long long v) {
		const char* hd = "0123456789abcdef";
		*p++ = '0'; *p++ = 'x';
		char tmp[24]; int tl = 0;
		if (!v) tmp[tl++] = '0';
		while (v) { tmp[tl++] = hd[v & 0xf]; v >>= 4; }
		while (tl--) *p++ = tmp[tl];
		return p;
	}

	static void rawWrite(long fd, const void* buf, long len) {
		// One SYS_write — short writes are accepted; the log is best-effort.
		RawSyscallDirect(SYS_write, fd, (long)buf, len);
	}

	static void chained_sigaction(int sig, siginfo_t* info, void* uc)
	{
		ucontext_t* ucp = (ucontext_t*)uc;
		unsigned long long rip = ucp ? (unsigned long long)ucp->uc_mcontext.gregs[REG_RIP] : 0;
		unsigned long long fault_addr = info ? (unsigned long long)info->si_addr : 0;
		int tid = (int)RawSyscallDirect(SYS_gettid, 0, 0, 0).r1;
		int pid = (int)RawSyscallDirect(SYS_getpid, 0, 0, 0).r1;
		int sicode = info ? info->si_code : 0;

		// Build "/tmp/uba_crash.<pid>.log" without snprintf.
		char path[64]; char* p = path;
		const char prefix[] = "/tmp/uba_crash.";
		for (size_t i = 0; i < sizeof(prefix) - 1; ++i) *p++ = prefix[i];
		p = appendDec(p, (unsigned int)pid);
		const char suffix[] = ".log";
		for (size_t i = 0; i < sizeof(suffix); ++i) *p++ = suffix[i]; // includes \0

		long fd = RawSyscallDirect(SYS_openat, (long)AT_FDCWD, (long)path,
			O_WRONLY | O_CREAT | O_APPEND, 0644).r1;
		if (fd >= 0) {
			// Header line — assembled by hand to avoid snprintf in the handler.
			//   [CHAINED-SIGNAL <sig>] pid=<pid> tid=<tid> rip=<rip> fault_addr=<addr> si_code=<code>\n
			char buf[256]; char* b = buf;
			const char h0[] = "[CHAINED-SIGNAL ";
			for (size_t i = 0; i < sizeof(h0) - 1; ++i) *b++ = h0[i];
			b = appendDec(b, (unsigned int)sig);
			const char h1[] = "] pid=";
			for (size_t i = 0; i < sizeof(h1) - 1; ++i) *b++ = h1[i];
			b = appendDec(b, (unsigned int)pid);
			const char h2[] = " tid=";
			for (size_t i = 0; i < sizeof(h2) - 1; ++i) *b++ = h2[i];
			b = appendDec(b, (unsigned int)tid);
			const char h3[] = " rip=";
			for (size_t i = 0; i < sizeof(h3) - 1; ++i) *b++ = h3[i];
			b = appendHex(b, rip);
			const char h4[] = " fault_addr=";
			for (size_t i = 0; i < sizeof(h4) - 1; ++i) *b++ = h4[i];
			b = appendHex(b, fault_addr);
			const char h5[] = " si_code=";
			for (size_t i = 0; i < sizeof(h5) - 1; ++i) *b++ = h5[i];
			b = appendDec(b, (unsigned int)sicode);
			*b++ = '\n';
			rawWrite(fd, buf, b - buf);

			// SIGBUS / BUS_ADRERR snapshot: when a file-backed mmap page-faults
			// past the file's current EOF, the kernel raises SIGBUS with
			// si_code = BUS_ADRERR. To distinguish "file truncated under us"
			// from "I/O error" / "OOM" / "page-cache invalidation", capture
			// the live state of the mapping and the file at fault time.
			// Walks /proc/self/maps to find the mapping containing
			// info->si_addr, extracts the file path, then stat()s it via raw
			// syscall (bypassing libUbaDetours' wrappers). If stat'd size <
			// (fault_offset + 1), the file was truncated below the fault
			// position. If stat inode != mapping inode, the file was replaced.
			if (sig == SIGBUS && fault_addr) {
				long mfd = RawSyscallDirect(SYS_openat, (long)AT_FDCWD,
					(long)"/proc/self/maps", O_RDONLY, 0).r1;
				if (mfd >= 0) {
					char mbuf[16384];
					long total = 0;
					while (total < (long)sizeof(mbuf) - 1) {
						long r = RawSyscallDirect(SYS_read, mfd,
							(long)(mbuf + total),
							(long)(sizeof(mbuf) - 1 - total)).r1;
						if (r <= 0) break;
						total += r;
					}
					mbuf[total] = 0;
					RawSyscallDirect(SYS_close, mfd, 0, 0);

					// Parse line-by-line, find one whose [start,end) contains fault_addr.
					auto hexNibble = [](char c) -> int {
						if (c >= '0' && c <= '9') return c - '0';
						if (c >= 'a' && c <= 'f') return c - 'a' + 10;
						if (c >= 'A' && c <= 'F') return c - 'A' + 10;
						return -1;
					};
					char* lp = mbuf;
					while (lp < mbuf + total) {
						char* le = lp;
						while (le < mbuf + total && *le != '\n') le++;
						if (le < mbuf + total) *le = 0;

						unsigned long long s = 0, e = 0;
						char* q = lp;
						int dg;
						while (*q && (dg = hexNibble(*q)) >= 0) { s = (s << 4) | dg; q++; }
						if (*q == '-') { q++;
							while (*q && (dg = hexNibble(*q)) >= 0) { e = (e << 4) | dg; q++; } }

						if (fault_addr >= s && fault_addr < e) {
							// Find path = last whitespace-separated field on the line.
							// Lines without a path (anonymous mappings) end before the path
							// column, so we test for a leading '/' to confirm we found a
							// real path field.
							char* pe = le;
							char* ps = pe - 1;
							while (ps > lp && *ps != '\n') ps--;
							ps = le; // start at end-of-line, walk back
							while (ps > lp && *ps != '/') ps--;
							const char* mappedPath = (*ps == '/') ? ps : nullptr;
							if (mappedPath) {
								// Walk further left to capture the FULL path (a path with
								// spaces would confuse this — rare in build outputs).
								char* pstart = (char*)mappedPath;
								while (pstart > lp && *(pstart - 1) != ' ' && *(pstart - 1) != '\t') pstart--;
								mappedPath = pstart;
							}

							char db[1536]; char* d = db;
							const char hdr[] = "[MMAP_FAULT] ";
							for (size_t i = 0; i < sizeof(hdr) - 1; ++i) *d++ = hdr[i];
							const char km[] = "mapping=";
							for (size_t i = 0; i < sizeof(km) - 1; ++i) *d++ = km[i];
							d = appendHex(d, s); *d++ = '-'; d = appendHex(d, e);
							const char ksz[] = " mapping_size=";
							for (size_t i = 0; i < sizeof(ksz) - 1; ++i) *d++ = ksz[i];
							d = appendDec(d, (unsigned long long)(e - s));
							const char kfo[] = " fault_offset_in_mapping=";
							for (size_t i = 0; i < sizeof(kfo) - 1; ++i) *d++ = kfo[i];
							d = appendDec(d, (unsigned long long)(fault_addr - s));
							if (mappedPath) {
								const char kp[] = " path=";
								for (size_t i = 0; i < sizeof(kp) - 1; ++i) *d++ = kp[i];
								const char* pp = mappedPath;
								while (*pp && d < db + sizeof(db) - 64) *d++ = *pp++;

								// stat() via raw newfstatat. Linux struct stat layout
								// matches the syscall's expected struct (we only read
								// st_size, st_ino, st_mtim).
								struct stat st{};
								long sres = RawSyscallDirect(SYS_newfstatat,
									(long)AT_FDCWD, (long)mappedPath, (long)&st, 0).r1;
								if (sres == 0) {
									const char ks[] = " stat_size=";
									for (size_t i = 0; i < sizeof(ks) - 1; ++i) *d++ = ks[i];
									d = appendDec(d, (unsigned long long)st.st_size);
									const char ki[] = " stat_inode=";
									for (size_t i = 0; i < sizeof(ki) - 1; ++i) *d++ = ki[i];
									d = appendDec(d, (unsigned long long)st.st_ino);
									const char kt[] = " stat_mtime_sec=";
									for (size_t i = 0; i < sizeof(kt) - 1; ++i) *d++ = kt[i];
									d = appendDec(d, (unsigned long long)st.st_mtim.tv_sec);

									// Verdict: if mapping has a fault past stat_size, file
									// was truncated under us. Calculate the offset of the
									// fault byte WITHIN THE FILE.
									unsigned long long fileOff = (unsigned long long)(fault_addr - s);
									if ((long long)st.st_size < (long long)fileOff + 1) {
										const char kv[] = " VERDICT=truncated_under_mmap";
										for (size_t i = 0; i < sizeof(kv) - 1; ++i) *d++ = kv[i];
									} else {
										const char kv[] = " VERDICT=file_size_ok_so_io_or_oom";
										for (size_t i = 0; i < sizeof(kv) - 1; ++i) *d++ = kv[i];
									}
								} else {
									const char ke[] = " stat_FAILED errno=";
									for (size_t i = 0; i < sizeof(ke) - 1; ++i) *d++ = ke[i];
									d = appendDec(d, (unsigned long long)(-sres));
								}
							} else {
								const char ka[] = " path=<anonymous-mapping>";
								for (size_t i = 0; i < sizeof(ka) - 1; ++i) *d++ = ka[i];
							}
							*d++ = '\n';
							rawWrite(fd, db, d - db);
							break;
						}
						lp = le + 1;
					}
				}
			}

			// backtrace() is glibc; it does a one-time dlopen of libgcc_s.so.1
			// internally. PreInit pre-warms it with a dummy call so the lazy
			// dlopen has already happened by the time we're here. backtrace
			// itself only walks the stack via _Unwind_Backtrace — no syscalls,
			// no allocation in steady state.
			void* frames[40];
			int n = backtrace(frames, 40);
			for (int i = 0; i < n; ++i) {
				char fb[64]; char* fp = fb;
				*fp++ = ' '; *fp++ = ' '; *fp++ = '#';
				fp = appendDec(fp, (unsigned int)i);
				*fp++ = ' ';
				fp = appendHex(fp, (unsigned long long)frames[i]);
				*fp++ = '\n';
				rawWrite(fd, fb, fp - fb);
			}

			// Dump /proc/self/maps (capped) so frame addresses survive ASLR.
			const char mapsHdr[] = "[maps]\n";
			rawWrite(fd, mapsHdr, sizeof(mapsHdr) - 1);
			long mapsFd = RawSyscallDirect(SYS_openat, (long)AT_FDCWD,
				(long)"/proc/self/maps", O_RDONLY, 0).r1;
			if (mapsFd >= 0) {
				char mbuf[1024];
				int written = 0;
				while (written < 8192) {
					long r = RawSyscallDirect(SYS_read, mapsFd, (long)mbuf, sizeof(mbuf)).r1;
					if (r <= 0) break;
					rawWrite(fd, mbuf, r);
					written += (int)r;
				}
				RawSyscallDirect(SYS_close, mapsFd, 0, 0);
			}
			RawSyscallDirect(SYS_close, fd, 0, 0);
		}

		// Chain to user's installed handler if any.
		if (sig >= 0 && sig < NSIG && g_chainedHandlers[sig].valid)
		{
			const struct sigaction& u = g_chainedHandlers[sig].user;
			if (u.sa_flags & SA_SIGINFO) {
				if (u.sa_sigaction) u.sa_sigaction(sig, info, uc);
			} else {
				if (u.sa_handler == SIG_DFL) {
					// Restore default and re-raise so kernel handles (core dump).
					struct sigaction dfl{};
					dfl.sa_handler = SIG_DFL;
					sigemptyset(&dfl.sa_mask);
					TRUE_WRAPPER(sigaction)(sig, &dfl, nullptr);
					raise(sig);
				} else if (u.sa_handler != SIG_IGN) {
					if (u.sa_handler) u.sa_handler(sig);
				}
			}
		}
		else
		{
			// No chained handler — restore default and re-raise so the kernel
			// terminates the process and dumps core (subject to ulimit / core_pattern).
			struct sigaction dfl{};
			dfl.sa_handler = SIG_DFL;
			sigemptyset(&dfl.sa_mask);
			TRUE_WRAPPER(sigaction)(sig, &dfl, nullptr);
			raise(sig);
		}
	}

	// Eagerly install chained_sigaction for SIGBUS/SIGSEGV/SIGILL/SIGFPE so
	// processes that never call sigaction themselves (e.g. clang.real on a
	// SIGBUS during compile) still get /tmp/uba_crash.<pid>.log written.
	// Called from PreInit AFTER TRUE_WRAPPER pointers are populated.
	void InstallCrashHandlers()
	{
		// Force the libgcc_s.so.1 lazy dlopen to happen now so backtrace() in
		// the handler doesn't run dlopen from a signal context.
		void* dummy[1];
		(void)backtrace(dummy, 1);

		struct sigaction sa{};
		sa.sa_flags = SA_SIGINFO;
		sa.sa_sigaction = chained_sigaction;
		sigemptyset(&sa.sa_mask);
		// Use TRUE_WRAPPER directly: bypass UBA_WRAPPER(sigaction) so we don't
		// record OUR own handler in g_chainedHandlers (which would chain to
		// itself).
		TRUE_WRAPPER(sigaction)(SIGBUS, &sa, nullptr);
		TRUE_WRAPPER(sigaction)(SIGSEGV, &sa, nullptr);
		TRUE_WRAPPER(sigaction)(SIGILL, &sa, nullptr);
		TRUE_WRAPPER(sigaction)(SIGFPE, &sa, nullptr);
	}
}
#else
namespace { void InstallCrashHandlers() {} }
#endif

UBA_EXPORT int UBA_WRAPPER(sigaction)(int sig, const struct sigaction* act, struct sigaction* oldact)
{
	UBA_INIT_DETOUR(sigaction, sig, act, oldact);
#if PLATFORM_LINUX
	if (sig >= 0 && sig < NSIG && g_isCrashSignal(sig) && act)
	{
		// Save user's handler. Install our chained handler in its place so
		// UBA's crash log is written first, then we forward to the user's
		// handler.
		g_chainedHandlers[sig].user = *act;
		g_chainedHandlers[sig].valid = true;
		struct sigaction wrapped = *act;
		wrapped.sa_flags |= SA_SIGINFO;
		wrapped.sa_sigaction = chained_sigaction;
		int res = TRUE_WRAPPER(sigaction)(sig, &wrapped, oldact);
		if (oldact && g_chainedHandlers[sig].valid) {
			// Hide our wrapper from oldact — return the user's previous handler.
			*oldact = g_chainedHandlers[sig].user;
		}
		return res;
	}
#endif
	return TRUE_WRAPPER(sigaction)(sig, act, oldact);
}

UBA_EXPORT int UBA_WRAPPER(open)(const char* file, int flags, ...)
{
	va_list args;
	va_start(args, flags);
	int mode = va_arg(args, int);
	va_end(args);
	UBA_INIT_DETOUR(open, file, flags, mode);
	return Shared_open("open", file, flags, mode, [](const char* realFile, int flags, int mode) { return TRUE_WRAPPER(open)(realFile, flags, mode); });
}

UBA_EXPORT int UBA_WRAPPER(openat)(int dirfd, const char* pathname, int flags, ...)
{
	va_list args;
	va_start(args, flags);
	int mode = va_arg(args, int);
	va_end(args);
	UBA_INIT_DETOUR(openat, dirfd, pathname, flags, mode);

	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
		return Shared_open("openat", resolvedPath, flags, mode, [](const char* realFile, int flags, int mode) { return TRUE_WRAPPER(open)(realFile, flags, mode); });

	UBA_ASSERT(!g_runningRemote);
	
	int res = TRUE_WRAPPER(openat)(dirfd, pathname, flags, mode);
	DEBUG_LOG_TRUE("openat", "(NODETOUR) %s -> %i (%s)", pathname, res, StrError(res, errno));
	if (res)
		TrackInput(ToView(pathname));
	return res;
}

UBA_EXPORT int UBA_WRAPPER(creat)(const char *path, mode_t mode)
{
	UBA_INIT_DETOUR(creat, path, mode);
	return Shared_open("creat", path, O_WRONLY | O_CREAT | O_TRUNC, mode, [](const char* p, int f, int m) { return TRUE_WRAPPER(open)(p, f, m); });
}

UBA_EXPORT int UBA_WRAPPER(__open_2)(const char* path, int flags)
{
	UBA_INIT_DETOUR(__open_2, path, flags);
	return Shared_open("__open_2", path, flags, 0, [](const char* p, int f, int m) { return TRUE_WRAPPER(open)(p, f, m); });
}

UBA_EXPORT int UBA_WRAPPER(__openat_2)(int dirfd, const char* pathname, int flags)
{
	UBA_INIT_DETOUR(__openat_2, dirfd, pathname, flags);
	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
		return Shared_open("__openat_2", resolvedPath, flags, 0, [](const char* p, int f, int m) { return TRUE_WRAPPER(open)(p, f, m); });
	UBA_ASSERT(!g_runningRemote);
	int res = TRUE_WRAPPER(openat)(dirfd, pathname, flags, 0);
	DEBUG_LOG_TRUE("__openat_2", "(NODETOUR unresolved-dirfd %d) %s -> %i (%s)", dirfd, pathname, res, StrError(res, errno));
	if (res)
		TrackInput(ToView(pathname));
	return res;
}

UBA_EXPORT int UBA_WRAPPER(__open64_2)(const char* path, int flags)
{
	UBA_INIT_DETOUR(__open64_2, path, flags);
	return Shared_open("__open64_2", path, flags, 0, [](const char* p, int f, int m) { return TRUE_WRAPPER(open64)(p, f, m); });
}

UBA_EXPORT int UBA_WRAPPER(__openat64_2)(int dirfd, const char* pathname, int flags)
{
	UBA_INIT_DETOUR(__openat64_2, dirfd, pathname, flags);
	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
		return Shared_open("__openat64_2", resolvedPath, flags, 0, [](const char* p, int f, int m) { return TRUE_WRAPPER(open64)(p, f, m); });
	UBA_ASSERT(!g_runningRemote);
	int res = TRUE_WRAPPER(openat64)(dirfd, pathname, flags, 0);
	DEBUG_LOG_TRUE("__openat64_2", "(NODETOUR unresolved-dirfd %d) %s -> %i (%s)", dirfd, pathname, res, StrError(res, errno));
	if (res)
		TrackInput(ToView(pathname));
	return res;
}


#if UBA_DETOUR_DEBUG && PLATFORM_LINUX
UBA_EXPORT ssize_t UBA_WRAPPER(write)(int fd, const void* buf, size_t count)
{
	UBA_INIT_DETOUR(write, fd, buf, count);
	//if (isatty(fd)) // stdout and stderr
	//{
	//	Shared_WriteConsole((const char*)buf, count, fd == fileno(stderr));
	//	return count;
	//}
	DEBUG_LOG_TRUE("write", "(%i size: %llu)", fd, count);
	TimerScope ts(g_kernelStats.writeFile);
	return TRUE_WRAPPER(write)(fd, buf, count);
}

UBA_EXPORT size_t UBA_WRAPPER(fwrite)(const void* ptr, size_t size, size_t nitems, FILE* stream)
{
	UBA_INIT_DETOUR(fwrite, ptr, size, nitems, stream);
	DEBUG_LOG_TRUE("fwrite", "(size: %llu)", size*nitems);
	TimerScope ts(g_kernelStats.writeFile);
	return TRUE_WRAPPER(fwrite)(ptr, size, nitems, stream);
}
#endif

UBA_EXPORT int UBA_WRAPPER(dup)(int oldfd)
{
	UBA_INIT_DETOUR(dup, oldfd);
	auto res = TRUE_WRAPPER(dup)(oldfd);
	if (res != -1)
		DuplicateFd(oldfd, res);
	DEBUG_LOG_TRUE("dup", "(%i) -> %i", oldfd, res);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(dup2)(int oldfd, int newfd)
{
	UBA_INIT_DETOUR(dup2, oldfd, newfd);
	auto res = TRUE_WRAPPER(dup2)(oldfd, newfd);
	if (res != -1)
		DuplicateFd(oldfd, newfd);
	DEBUG_LOG_TRUE("dup2", "(%i, %i) -> %i", oldfd, newfd, res);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(close)(int fd)
{
	UBA_INIT_DETOUR(close, fd);
	return Shared_close("close", fd, [&]() { return TRUE_WRAPPER(close)(fd); }, ldpreload_snapshot);
}

#if PLATFORM_LINUX
UBA_EXPORT FILE* UBA_WRAPPER(fopen64)(const char* path, const char* mode)
{
	UBA_INIT_DETOUR(fopen64, path, mode);
	return Shared_fopen("fopen64", path, mode, "open64", [](const char* realFile, int flags, int openMode) { return TRUE_WRAPPER(open64)(realFile, flags, openMode); });
}
UBA_EXPORT FILE* UBA_WRAPPER(freopen64)(const char* filename, const char* mode, FILE* stream)
{
	UBA_INIT_DETOUR(freopen64, filename, mode, stream);

	// glibc extension: freopen64(NULL, mode, stream) only mutates the stream's mode.
	if (!filename)
	{
		DEBUG_LOG_TRUE("freopen64", "(null, %s, %p)", mode, stream);
		return TRUE_WRAPPER(freopen64)(filename, mode, stream);
	}

	return Shared_freopen("freopen64", filename, mode, stream,
		[](const char* p, const char* m, FILE* s) { return TRUE_WRAPPER(freopen64)(p, m, s); },
		[](const char* realFile, int flags, int openMode) { return TRUE_WRAPPER(open64)(realFile, flags, openMode); });
}
UBA_EXPORT int UBA_WRAPPER(fstat64)(int fd, struct stat64* buf)
{
	UBA_INIT_DETOUR(fstat64, fd, buf);
	return Shared_fstat("fstat64", fd, (struct stat*)buf, [](int fd, struct stat* buf) { return TRUE_WRAPPER(fstat64)(fd, (struct stat64*)buf); });
}
UBA_EXPORT int UBA_WRAPPER(__fxstat64)(int ver, int fd, struct stat64* attr)
{
	UBA_INIT_DETOUR(__fxstat64, ver, fd, attr);
	UBA_ASSERT(ver == _STAT_VER);
	return Shared_fstat("__fxstat64", fd, (struct stat*)attr, [](int fd, struct stat* buf) { return TRUE_WRAPPER(__fxstat64)(_STAT_VER, fd, (struct stat64*)buf); });
}
#endif

UBA_EXPORT FILE* UBA_WRAPPER(fopen)(const char* path, const char* mode)
{
	UBA_INIT_DETOUR(fopen, path, mode);
	return Shared_fopen("fopen", path, mode, "open", [](const char* realFile, int flags, int openMode) { return TRUE_WRAPPER(open)(realFile, flags, openMode); });
}

UBA_EXPORT FILE* UBA_WRAPPER(fdopen)(int fd, const char* mode)
{
	UBA_INIT_DETOUR(fdopen, fd, mode);
	DEBUG_LOG_TRUE("fdopen", "(%i)", fd);
	TimerScope ts(g_kernelStats.createFile);
	return TRUE_WRAPPER(fdopen)(fd, mode);
}

UBA_EXPORT FILE* UBA_WRAPPER(freopen)(const char* filename, const char* mode, FILE* stream)
{
	UBA_INIT_DETOUR(freopen, filename, mode, stream);

	// glibc extension: freopen(NULL, mode, stream) only mutates the stream's mode,
	// it does not close/reopen the fd. No tracking change required.
	if (!filename)
	{
		DEBUG_LOG_TRUE("freopen", "(null, %s, %p)", mode, stream);
		return TRUE_WRAPPER(freopen)(filename, mode, stream);
	}

	return Shared_freopen("freopen", filename, mode, stream,
		[](const char* p, const char* m, FILE* s) { return TRUE_WRAPPER(freopen)(p, m, s); },
		[](const char* realFile, int flags, int openMode) { return TRUE_WRAPPER(open)(realFile, flags, openMode); });
}

UBA_EXPORT int UBA_WRAPPER(fchmod)(int fd, mode_t mode)
{
	UBA_INIT_DETOUR(fchmod, fd, mode);
	TimerScope ts(g_kernelStats.setFileInfo);
	auto res = TRUE_WRAPPER(fchmod)(fd, mode);
	ts.Leave();
	DEBUG_LOG_TRUE("fchmod", "(%i) %i -> %i (%s)", fd, mode, res, StrError(res, errno));
	return res;
}

UBA_EXPORT int UBA_WRAPPER(fchmodat)(int dirfd, const char* pathname, mode_t mode, int flags)
{
	UBA_INIT_DETOUR(fchmodat, dirfd, pathname, mode, flags);
	UBA_ASSERT(dirfd == AT_FDCWD);
	StringBuffer<> fixedPath;
	FixPath(fixedPath, pathname);
	DevirtualizePath(fixedPath);

	TimerScope ts(g_kernelStats.setFileInfo);
	int res = TRUE_WRAPPER(fchmodat)(dirfd, fixedPath.data, mode, flags);
	ts.Leave();
	DEBUG_LOG_TRUE("fchmodat", "%i %s %i %i -> %i (%s)", dirfd, pathname, mode, flags, res, StrError(res, errno));
	return res;
}

//UBA_EXPORT size_t UBA_WRAPPER(fwrite)(const void* ptr, size_t size, size_t nitems, FILE* stream)
//{
//	UBA_INIT_DETOUR(fwrite, ptr, size, nitems, stream);
//	auto res = TRUE_WRAPPER(fwrite)(ptr, size, nitems, stream);
//	//if (stream != stdout)
//	//	DEBUG_LOG_TRUE("fwrite", "(%i) %i", fileno(stream), int(res));
//	return res;
//}

UBA_EXPORT int UBA_WRAPPER(fstat)(int fd, struct stat* buf)
{
	UBA_INIT_DETOUR(fstat, fd, buf);
	return Shared_fstat("fstat", fd, buf, [](int fd, struct stat* buf) { return TRUE_WRAPPER(fstat)(fd, buf); });
}

UBA_EXPORT int UBA_WRAPPER(fstatat)(int dirfd, const char* pathname, struct stat* statbuf, int flags)
{
	UBA_INIT_DETOUR(fstatat, dirfd, pathname, statbuf, flags);

	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
		return Shared_stat("fstatat", resolvedPath, statbuf, [](const char* file, struct stat* attr) { return TRUE_WRAPPER(stat)(file, attr); });
	DEBUG_LOG_TRUE("fstatat", "%s", pathname);
	TimerScope ts(g_kernelStats.getFileInfo);
	return TRUE_WRAPPER(fstatat)(dirfd, pathname, statbuf, flags);
}

UBA_EXPORT int UBA_WRAPPER(futimens)(int fd, const struct timespec* times)
{
	UBA_INIT_DETOUR(futimens, fd, times);
	int res = TRUE_WRAPPER(futimens)(fd, times);
	DEBUG_LOG_TRUE("futimens", "(%i) -> %i (%s)", fd, res, StrError(0, errno));
	return res;
}

UBA_EXPORT int UBA_WRAPPER(fclose)(FILE* stream)
{
	UBA_INIT_DETOUR(fclose, stream);

	if (!stream)
	{
		int res = TRUE_WRAPPER(fclose)(stream);
		DEBUG_LOG_TRUE("fclose", "(null) -> %i (%s)", res, StrError(res, errno));
		return res;
	}

	// Flush stdio's user-space buffer to the fd before Shared_close snapshots
	// size via dup/fstat. Without this, hidl-gen and other C++ tools that write
	// via fputs/fwrite report a page-aligned size to the DIRTABLE (only the
	// already-flushed pages), and downstream readers (soong_zip) embed
	// truncated content. The actual close inside TRUE_WRAPPER(fclose) below
	// would flush + close, but Shared_close needs the size before then.
	fflush(stream);
	
	return Shared_close("fclose", fileno(stream), [&]() { return TRUE_WRAPPER(fclose)(stream); }, ldpreload_snapshot);
}

// Common implementation for mkstemp/mkostemp/mkstemps/mkostemps. Generates
// random suffix chars in `templ`'s last `suffixlen+6` characters (the 6 X's
// before any fixed suffix), then loops calling our hooked open() with
// `extraFlags | O_RDWR | O_CREAT | O_EXCL` until it gets a fresh fd. The
// hooked open registers the file with UBA's dirtable so the inevitable
// follow-up rename (e.g. sed -i, install -p) finds it.
static int UbaMkstempCore(const char* funcName, char* templ, int suffixlen, int extraFlags)
{
	static const char alphabet[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
	const uint64_t base = (sizeof(alphabet) - 1);

	DEBUG_LOG_TRUE(funcName, "%s suffixlen=%i flags=0x%x", templ, suffixlen, extraFlags);

	auto len = strlen(templ);
	if (len < (size_t)(6 + suffixlen))
	{
		errno = EINVAL;
		return -1;
	}
	char* posToWrite = templ + len - 6 - suffixlen;
	while (true)
	{
		Guid g;
		CreateGuid(g);
		u64 v = *(u64*)&g;
		for (size_t i = 0; i < 6; ++i)
		{
			posToWrite[i] = alphabet[v % base];
			v /= base;
		}

		int flags = extraFlags | O_RDWR | O_CREAT | O_EXCL;
		int fd = UBA_WRAPPER(open)(templ, flags, 0600);
		if (fd >= 0)
			return fd;
		if (errno != EEXIST)
			return -1;
	}
}

UBA_EXPORT int UBA_WRAPPER(mkstemp)(char* templ)
{
	UBA_INIT_DETOUR(mkstemp, templ);
	return UbaMkstempCore("mkstemp", templ, 0, 0);
}

UBA_EXPORT int UBA_WRAPPER(mkstemp64)(char* templ)
{
	UBA_INIT_DETOUR(mkstemp64, templ);
	return UbaMkstempCore("mkstemp64", templ, 0, 0);
}

UBA_EXPORT int UBA_WRAPPER(mkostemp)(char* templ, int flags)
{
	UBA_INIT_DETOUR(mkostemp, templ, flags);
	return UbaMkstempCore("mkostemp", templ, 0, flags);
}

UBA_EXPORT int UBA_WRAPPER(mkostemp64)(char* templ, int flags)
{
	UBA_INIT_DETOUR(mkostemp64, templ, flags);
	return UbaMkstempCore("mkostemp64", templ, 0, flags);
}

UBA_EXPORT int UBA_WRAPPER(mkstemps)(char* templ, int suffixlen)
{
	UBA_INIT_DETOUR(mkstemps, templ, suffixlen);
	return UbaMkstempCore("mkstemps", templ, suffixlen, 0);
}

UBA_EXPORT int UBA_WRAPPER(mkostemps)(char* templ, int suffixlen, int flags)
{
	UBA_INIT_DETOUR(mkostemps, templ, suffixlen, flags);
	return UbaMkstempCore("mkostemps", templ, suffixlen, flags);
}

UBA_EXPORT DIR* UBA_WRAPPER(opendir)(const char* name)
{
	UBA_INIT_DETOUR(opendir, name);

	// /proc/self/fd/<N> -> originalName (when N is tracked in g_fileHandles).
	// Without this opendir on the proc symlink would land in our dirtable
	// path and try_emplace "/proc/self/fd/<N>" as a directory key, which
	// then leaks into RPC traffic and breaks the server's dirtable.
	name = ResolveProcSelfFd(name);

	StringBuffer<> dirName;

	if (!FixPath(dirName, name) || !CanDetour2(dirName) || Equals(name, "/proc/self/fd"))
	{
		DIR* res = TRUE_WRAPPER(opendir)(dirName.data);
		DEBUG_LOG_TRUE("opendir", "(%s) -> %p", dirName.data, res);
		return res;
	}

	DevirtualizePath(dirName);

	StringBuffer<> forHash(dirName);
	if (forHash.count == 1)
		forHash.Resize(0);
	if (CaseInsensitiveFs)
		forHash.MakeLower();
	DirHash hash(forHash);

	SCOPED_WRITE_LOCK(g_directoryTable.m_lookupLock, lookLock);
	auto insres = g_directoryTable.m_lookup.try_emplace(hash.key, g_memoryBlock);
	DirectoryTable::Directory& dir = insres.first->second;
	if (insres.second)
		if (g_directoryTable.EntryExistsNoLock(hash.key, forHash) != DirectoryTable::Exists_No)
			Rpc_UpdateDirectory(hash.key, dirName.data, dirName.count, false);

	bool exists = false;
	DirTableOffset entryOffset;
	if (g_directoryTable.GetLatestOffset(entryOffset, dir))
	{
		DirectoryTable::EntryInformation entryInfo;
		g_directoryTable.GetEntryInformation(entryInfo, entryOffset);
		exists = entryInfo.attributes != 0;
	}

	if (!exists)
	{
		errno = ENOENT;
		DEBUG_LOG_DETOURED("opendir", "(%s) -> %p", dirName.data, nullptr);
		return nullptr;
	}

	g_directoryTable.PopulateDirectory(hash.open, dir);

	auto dirInfo = new DirInfo();
	
	SCOPED_READ_LOCK(dir.lock, lock);
	dirInfo->fileTableOffsets.resize(dir.files.size());
	u32 it = 0;
	for (auto& pair : dir.files)
		dirInfo->fileTableOffsets[it++] = pair.second;
	lock.Leave();
	
	DEBUG_LOG_DETOURED("opendir", "(%s) -> %p", dirName.data, dirInfo);

	return (DIR*)(u64(dirInfo) | 0x1000'0000'0000'0000);
}

UBA_EXPORT int UBA_WRAPPER(dirfd)(DIR* dirp)
{
	UBA_INIT_DETOUR(dirfd, dirp);

	if (IsDirInfo(dirp))
	{
		// Solution can be to use this and register it with file handles
		// open("/dev/null", O_RDONLY)

		// Virtual directories have no real file descriptor; return the standard error.
		// TODO: Might need to fix this
		DEBUG_LOG_DETOURED("dirfd", "(%p) -> -1 (EBADF)", dirp);
		errno = EBADF;
		return -1;
	}

	int res = TRUE_WRAPPER(dirfd)(dirp);
	DEBUG_LOG_TRUE("dirfd", "(%p) -> %i", dirp, res);
	return res;
}

dirent* Shared_readdir(const char* func, DIR* dirp)
{
	auto& dirInfo = *AsDirInfo(dirp);
	while (true)
	{
		++dirInfo.it;
		if (dirInfo.it >= dirInfo.fileTableOffsets.size())
		{
			DEBUG_LOG_DETOURED(func, "(%p) -> nullptr (found %u entries)", dirp, dirInfo.fileTableOffsets.size());
			return nullptr;
		}
		DirTableOffset fileTableOffset = dirInfo.fileTableOffsets[dirInfo.it];

		DirectoryTable::EntryInformation info;
		g_directoryTable.GetEntryInformation(info, fileTableOffset, dirInfo.ent.d_name, 256);
		if (info.attributes == 0) // File was deleted
			continue;

		auto nameLen = u16(strlen(dirInfo.ent.d_name));
		bool isDir = S_ISDIR(info.attributes);

		dirInfo.ent.d_ino = info.fileIndex;
		dirInfo.ent.d_reclen = offsetof(struct dirent, d_name) + nameLen + 1;
		dirInfo.ent.d_type = isDir ? DT_DIR : DT_REG;

		#if PLATFORM_LINUX
		dirInfo.ent.d_off = 0;
		#else
		dirInfo.ent.d_namlen = nameLen;
		#endif

		//DEBUG_LOG_DETOURED(func, "(%p) -> %p (%s)%s", dirp, &dirInfo.ent, dirInfo.ent.d_name, (isDir?" (Dir)":""));
		return &dirInfo.ent;
	}
}

UBA_EXPORT dirent* UBA_WRAPPER(readdir)(DIR* dirp)
{
	UBA_INIT_DETOUR(readdir, dirp);
	if (IsDirInfo(dirp))
		return Shared_readdir("readdir", dirp);
	auto res = TRUE_WRAPPER(readdir)(dirp);
	DEBUG_LOG_TRUE("readdir", "(%p) -> %p", dirp, res);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(closedir)(DIR* dirp)
{
	UBA_INIT_DETOUR(closedir, dirp);

	if (IsDirInfo(dirp))
	{
		delete (DirInfo*)AsDirInfo(dirp);
		DEBUG_LOG_DETOURED("closedir", "(%p)", dirp);
		return 0;
	}

	DEBUG_LOG_TRUE("closedir", "(%p)", dirp);
	return TRUE_WRAPPER(closedir)(dirp);
}

template<typename Dirent, typename ReadDir>
int Shared_scandir(const char* func, const char* dirp, Dirent*** namelist, int (*filter)(const Dirent*), int (*compar)(const Dirent**, const Dirent**), ReadDir readDir)
{
	DIR* dir = UBA_WRAPPER(opendir)(dirp);
	if (!dir)
	{
		DEBUG_LOG_DETOURED(func, "(%s) -> -1 (%s)", dirp, strerror(errno));
		return -1;
	}

	Vector<Dirent*> entries;
	Dirent* ent;
	while ((ent = readDir(dir)) != nullptr)
	{
		if (filter && !filter(ent))
			continue;
		auto copy = (Dirent*)malloc(ent->d_reclen);
		memcpy(copy, ent, ent->d_reclen);
		entries.push_back(copy);
	}
	UBA_WRAPPER(closedir)(dir);

	if (compar && entries.size() > 1)
		qsort(entries.data(), entries.size(), sizeof(Dirent*), (int(*)(const void*, const void*))compar);

	*namelist = (Dirent**)malloc(entries.size() * sizeof(Dirent*));
	for (size_t i = 0; i < entries.size(); i++)
		(*namelist)[i] = entries[i];

	DEBUG_LOG_DETOURED(func, "(%s) -> %zu", dirp, entries.size());
	return (int)entries.size();
}

#if PLATFORM_LINUX

UBA_EXPORT dirent64* UBA_WRAPPER(readdir64)(DIR* dirp)
{
	UBA_INIT_DETOUR(readdir64, dirp);
	if (IsDirInfo(dirp))
		return (dirent64*)Shared_readdir("readdir64", dirp);
	auto res = TRUE_WRAPPER(readdir64)(dirp);
	DEBUG_LOG_TRUE("readdir64", "(%p) -> %p", dirp, res);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(scandir64)(const char* dirp, dirent64*** namelist, int (*filter)(const dirent64*), int (*compar)(const dirent64**, const dirent64**))
{
	UBA_INIT_DETOUR(scandir64, dirp, namelist, filter, compar);
	return Shared_scandir("scandir64", dirp, namelist, filter, compar, [](DIR* d) { return UBA_WRAPPER(readdir64)(d); });
}

// Kernel's struct linux_dirent64 layout (matches man getdents64).
// Fixed header is 19 bytes; d_name is null-terminated and d_reclen is padded
// so the next entry starts at an 8-byte boundary (matching kernel behavior).
#pragma pack(push, 1)
struct UbaLinuxDirent64
{
	u64 d_ino;
	s64 d_off;
	u16 d_reclen;
	u8  d_type;
	char d_name[]; // null-terminated filename
};
#pragma pack(pop)

// Serves SYS_getdents64 for a fd produced by Shared_open's $d (placeholder dir) branch.
// Returns >0 = bytes written, 0 = end-of-stream, -1 = not a UBA-tracked dir fd (caller passes through to kernel).
// On "buffer too small for one entry", sets errno = EINVAL and returns -1 via the
// `*outErrno` out-param; caller (libc or Go) translates to its error convention.
long Shared_getdents64(const char* funcName, int fd, void* buf, unsigned int count, int* outErrno)
{
	DirInfo* dirInfo = nullptr;
	{
		SCOPED_READ_LOCK(g_fileHandlesLock, lock);
		auto it = g_fileHandles.find(fd);
		if (it == g_fileHandles.end())
			return -1; // not tracked: fall back to kernel
		FileObject* fo = it->second.fileObject;
		if (!fo || !fo->dirInfo)
			return -1;
		dirInfo = fo->dirInfo;
	}

	u8* const base = (u8*)buf;
	u8* out = base;
	u8* end = base + count;
	char nameBuf[256];

	while (dirInfo->it + 1 < (int)dirInfo->fileTableOffsets.size())
	{
		int next = dirInfo->it + 1;
		DirTableOffset off = dirInfo->fileTableOffsets[next];

		DirectoryTable::EntryInformation info;
		g_directoryTable.GetEntryInformation(info, off, nameBuf, sizeof(nameBuf));
		if (info.attributes == 0) // deleted
		{
			dirInfo->it = next;
			continue;
		}

		u16 nameLen = (u16)strlen(nameBuf);
		u16 fixed = (u16)offsetof(UbaLinuxDirent64, d_name);
		u16 reclen = (u16)((fixed + nameLen + 1 + 7) & ~7u);

		if ((u64)(out - base) + reclen > count)
		{
			if (out == base)
			{
				*outErrno = EINVAL; // buffer too small for even one entry
				DEBUG_LOG_DETOURED(funcName, "(fd=%i, count=%u) -> -1 (EINVAL: first entry needs %u bytes)", fd, count, reclen);
				return -1;
			}
			break; // return what we've filled so far; caller will re-issue
		}

		auto* e = (UbaLinuxDirent64*)out;
		e->d_ino = info.fileIndex ? info.fileIndex : 1;
		e->d_off = (s64)next + 1;
		e->d_reclen = reclen;
		e->d_type = S_ISDIR(info.attributes) ? DT_DIR : DT_REG;
		memcpy(e->d_name, nameBuf, nameLen);
		// Zero the tail (name null + alignment padding).
		memset(e->d_name + nameLen, 0, reclen - fixed - nameLen);

		out += reclen;
		dirInfo->it = next;
	}

	long written = (long)(out - base);
	*outErrno = 0;
	DEBUG_LOG_DETOURED(funcName, "(fd=%i, count=%u) -> %ld (pos=%i/%zu)", fd, count, written, dirInfo->it + 1, dirInfo->fileTableOffsets.size());
	return written;
}
#endif

UBA_EXPORT void UBA_WRAPPER(rewinddir)(DIR* dirp)
{
	UBA_INIT_DETOUR(rewinddir, dirp);
	if (IsDirInfo(dirp))
	{
		auto& dirInfo = *AsDirInfo(dirp);
		dirInfo.it = -1;
		DEBUG_LOG_DETOURED("rewinddir", "(%p)", dirp);
		return;
	}

	DEBUG_LOG_TRUE("rewinddir", "(%p)", dirp);
	TRUE_WRAPPER(rewinddir)(dirp);
}

UBA_EXPORT int UBA_WRAPPER(scandir)(const char* dirp, dirent*** namelist, int (*filter)(const dirent*), int (*compar)(const dirent**, const dirent**))
{
	UBA_INIT_DETOUR(scandir, dirp, namelist, filter, compar);
	return Shared_scandir("scandir", dirp, namelist, filter, compar, [](DIR* d) { return UBA_WRAPPER(readdir)(d); });
}
UBA_EXPORT void UBA_WRAPPER(seekdir)(DIR* dirp, long loc)
{
	UBA_INIT_DETOUR(seekdir, dirp, loc);
	UBA_ASSERTF(!IsDirInfo(dirp), "seekdir");
	DEBUG_LOG_TRUE("seekdir", "(%p)", dirp);
	return TRUE_WRAPPER(seekdir)(dirp, loc);
}

UBA_EXPORT long UBA_WRAPPER(telldir)(DIR* dirp)
{
	UBA_INIT_DETOUR(telldir, dirp);
	UBA_ASSERTF(!IsDirInfo(dirp), "telldir");
	DEBUG_LOG_TRUE("telldir", "(%p)", dirp);
	return TRUE_WRAPPER(telldir)(dirp);
}

UBA_EXPORT DIR* UBA_WRAPPER(fdopendir)(int fd)
{
	UBA_INIT_DETOUR(fdopendir, fd);

	SCOPED_READ_LOCK(g_fileHandlesLock, lock);
	auto findIt = g_fileHandles.find(fd);
	if (findIt == g_fileHandles.end())
	{
		DIR* res = TRUE_WRAPPER(fdopendir)(fd);
		DEBUG_LOG_TRUE("fdopendir", "(%i) -> %p (%s)", fd, res, StrError(res != nullptr, errno));
		return res;
	}
	DetouredHandle& h = findIt->second;
	lock.Leave();
	FileObject* fo = h.fileObject;
	FileInfo& info = *fo->fileInfo;
	if (!fo->isDirectory)
	{
		DEBUG_LOG_DETOURED("fdopendir", "(%i) -> nullptr (ENOTDIR)", fd);
		errno = ENOTDIR;
		return nullptr;
	}

	DEBUG_LOG_DETOURED("fdopendir", "(%i)", fd);
	return opendir(info.originalName);
}

UBA_EXPORT int UBA_WRAPPER(glob)(const char* pattern, int flags, int (*errfunc)(const char* epath, int eerrno), glob_t* pglob)
{
	UBA_INIT_DETOUR(glob, pattern, flags, errfunc, pglob);
	int res = TRUE_WRAPPER(glob)(pattern, flags, errfunc, pglob);
	DEBUG_LOG_TRUE("glob", "%s -> %i", pattern, res);
	return res;
}

#if UBA_DEBUG && PLATFORM_LINUX

UBA_EXPORT int UBA_WRAPPER(fstatat64)(int dirfd, const char* pathname, struct stat64* buf, int flags)
{
	UBA_INIT_DETOUR(fstatat64, dirfd, pathname, buf, flags);

	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
	{
		UBA_ASSERT(!flags);
		return Shared_stat("fstatat64", resolvedPath, (struct stat*)buf, [](const char* file, struct stat* attr) { return TRUE_WRAPPER(stat64)(file, (struct stat64*)attr); });
	}
	UBA_ASSERT(!g_runningRemote);
	int res = TRUE_WRAPPER(fstatat64)(dirfd, pathname, buf, flags);
	DEBUG_LOG_TRUE("fstatat64", "%i %s -> %i (%s)", dirfd, pathname, res, StrError(res, errno));
	return res;
}

UBA_EXPORT long UBA_WRAPPER(fpathconf)(int fd, int name)
{
	UBA_INIT_DETOUR(fpathconf, fd, name);
	DEBUG_LOG_TRUE("fpathconf", "");
	UBA_ASSERT(false);
	return TRUE_WRAPPER(fpathconf)(fd, name);
}
UBA_EXPORT long UBA_WRAPPER(pathconf)(char *path, int name)
{
	UBA_INIT_DETOUR(pathconf, path, name);
	DEBUG_LOG_TRUE("pathconf", "");
	UBA_ASSERT(false);
	return TRUE_WRAPPER(pathconf)(path, name);
}

#endif

UBA_EXPORT int UBA_WRAPPER(lstat)(const char *path, struct stat *buf)
{
	UBA_INIT_DETOUR(lstat, path, buf);
	return Shared_stat("lstat", path, buf, [](const char* path, struct stat* buf) { return TRUE_WRAPPER(lstat)(path, buf); }, false);
}

UBA_EXPORT off_t  UBA_WRAPPER(lseek)(int fd, off_t offset, int whence)
{
	UBA_INIT_DETOUR(lseek, fd, offset, whence);
	int res = TRUE_WRAPPER(lseek)(fd, offset, whence);
	DEBUG_LOG_TRUE("lseek", "%i %i %i -> %i", fd, offset, whence, res);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(stat)(const char* file, struct stat* attr)
{
	UBA_INIT_DETOUR(stat, file, attr);
	return Shared_stat("stat", file, attr, [](const char* file, struct stat* attr) { return TRUE_WRAPPER(stat)(file, attr); });
}

#if PLATFORM_LINUX

UBA_EXPORT ssize_t UBA_WRAPPER(listxattr)(const char *path, char *_Nullable list, size_t size)
{
	UBA_INIT_DETOUR(listxattr, path, list, size);

	StringBuffer<> fixedPath;
	FixPath(fixedPath, path);
	DevirtualizePath(fixedPath);

	if (!CanDetour2(fixedPath))
	{
		auto res = TRUE_WRAPPER(listxattr)(path, list, size);
		DEBUG_LOG_TRUE("listxattr", "(NODETOUR) %s -> %ll (%s)", path, res, StrError(res, errno));
		return res;
	}

	StringKey fileKey = ToFilenameKey(fixedPath);

	DirectoryTable::EntryInformation entryInfo;
	if (!Rpc_GetEntryInformation(entryInfo, fileKey, fixedPath, false))
	{
		DEBUG_LOG_TRUE("listxattr", "%s -> -1 (ENOENT)", path);
		errno = ENOENT;
		return -1;
	}

	DEBUG_LOG_TRUE("listxattr", "%s -> -1 (ENOTSUP)", path);
	errno = ENOTSUP;
	return -1;
}

UBA_EXPORT int UBA_WRAPPER(stat64)(const char* file, struct stat64* attr)
{
	UBA_INIT_DETOUR(stat64, file, attr);
	return Shared_stat("stat64", file, (struct stat*)attr, [](const char* file, struct stat* attr) { return TRUE_WRAPPER(stat64)(file, (struct stat64*)attr); });
}

UBA_EXPORT int UBA_WRAPPER(__xstat64)(int ver, const char* file, struct stat64* attr)
{
	UBA_INIT_DETOUR(__xstat64, ver, file, attr);
	UBA_ASSERT(ver == _STAT_VER);
	return Shared_stat("__xstat64", file, (struct stat*)attr, [](const char* file, struct stat* attr) { return TRUE_WRAPPER(__xstat64)(_STAT_VER, file, (struct stat64*)attr); });
}

UBA_EXPORT int UBA_WRAPPER(lstat64)(const char* file, struct stat64* attr)
{
	UBA_INIT_DETOUR(lstat64, file, attr);
	return Shared_stat("lstat64", file, (struct stat*)attr, [](const char* file, struct stat* attr) { return TRUE_WRAPPER(lstat64)(file, (struct stat64*)attr); });
}
#endif

// SIGBUS-tracker logger. When clang.real has atoms.pb.h mmap'd and another
// edge truncates that file (or replaces it via truncate+rewrite), clang's
// already-mapped pages become invalid and the next page-fault fires SIGBUS
// with BUS_ADRERR. This helper appends one line per relevant op so we can
// post-build cross-reference: "who truncated atoms.pb.h while clang was
// reading it?". Single shared file /tmp/uba_path_ops.log; O_APPEND + a
// single ≤PIPE_BUF write makes concurrent writes atomic. Raw syscalls
// bypass libUbaDetours' own wrappers (no re-entry).
//
// Filter: only log paths under /home/honk/git/android/out/ so we don't
// drown in /usr/lib chatter. Adjust the prefix if reproducing elsewhere.
static void LogTruncateOp(const char* op, const char* path, long long length)
{
	if (!path || !*path) return;
	const char kPrefix[] = "/home/honk/git/android/out/";
	const size_t kPrefixLen = sizeof(kPrefix) - 1;
	bool match = true;
	for (size_t i = 0; i < kPrefixLen; ++i) { if (path[i] != kPrefix[i]) { match = false; break; } }
	if (!match) return;

	long fd = RawSyscallDirect(SYS_openat, (long)AT_FDCWD,
		(long)"/tmp/uba_path_ops.log", O_WRONLY | O_CREAT | O_APPEND, 0644).r1;
	if (fd < 0) return;

	char buf[1024]; char* b = buf;
	auto putStr = [&](const char* s) { while (*s) *b++ = *s++; };
	auto putDec = [&](unsigned long long v) {
		char d[24]; int dl = 0;
		if (!v) d[dl++] = '0';
		while (v) { d[dl++] = (char)('0' + v % 10); v /= 10; }
		while (dl--) *b++ = d[dl];
	};
	putStr("pid="); putDec((unsigned long long)RawSyscallDirect(SYS_getpid, 0, 0, 0).r1);
	putStr(" op=");  putStr(op);
	putStr(" len="); putDec((unsigned long long)length);
	putStr(" path="); putStr(path);
	*b++ = '\n';

	RawSyscallDirect(SYS_write, fd, (long)buf, (long)(b - buf));
	RawSyscallDirect(SYS_close, fd, 0, 0);
}

UBA_EXPORT int UBA_WRAPPER(truncate)(const char* path, off_t length)
{
	UBA_INIT_DETOUR(truncate, path, length);
	UBA_ASSERTF(!g_runningRemote, "truncate not implemented for remote execution (path: %s)", path); // TODO: Implement this if it is ever called

	// truncate() bypasses UBA's dirtable: the host has no idea the file size
	// just changed, the dirtable keeps the OLD size, and any concurrent reader
	// that has the file mmap'd at the OLD size will SIGBUS (BUS_ADRERR) on a
	// page-fault past the NEW EOF. This is the recurring `*_extension_atoms.pb.o`
	// SIGBUS in AOSP's protobuf compiles. Fail loudly — if we ever hit it we
	// need to either route the truncate through UBA's RPC (so dirtable stays
	// consistent) or fix the caller to use rename instead.
	LogTruncateOp("truncate", path, (long long)length);
	UBA_ASSERTF(false, "truncate(%s, %lld) — dirtable not updated; concurrent mmap readers will SIGBUS. Route through UBA RPC or use rename instead.",
		path, (long long)length);
	return TRUE_WRAPPER(truncate)(path, length);
}

UBA_EXPORT int UBA_WRAPPER(access)(const char* pathname, int mode)
{
	UBA_INIT_DETOUR(access, pathname, mode);
	return Shared_access("access", pathname, mode);
}

UBA_EXPORT int UBA_WRAPPER(eaccess)(const char* pathname, int mode)
{
	UBA_INIT_DETOUR(eaccess, pathname, mode);
	return Shared_access("eaccess", pathname, mode, /*strict=*/true);
}

UBA_EXPORT int UBA_WRAPPER(faccessat)(int dirfd, const char *pathname, int mode, int flags)
{
	UBA_INIT_DETOUR(faccessat, dirfd, pathname, mode, flags);
	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
	{
		// UBA_ASSERT(flags == 0); 
		return Shared_access("faccessat", resolvedPath, mode);
	}
	UBA_ASSERT(!g_runningRemote);
	return TRUE_WRAPPER(faccessat)(dirfd, pathname, mode, flags);
}

#if PLATFORM_LINUX
UBA_EXPORT int UBA_WRAPPER(__fxstatat)(int ver, int dirfd, const char* pathname, struct stat* buf, int flags)
{
	UBA_INIT_DETOUR(__fxstatat, ver, dirfd, pathname, buf, flags);
	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
		return Shared_stat("__fxstatat", resolvedPath, buf, [ver](const char* file, struct stat* attr) { return TRUE_WRAPPER(__xstat)(ver, file, attr); });
	DEBUG_LOG_TRUE("__fxstatat", "%i %s", dirfd, pathname);
	return TRUE_WRAPPER(__fxstatat)(ver, dirfd, pathname, buf, flags);
}

UBA_EXPORT int UBA_WRAPPER(__fxstatat64)(int ver, int dirfd, const char* pathname, struct stat64* buf, int flags)
{
	static_assert(sizeof(struct stat64) == sizeof(struct stat));
	UBA_INIT_DETOUR(__fxstatat64, ver, dirfd, pathname, buf, flags);
	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
		return Shared_stat("__fxstatat64", resolvedPath, (struct stat*)buf, [ver](const char* file, struct stat* attr) { return TRUE_WRAPPER(__xstat64)(ver, file, (struct stat64*)attr); });
	DEBUG_LOG_TRUE("__fxstatat64", "%i %s", dirfd, pathname);
	return TRUE_WRAPPER(__fxstatat64)(ver, dirfd, pathname, buf, flags);
}

UBA_EXPORT int UBA_WRAPPER(__xstat)(int ver, const char* file, struct stat* attr)
{
	UBA_INIT_DETOUR(__xstat, ver, file, attr);
	return Shared_stat("__xstat", file, attr, [ver](const char* file, struct stat* attr) { return TRUE_WRAPPER(__xstat)(ver, file, attr); });
}

UBA_EXPORT int UBA_WRAPPER(__lxstat)(int ver, const char* file, struct stat* attr)
{
	UBA_INIT_DETOUR(__lxstat, ver, file, attr);
	return Shared_stat("__lxstat", file, attr, [ver](const char* file, struct stat* attr) { return TRUE_WRAPPER(__lxstat)(ver, file, attr); });
}

UBA_EXPORT int UBA_WRAPPER(__fxstat)(int ver, int fd, struct stat* attr)
{
	UBA_INIT_DETOUR(__fxstat, ver, fd, attr);
	return Shared_fstat("__fxstat", fd, attr, [ver](int fd, struct stat* attr) { return TRUE_WRAPPER(__fxstat)(ver, fd, attr); });
}

UBA_EXPORT int UBA_WRAPPER(__lxstat64)(int ver, const char* file, struct stat64* attr)
{
	static_assert(sizeof(struct stat64) == sizeof(struct stat));
	UBA_INIT_DETOUR(__lxstat64, ver, file, attr);
	return Shared_stat("__lxstat64", file, (struct stat*)attr, [ver](const char* file, struct stat* attr) { return TRUE_WRAPPER(__lxstat64)(ver, file, (struct stat64*)attr); });
}

UBA_EXPORT int UBA_WRAPPER(statx)(int dirfd, const char* pathname, int flags, unsigned int mask, struct statx* statxbuf)
{
	UBA_INIT_DETOUR(statx, dirfd, pathname, flags, mask, statxbuf);
	return Shared_statx("statx", dirfd, pathname, flags, mask, statxbuf);
}
#endif

namespace uba
{
	inline int LdpreloadRename(const char* o, const char* n)
	{
		return TRUE_WRAPPER(rename)(o, n);
	}
}

UBA_EXPORT int UBA_WRAPPER(rename)(const char* oldpath, const char* newpath)
{
	UBA_INIT_DETOUR(rename, oldpath, newpath);
	return Shared_rename("rename", oldpath, newpath, errno, LdpreloadRename);
}

UBA_EXPORT int UBA_WRAPPER(chmod)(const char* pathname, mode_t mode)
{
	UBA_INIT_DETOUR(chmod, pathname, mode);

	StringBuffer<> fixedName;
	FixPath(fixedName, pathname);
	DevirtualizePath(fixedName);

	if (!CanDetour2(fixedName))
	{
		int res = TRUE_WRAPPER(chmod)(pathname, mode);
		DEBUG_LOG_TRUE("chmod", "%s %i -> %i (%s)", pathname, mode, res, StrError(res, errno));
		return res;
	}

	StringKey key = ToFilenameKey(fixedName);

	DirectoryTable::EntryInformation entryInfo;
	if (!Rpc_GetEntryInformation(entryInfo, key, fixedName, false))
	{
		errno = ENOENT;
		DEBUG_LOG_TRUE("chmod", "%s %i -> -1 (ENOENT)", pathname, mode);
		return -1;
	}

	if (entryInfo.attributes == mode)
	{
		DEBUG_LOG_DETOURED("chmod", "(NOCHANGE) %s %i -> 0", pathname, mode);
		return 0;
	}

	u32 errorCode;
	{
		RPC_MESSAGE(Chmod, chmod);
		writer.WriteStringKey(key);
		writer.WriteString(fixedName);
		writer.WriteU32(mode);
		BinaryReader reader = writer.Flush();
		errorCode = reader.ReadU32();
		//DEBUG_LOG_PIPE(L"MoveFile", L"%ls to %ls", lpExistingFileName, lpNewFileName);
	}

	int res = errorCode == 0 ? 0 : -1;
	DEBUG_LOG_DETOURED("chmod", "%s %i -> %i (%s)", pathname, mode, res, StrError(res, errorCode));

	errno = errorCode;
	return res;
}

UBA_EXPORT int UBA_WRAPPER(renameat)(int olddirfd, const char* oldpath, int newdirfd, const char* newpath)
{
	UBA_INIT_DETOUR(renameat, olddirfd, oldpath, newdirfd, newpath);

	StringBuffer<> temp1;
	const char* resolvedOldPath = ResolvePath(olddirfd, oldpath, temp1);
	UBA_ASSERT(resolvedOldPath);
	StringBuffer<> temp2;
	const char* resolvedNewPath = ResolvePath(newdirfd, newpath, temp2);
	UBA_ASSERT(resolvedNewPath);
	return Shared_rename("renameat", resolvedOldPath, resolvedNewPath, errno, LdpreloadRename);
}

#if PLATFORM_LINUX
UBA_EXPORT int UBA_WRAPPER(renameat2)(int olddirfd, const char* oldpath, int newdirfd, const char* newpath, unsigned int flags)
{
	UBA_INIT_DETOUR(renameat2, olddirfd, oldpath, newdirfd, newpath, flags);
	(void)flags;

	StringBuffer<> temp1;
	const char* resolvedOldPath = ResolvePath(olddirfd, oldpath, temp1);
	UBA_ASSERT(resolvedOldPath);
	StringBuffer<> temp2;
	const char* resolvedNewPath = ResolvePath(newdirfd, newpath, temp2);
	UBA_ASSERT(resolvedNewPath);
	return Shared_rename("renameat2", resolvedOldPath, resolvedNewPath, errno, uba::LdpreloadRename);
}
#endif

UBA_EXPORT int UBA_WRAPPER(utimensat)(int dirfd, const char* pathname, const struct timespec* times, int flags)
{
	UBA_INIT_DETOUR(utimensat, dirfd, pathname, times, flags);

	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
	{
		StringBuffer<> fixedPath;
		FixPath(fixedPath, resolvedPath);
		DevirtualizePath(fixedPath);
		FileAttributes fileAttr;
		Shared_GetFileAttributes(fileAttr, fixedPath);
		if (!fileAttr.exists)
		{
			DEBUG_LOG_DETOURED("utimensat", "%s -> -1 (ENOENT)", fixedPath.data);
			errno = ENOENT;
			return -1;
		}

		UBA_ASSERT(flags == 0);

		if (fileAttr.data.st_size == InvalidValue) // Means there is a file handle for it
		{
			SCOPED_READ_LOCK(g_fileHandlesLock, lock);
			for (auto& kv : g_fileHandles)
			{
				int fd = kv.first;
				DetouredHandle& h = kv.second;
				if (!fixedPath.Equals(h.fileObject->fileInfo->originalName))
					continue;
				DEBUG_LOG_TRUE("utimensat", "(futimens) %s", fixedPath.data);
				return futimens(fd, times);
			}
			UBA_ASSERTF(false, "Expected to find %s in file handles list", fixedPath.data);
		}

		// TODO: This should be added to the overlay and applied if process finish successfully
		Rpc_WriteLogf("Skipping utimensat on %s. Needs fix!", resolvedPath);
		return 0;
	}

	UBA_ASSERT(g_runningRemote);
	int res = TRUE_WRAPPER(utimensat)(dirfd, pathname, times, flags);
	DEBUG_LOG_TRUE("utimensat", "(%s) -> %i (%s)", pathname, res, StrError(res, errno));
	return res;
}

UBA_EXPORT int UBA_WRAPPER(symlink)(const char* symlinkContent, const char* symlinkFile)
{
	UBA_INIT_DETOUR(symlink, symlinkContent, symlinkFile);

	StringBuffer<> symlinkFilePath;
	FixPath(symlinkFilePath, symlinkFile);
	DevirtualizePath(symlinkFilePath);

	StringBuffer<> symlinkContentPath;
	if (IsAbsolutePath(symlinkContent))
		FixPath(symlinkContentPath, symlinkContent);
	else
		FixPath(symlinkContentPath, ToView(symlinkContent), ToView(symlinkFilePath).GetPath(true));

	DevirtualizePath(symlinkContentPath);
	if (IsAbsolutePath(symlinkContent))
		symlinkContent = symlinkContentPath.data;

	if (!CanDetour2(symlinkContentPath) && !CanDetour2(symlinkFilePath))
	{
		DEBUG_LOG_TRUE("symlink", "(file: %s content: %s)", symlinkFile, symlinkContent);
		return TRUE_WRAPPER(symlink)(symlinkContent, symlinkFile);
	}

	StringKey contentPathKey = ToFilenameKey(symlinkContentPath);
	StringKey filePathKey = ToFilenameKey(symlinkFilePath);

	// Register the SYMLINK ITSELF in the dirtable, not its target. POSIX: symlink mode bits ignored;
	// mode=S_IFLNK|0777, size=target string length, mtime=now.
	DirectoryTable::EntryInformation info;
	info.attributes = S_IFLNK | 0777;
	info.size = u64(strlen(symlinkContent));
	info.lastWrite = 0; // host's symlink() doesn't let us set mtime; refresh later if needed

	RPC_MESSAGE(Symlink, copyFile)
	writer.WriteStringKey(filePathKey);
	writer.WriteString(symlinkFilePath);
	writer.WriteStringKey(contentPathKey);
	writer.WriteString(symlinkContentPath);
	writer.WriteString(symlinkContent);
	writer.WriteFileSize(info.size);
	writer.WriteFileTime(info.lastWrite);
	writer.WriteFileAttributes(info.attributes);
	BinaryReader reader = writer.Flush();
	bool success = reader.ReadBool();
	u32 error = reader.ReadU32();
	DirTableSize directoryTableSize = FromU64(reader.ReadU64());
	RPC_MESSAGE_END

	g_directoryTable.ParseDirectoryTable(directoryTableSize);

	errno = error;
	int res = success ? 0 : -1;
	DEBUG_LOG_TRUE("symlink", "(file: %s content: %s) -> %i (%s)", symlinkFilePath.data, symlinkContent, res, StrError(res, error));
	return res;
}

UBA_EXPORT ssize_t UBA_WRAPPER(pread)(int __fd, void * __buf, size_t __nbyte, off_t __offset)
{
	return TRUE_WRAPPER(pread)(__fd, __buf, __nbyte, __offset);
}

UBA_EXPORT ssize_t UBA_WRAPPER(read)(int fd, void *buf, size_t nbyte)
{
	UBA_INIT_DETOUR(read, fd, buf, nbyte)
	// char filePath[PATH_MAX];
	// if (fcntl(fd, F_GETPATH, filePath) != -1)
	// {
	// 	// printf("***** READ: %d %s bytes: %lu\n",fd, filePath, nbyte);
	// 	// do something with the file path
	// }
	ssize_t res = TRUE_WRAPPER(read)(fd, buf, nbyte);
	DEBUG_LOG_TRUE("read", "%u %llu -> %llu", fd, nbyte, res);
	return res;
}

int Shared_DeleteFile(const char* funcName, const char* pathname)
{
	return Shared_deleteFile(funcName, pathname, errno, [&](const char* p) {
		int res = TRUE_WRAPPER(unlink)(p);
		DEBUG_LOG_TRUE(funcName, "(%s) -> %i (%s)", p, res, StrError(res, errno));
		return res;
	});
}

UBA_EXPORT int UBA_WRAPPER(remove)(const char* pathname)
{
	UBA_INIT_DETOUR(remove, pathname);
	// TODO: Should check if pathname is a dir, in that case call rmdir
	return Shared_DeleteFile("remove", pathname);
}

int Shared_link(const char* func, const char* oldpath, const char* newpath)
{
	oldpath = ResolveProcSelfFd(oldpath);
	newpath = ResolveProcSelfFd(newpath);
	StringBuffer<> fromPath;
	FixPath(fromPath, oldpath);
	DevirtualizePath(fromPath);
	StringBuffer<> toPath;
	FixPath(toPath, newpath);
	DevirtualizePath(toPath);

	if (!CanDetour2(toPath))
	{
		UBA_ASSERT(!CanDetour2(fromPath));
		// Pass FixPath'd absolute paths to the kernel — never the raw
		// user oldpath/newpath.
		int res = TRUE_WRAPPER(link)(fromPath.data, toPath.data);
		DEBUG_LOG_TRUE(func, "(NODETOUR) %s to %s -> %i (%s)", fromPath.data, toPath.data, res, StrError(res, errno));
		return res;
	}

	StringKey fromKey = ToFilenameKey(fromPath);

	DirectoryTable::EntryInformation fromEntryInfo;
	if (!Rpc_GetEntryInformation(fromEntryInfo, fromKey, fromPath, false))
	{
		DEBUG_LOG_DETOURED(func, "(DIRTABLE) %s to %s -> -1 (ENOENT)", oldpath, newpath);
		errno = ENOENT;
		return -1;
	}
	UBA_ASSERT(!IsDirectory(fromEntryInfo.attributes));

	StringKey toKey = ToFilenameKey(toPath);

	DirectoryTable::EntryInformation toEntryInfo;
	if (Rpc_GetEntryInformation(toEntryInfo, toKey, toPath, false))
	{
		DEBUG_LOG_DETOURED(func, "(DIRTABLE) %s to %s -> -1 (EEXIST)", oldpath, newpath);
		errno = EEXIST;
		return -1;
	}

	StringBuffer<> newFromPath;
	StringBuffer<> newToPath;

	RPC_MESSAGE(CopyFile, copyFile);
	writer.WriteStringKey(fromKey);
	writer.WriteString(fromPath);
	writer.WriteU64(fromEntryInfo.size);
	writer.WriteU64(fromEntryInfo.lastWrite);
	writer.WriteU32(fromEntryInfo.attributes);
	writer.WriteStringKey(toKey);
	writer.WriteString(toPath);
	BinaryReader reader = writer.Flush();
	reader.ReadString(newFromPath);
	reader.ReadString(newToPath);
	u32 closeId = reader.ReadU32();
	u32 lastError = reader.ReadU32();
	DirTableSize directoryTableSize = FromU64(reader.ReadU64());
	RPC_MESSAGE_END;

	g_directoryTable.ParseDirectoryTable(directoryTableSize);

	UBA_ASSERT(closeId != ~0u);
	UBA_ASSERT(closeId != 0);

	int res = TRUE_WRAPPER(link)(newFromPath.data, newToPath.data);
	DEBUG_LOG_TRUE(func, "%s to %s (%s to %s) -> %i (%s)", oldpath, newpath, newFromPath.data, newToPath.data, res, StrError(res, errno));

	bool deleteOnClose = res != 0; // If failing to copy we set deleteOnClose
	Rpc_UpdateCloseHandle(newToPath.data, closeId, deleteOnClose, "", {}, fromEntryInfo.size, fromEntryInfo.lastWrite, fromEntryInfo.attributes, true);

	return res;
}

UBA_EXPORT int UBA_WRAPPER(link)(const char* oldpath, const char* newpath)
{
	UBA_INIT_DETOUR(link, oldpath, newpath);
	return Shared_link("link", oldpath, newpath);
}

UBA_EXPORT int UBA_WRAPPER(linkat)(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, int flags)
{
	UBA_INIT_DETOUR(linkat, olddirfd, oldpath, newdirfd, newpath, flags);
	StringBuffer<> temp1;
	const char* resolvedOldPath = ResolvePath(olddirfd, oldpath, temp1);
	UBA_ASSERT(resolvedOldPath);
	StringBuffer<> temp2;
	const char* resolvedNewPath = ResolvePath(newdirfd, newpath, temp2);
	UBA_ASSERT(resolvedNewPath);
	UBA_ASSERT(!flags);
	return Shared_link("linkat", resolvedOldPath, resolvedNewPath);
}

UBA_EXPORT int UBA_WRAPPER(unlink)(const char* pathname)
{
	UBA_INIT_DETOUR(unlink, pathname);
	return Shared_DeleteFile("unlink", pathname);
}

UBA_EXPORT int UBA_WRAPPER(unlinkat)(int dirfd, const char *pathname, int flags)
{
	UBA_INIT_DETOUR(unlinkat, dirfd, pathname, flags);

	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
	{
		if (flags == AT_REMOVEDIR)
		{
			int err = 0;
			int rc = Shared_rmdir("unlinkat/rmdir", resolvedPath, err, [](const char* p) { return TRUE_WRAPPER(rmdir)(p); });
			if (rc == -1 && err)
				errno = err;
			return rc;
		}
		return Shared_DeleteFile("unlinkat", resolvedPath);
	}
	// dirfd not in g_fileHandles (raw-syscall open, or open-flag bypass). Pass through to kernel —
	// dirtable is best-effort here, kernel does the actual delete.
	DEBUG_LOG_TRUE("unlinkat", "(%i) %s (untracked dirfd, kernel passthrough)", dirfd, pathname);
	return TRUE_WRAPPER(unlinkat)(dirfd, pathname, flags);
}

void FlattenArgs(StringBufferBase& out, const char* const argv[])
{
	if (!argv)
		return;
	for (u32 i = 0; argv[i]; ++i)
	{
		if (i != 0)
			out.Append(' ');
		out.Append(argv[i]);
	}
}

bool ExecuteHostRun(StringBufferBase& out, const char* const* argv, bool removeLineFeed = true)
{
	{
		StringBuffer<4096> command;
		FlattenArgs(command, argv);
		DEBUG_LOG_DETOURED("HostRun", "%s", command.data)
	}
	RPC_MESSAGE(HostRun, getFullFileName);
	u16& size = *(u16*)writer.AllocWrite(2);
	u64 pos = writer.GetPosition();
	for (u32 i = 0; argv[i]; ++i)
		writer.WriteString(argv[i]);
	size = u16(writer.GetPosition() - pos);

	BinaryReader reader = writer.Flush();
	bool success = reader.ReadBool();
	reader.ReadString(out);
	
	if (removeLineFeed && out.count && out.data[out.count-1] == '\n')
		out.Resize(out.count-1);

	if (!success)
		DEBUG_LOG("HOSTRUN FAILED: %s", out.data)
	return success;
}

int SpawnEcho(char* str, pid_t* pid, const posix_spawn_file_actions_t* file_actions, const posix_spawnattr_t* attrp, char* const envp[])
{
#if 0
	static Atomic<u32> counter;
	StringBuffer<> tempFile;
	tempFile.Append(g_systemTemp).EnsureEndsWithSlash().Append("UbaTempFile").AppendValue(getpid()).Append('_').AppendValue(counter++);
	int fd = TRUE_WRAPPER(open)(tempFile.data, O_CREAT|O_TRUNC|O_WRONLY, S_IRUSR | S_IWUSR);
	TRUE_WRAPPER(write)(fd, str, strlen(str));
	TRUE_WRAPPER(close)(fd);

	DEBUG_LOG("Created %s for cat", tempFile.data);
	char cmd[] = "/bin/cat"; 
	char* const argv2[] = { cmd, tempFile.data, nullptr };
	int res = TRUE_WRAPPER(posix_spawn)(pid, cmd, file_actions, attrp, argv2, envp);
	DEBUG_LOG_TRUE("posix_spawn", "(CAT) %s (pid: %u) -> %i", str, *pid, res);
#else
	char* const env[] = { nullptr };
	char cmd[] = "/bin/echo"; 
	char* const argv2[] = { cmd, str, nullptr };
	int res = TRUE_WRAPPER(posix_spawn)(pid, cmd, file_actions, attrp, argv2, env);
	DEBUG_LOG_TRUE("posix_spawn", "(ECHO) %s (pid: %u) -> %i", str, *pid, res);
#endif
	return res;
}

void UnsupportedHostRun(char* const argv[], const char* msg)
{
	StringBuffer<4096> command;
	FlattenArgs(command, argv);
	UbaAssert(msg, __FILE__, __LINE__, command.data, true, 1999, nullptr, 0);
}


// the header.

int shared_posix_spawn(const char* func, pid_t* pid, const char* path, const posix_spawn_file_actions_t* file_actions, const posix_spawnattr_t* attrp, char* const argv[], char* const envp[])
{
	UBA_INIT_DETOUR(posix_spawn, pid, path, file_actions, attrp, argv, envp);

	{
		//StringBuffer<4096> command;
		//FlattenArgs(command, argv);
		//DEBUG_LOG("RUNNING: %s", command.data);
	}

	const char* tempArgv[1024];
	StringBuffer<> result;
	StringBuffer<> additionalArg;

	bool fixupPath = true;

	if (strstr(path, "xcode-select"))
	{
		if (strcmp(argv[1], "--print-path") != 0)
			UbaAssert("xcode-select only supported with --print-path", __FILE__, __LINE__, "", true, 1999, nullptr, 0);
		if (!ExecuteHostRun(result, argv))
			return -1;
		return SpawnEcho(result.data, pid,  file_actions, attrp, envp);
	}
	
	if(strstr(path, "xcrun"))
	{
		if (strcmp(argv[1], "--sdk") != 0)
			UnsupportedHostRun(argv, "xcrun unsupported first param");

		if (strcmp(argv[3], "--find") == 0)
		{
			if (!ExecuteHostRun(result, argv))
				return -1;
			return SpawnEcho(result.data, pid,  file_actions, attrp, envp);
		}
		
		if (strcmp(argv[3], "metal") != 0 && strcmp(argv[3], "metallib") != 0)
			UnsupportedHostRun(argv, "xcrun unsupported third param");

		const char* argv2[] = { argv[0], argv[1], argv[2], "--find", argv[3], 0 };
		if (!ExecuteHostRun(result, argv2))
			return -1;

#if 0 // This does not seem to be needed anymore. If we run into this again then we should instead use realpath query to host since below logic does not work with newer sdk
		// This will return the trampoline metal which we don't want
		if (const char* usrbin = strstr(result.data, "/bin/metal"))
		{
			result.Resize(usrbin - result.data);
			result.Append("/metal/");
			if (strcmp(argv[2], "macosx") == 0)
				result.Append("macos");
			else
				result.Append("ios");
			result.Append("/bin/").Append(argv[3]);
		}
#endif

		path = result.data;

		u32 argc3 = 0;
		tempArgv[argc3++] = result.data;
		for (int i=4;argv[i]; ++i)
			tempArgv[argc3++] = argv[i];
		if (Equals(argv[3], "metal"))
		{
			// This is needed because we want clang cache to be local to machine and not be under the host machine's temp (which might not match remote machine's temp)
			additionalArg.Append("-fmodules-cache-path=").Append(g_systemTemp).EnsureEndsWithSlash().Append("clangcache");
			tempArgv[argc3++] = additionalArg.data;
		}
		tempArgv[argc3] = 0;
		argv = (char*const*)tempArgv;
		fixupPath = false;
	}
	//DEBUG_LOG("LIBRARY_SEARCH_PATHS: %s", getenv("LIBRARY_SEARCH_PATHS"));
	//DEBUG_LOG("PATH: %s", getenv("PATH"));

	ProcessCreator pc;
	int res = pc.SendMessage(MessageType_CreateProcess, "CreateProcess", path, argv, envp, fixupPath, false);
	if (res != 0)
	{
		DEBUG_LOG_DETOURED(func, "SendMessage failed");
		return res;
	}

	#if UBA_DEBUG_LOG_ENABLED
	DEBUG_LOG_TRUE(func, "%s (%s)", pc.realApplication.data(), pc.logFile.data());
	for (u32 i = 0; pc.fixedArgv[i]; ++i)
		DEBUG_LOG("            %s", pc.fixedArgv[i]);
	#endif

	constexpr u32 maxRetries = 10;
	for (u32 attempt = 0; ; ++attempt)
	{
		res = TRUE_WRAPPER(posix_spawn)(pid, pc.realApplication.data(), file_actions, attrp, pc.fixedArgv, (char**)pc.envvars.data());
		if (res == 0 || errno != ETXTBSY || attempt >= maxRetries)
			break;
		Sleep(10*(attempt+1));
		DEBUG_LOG_TRUE(func, "ETXTBSY retry %u for %s", attempt + 1, pc.realApplication.data());

	}
	bool success = res == 0;

	SendStartProcess(pc.processId, *pid, success, res);
	DEBUG_LOG("         Child process started %s -> %i (pid: %i)", path, res, *pid);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(posix_spawn)(pid_t* pid, const char* path, const posix_spawn_file_actions_t* file_actions, const posix_spawnattr_t* attrp, char* const argv[], char* const envp[])
{
	return shared_posix_spawn("posix_spawn", pid, path, file_actions, attrp, argv, envp);
}

UBA_EXPORT int UBA_WRAPPER(posix_spawnp)(pid_t* pid, const char* file, const posix_spawn_file_actions_t* file_actions, const posix_spawnattr_t* attrp, char* const argv[], char* const envp[])
{
	return shared_posix_spawn("posix_spawnp", pid, file, file_actions, attrp, argv, envp);
}

UBA_EXPORT pid_t UBA_WRAPPER(wait)(int* status)
{
	UBA_INIT_DETOUR(wait, status);
	pid_t res = TRUE_WRAPPER(wait)(status);
	DEBUG_LOG_TRUE("wait", "%i -> %i", status ? *status : 0, res);
	return res;
}

UBA_EXPORT pid_t UBA_WRAPPER(waitpid)(pid_t pid, int* status, int options)
{
	UBA_INIT_DETOUR(waitpid, pid, status, options);
	// Always pass status to waitpid() so we can inspect WIFEXITED.
	int resStatus = 0;
	pid_t res = TRUE_WRAPPER(waitpid)(pid, &resStatus, options);
	DEBUG_LOG_TRUE("waitpid", "(%i) -> %i (%i)", pid, res, resStatus);
	// Gate on `res > 0`: WNOHANG returns 0 with status untouched (stays 0),
	// and WIFEXITED(0) is TRUE — without this gate, every WNOHANG-poll
	// (e.g. rsync's main loop) fires Rpc_UpdateTables and floods the host.
	if (res > 0 && WIFEXITED(resStatus))
		Rpc_UpdateTables();
	if (status)
		*status = resStatus;
	return res;
}

const char* GetResult(siginfo_t* info)
{
	if (!info)
		return "null";
	int code = info->si_code;
	if (code == CLD_EXITED)
		return "Exited";
	if (code == CLD_KILLED)
		return "Killed";
	if (code == CLD_STOPPED)
		return "Stopped";
	if (code == CLD_CONTINUED)
		return "Continued";
	if (code == CLD_TRAPPED)
		return "Trapped";
	return "Running";
}

UBA_EXPORT int UBA_WRAPPER(waitid)(idtype_t idtype, id_t id, siginfo_t* infop, int options)
{
	UBA_INIT_DETOUR(waitid, idtype, id, infop, options);
	auto res = TRUE_WRAPPER(waitid)(idtype, id, infop, options);
	DEBUG_LOG_TRUE("waitid", "%i -> %i (%s)", id, res, GetResult(infop));
	// waitid with WNOHANG sets infop->si_pid = 0 when no child reaped;
	// si_code stays whatever it was (often 0 = uninitialised). Gate on
	// res == 0 (success) AND infop->si_pid != 0 to ensure a child was
	// actually reaped before firing Rpc_UpdateTables.
	if (res == 0 && infop && infop->si_pid != 0 && infop->si_code == CLD_EXITED)
		Rpc_UpdateTables();
	return res;
}

UBA_EXPORT pid_t UBA_WRAPPER(wait3)(int* status, int options, struct rusage* rusage)
{
	UBA_INIT_DETOUR(wait3, status, options, rusage);
	int resStatus = 0;
	pid_t res = TRUE_WRAPPER(wait3)(&resStatus, options, rusage);
	DEBUG_LOG_TRUE("wait3", "-> %i (%i)", res, resStatus);
	// Same WNOHANG-poll concern as waitpid — gate on res > 0.
	if (res > 0 && WIFEXITED(resStatus))
		Rpc_UpdateTables();
	if (status)
		*status = resStatus;
	return res;
}

UBA_EXPORT pid_t UBA_WRAPPER(wait4)(pid_t pid, int* status, int options, struct rusage* rusage)
{
	UBA_INIT_DETOUR(wait4, pid, status, options, rusage);
	int resStatus = 0;
	pid_t res = TRUE_WRAPPER(wait4)(pid, &resStatus, options, rusage);
	// Same WNOHANG-poll concern as waitpid — gate on res > 0.
	if (res > 0 && WIFEXITED(resStatus))
		Rpc_UpdateTables();
	DEBUG_LOG_TRUE("wait4", "(pid %i) -> %i (%i)", pid, res, resStatus);
	if (status)
		*status = resStatus;
	return res;
}

UnorderedSet<TString> g_handledLibraries;

void Shared_LoadLibrary(const char*& path, const char* const* loaderPaths, StringBufferBase& tempBuf)
{
	StringBuffer<512> virtualPath;
	Rpc_GetFullFileName2(path, tempBuf, virtualPath, loaderPaths);
	StringView originalPath = StringView(virtualPath).GetPath();
	StringBuffer<> error;
	BinaryInfo info;
	ParseBinary(tempBuf, originalPath, info, [&](const tchar* import, bool isKnown, const char* const* importLoaderPaths)
	{
		if (!g_handledLibraries.insert(import).second)
			return;
		StringBuffer<> temp;
		Shared_LoadLibrary(import, importLoaderPaths, temp);
	}, error);
	if (error.count)
		DEBUG_LOG(error.data);
}

UBA_EXPORT void* UBA_WRAPPER(dlopen)(const char* path, int mode)
{
	UBA_INIT_DETOUR(dlopen, path, mode);

	auto runTrue = [&]()
		{
			void* res = TRUE_WRAPPER(dlopen)(path, mode);
			DEBUG_LOG_TRUE("dlopen", "%s (%i) -> 0x%x", path, mode, res);
			return res;
		};

	StringBuffer<> tempBuf;
	if (g_isUsingLocalBinary || !path || !*path)
		return runTrue();

#if PLATFORM_MAC
	if (StartsWith(path, "@rpath/"))
	{
		path += 7;
		const char* loaderPaths[] = { "/", 0 };
		if (g_handledLibraries.insert(path).second)
			Shared_LoadLibrary(path, loaderPaths, tempBuf);
	}
	else if (!StartsWith(path, "/System") && !StartsWith(path, "/usr/lib"))
	{
		u64 nameLen = 0;
		Rpc_GetFullFileName(path, nameLen, tempBuf, false);
	}
#else

	//#if PLATFORM_LINUX
	//if (StartsWith(path, "/usr/bin/"))
	//	return runTrue();
	//#endif

	if (!IsKnownSystemFile(ToView(path).GetFileName().data))
	{
		const char* loaderPaths[] = { "/", 0 };
		if (g_handledLibraries.insert(path).second)
			Shared_LoadLibrary(path, loaderPaths, tempBuf);
		if (const char* name = TStrrchr(path, '/')) // We want to use LD_LIBRARY_PATH to find the .so file after downloading it
			path = name + 1;
	}
#endif

	return runTrue();
}

UBA_EXPORT int UBA_WRAPPER(dladdr)(const void *addr, Dl_info *info)
{
	UBA_INIT_DETOUR(dladdr, addr, info);
	int res = TRUE_WRAPPER(dladdr)(addr, info);
	if (res && info->dli_fname && *info->dli_fname && StartsWith(info->dli_fname, g_exeDir.data))
	{
		StringBuffer<PATH_MAX> newPath;
		newPath.AppendDir(g_virtualApplication).Append('/').Append(info->dli_fname + g_exeDir.count - 1); // TODO: Make g_handledLibraries a map and store the real path
		info->dli_fname = g_memoryBlock.Strdup(newPath).data;
	}
	//DEBUG_LOG_TRUE("dladdr", "%s -> %i", (info->dli_fname&&*info->dli_fname)?info->dli_fname:"", res);
	return res;
}

int Internal_exec(const char* func, const char* pathname, char* const _Nullable argv[], char* const _Nullable envp[], bool fixupPath)
{
	UBA_INIT_DETOUR(execve, pathname, argv, envp);

	// in vfork it is common that all fds are closed, and we need this one for logging.
	// Also, we can leak it with O_CLOEXEC since it will go away with a successful execve.
	// LD_PRELOAD-only — the static stub doesn't go through libc and never closes g_debugFile this way.
	#if UBA_DEBUG_LOG_ENABLED
	if (TRUE_WRAPPER(fcntl)(g_debugFile, F_GETFD) == -1 && errno == EBADF)
		g_debugFile = (FileHandle)TRUE_WRAPPER(open)(g_debugLogPath.data, O_APPEND | O_WRONLY | O_CLOEXEC, S_IRUSR | S_IWUSR);
	#endif

	auto trueExecve = [](const char* p, char* const av[], char* const ev[]) -> int
	{
		if (TRUE_WRAPPER(execve)(p, av, ev) == 0) return 0;
		return errno;
	};
	auto trueNanosleepUs = [](u32 us)
	{
		struct timespec ts { 0, long(us) * 1000 };
		nanosleep(&ts, nullptr);
	};

	int r = Shared_Internal_exec(func, pathname, argv, envp, fixupPath, trueExecve, trueNanosleepUs, ldpreload_snapshot);
	if (r < 0)
	{
		errno = -r;
		return -1;
	}
	return r;
}

UBA_EXPORT int UBA_WRAPPER(execv)(const char* path, char* const argv[])
{
	return Internal_exec("execv", path, argv, environ, true);
}

UBA_EXPORT int UBA_WRAPPER(execve)(const char* pathname, char* const _Nullable argv[], char* const _Nullable envp[])
{
	return Internal_exec("execve", pathname, argv, envp, true);
}

UBA_EXPORT int UBA_WRAPPER(execvp)(const char* file, char* const argv[])
{
	// This devirtualize should not be needed but fixes Mac ld for some weird reason. This should be fixed up deeper in to the callstack
	StringBuffer<> temp(file);
	DevirtualizePath(temp);
	file = temp.data;
	// Remove above after debugged

	return Internal_exec("execvp", file, argv, environ, false);
}

UBA_EXPORT int UBA_WRAPPER(execl)(const char *path, const char *arg0, ...)
{
	DEBUG_LOG_TRUE("execl", "");
	UBA_ASSERTF(false, "execl NotImplemented");
	return -1;
}

UBA_EXPORT int UBA_WRAPPER(execle)(const char *path, const char *arg0, ...)
{
	DEBUG_LOG_TRUE("execle", "");
	UBA_ASSERTF(false, "execle NotImplemented");
	return -1;
}

UBA_EXPORT int UBA_WRAPPER(execlp)(const char *file, const char *arg0, ...)
{
	DEBUG_LOG_TRUE("execlp", "");
	UBA_ASSERTF(false, "execlp NotImplemented");
	return -1;
}

#if PLATFORM_LINUX
UBA_EXPORT int UBA_WRAPPER(fexecve)(int fd, char *const argv[], char *const envp[])
{
	DEBUG_LOG_TRUE("fexecve", "");
	char path[PATH_MAX];
	char procLink[64];
	snprintf(procLink, sizeof(procLink), "/proc/self/fd/%d", fd);
	ssize_t n = readlink(procLink, path, sizeof(path) - 1);
	if (n < 0) {
		DEBUG_LOG_TRUE("fexecve", "readlink failed fd=%d", fd);
		return TRUE_WRAPPER(fexecve)(fd, argv, envp);
	}
	path[n] = 0;
	DEBUG_LOG_DETOURED("fexecve", "fd=%d -> %s", fd, path);
	return Internal_exec("fexecve", path, argv, envp, false);
}
#endif

#if PLATFORM_MAC
UBA_EXPORT int UBA_WRAPPER(execvP)(const char *file, const char *search_path, char *const argv[])
{
	DEBUG_LOG_TRUE("execvP", "");
	UBA_ASSERTF(false, "execvP NotImplemented");
	return -1;
}
#endif

namespace uba
{
	pid_t uba_real_fork()
	{
		return TRUE_WRAPPER(fork)();
	}

	pid_t uba_real_getpid()
	{
		return getpid();
	}

	int uba_real_open(const char* path, int flags, mode_t mode)
	{
		return TRUE_WRAPPER(open)(path, flags, mode);
	}

	int uba_real_shm_open(const char* name, int flags, mode_t mode)
	{
		return shm_open(name, flags, mode);
	}

	int uba_real_fcntl_setfd(int fd, int flags)
	{
		return TRUE_WRAPPER(fcntl)(fd, F_SETFD, flags);
	}

	void* uba_real_mmap_shared(int fd, size_t len, off_t off)
	{
		return mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, off);
	}

	int uba_real_prctl_pdeathsig()
	{
		#if PLATFORM_LINUX
		return prctl(PR_SET_PDEATHSIG, SIGHUP, 0, 0, 0);
		#else
		return 0;
		#endif
	}
}

UBA_EXPORT pid_t UBA_WRAPPER(fork)(void)
{
	UBA_INIT_DETOUR(fork);
	DEBUG_LOG_TRUE("fork", "");
	return Shared_fork();
}

#if PLATFORM_MAC
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif

UBA_EXPORT pid_t UBA_WRAPPER(vfork)(void)
{
	UBA_INIT_DETOUR(fork);
	DEBUG_LOG_DETOURED("vfork", "");
	return Shared_fork();
}

#if PLATFORM_LINUX
UBA_EXPORT long UBA_WRAPPER(syscall)(long number, ...)
{
	va_list args;
	va_start(args, number);
	void* a1 = va_arg(args, void*);
	void* a2 = va_arg(args, void*);
	void* a3 = va_arg(args, void*);
	void* a4 = va_arg(args, void*);
	void* a5 = va_arg(args, void*);
	void* a6 = va_arg(args, void*);
	va_end(args);

	UBA_INIT_DETOUR(syscall, number, a1, a2, a3, a4, a5, a6);

	switch (number)
	{
	case SYS_write:
	{
		DEBUG_LOG_TRUE("syscall.write", "fd=%ld", (long)(uintptr_t)a1);
		return TRUE_WRAPPER(syscall)(number, a1, a2, a3, a4, a5, a6);
	}

	case SYS_close:
	{
		int fd = (int)(long)(uintptr_t)a1;
		return Shared_close("syscall.close", fd, [fd]() { return TRUE_WRAPPER(close)(fd); }, ldpreload_snapshot);
	}

	case SYS_gettid:
	case SYS_capget:
	case SYS_futex:
		break;

#if !PLATFORM_LINUX || !PLATFORM_CPU_ARM_FAMILY
	case SYS_vfork:
		{ DEBUG_LOG_DETOURED("syscall.vfork", "");
		return Shared_fork(); }
	case SYS_fork:
		{ DEBUG_LOG_DETOURED("syscall.fork", "");
		return Shared_fork(); }
#endif

	case SYS_clone:
		{ DEBUG_LOG_DETOURED("syscall.clone", "");
		return Shared_fork(); }

	case 217: // SYS_getdents64
	{
		int fd = (int)(long)(uintptr_t)a1;
		void* buf = a2;
		unsigned int cnt = (unsigned int)(uintptr_t)a3;
		int capturedErr = 0;
		long r = Shared_getdents64("syscall.getdents64", fd, buf, cnt, &capturedErr);
		if (r < 0 && capturedErr == 0)
			return TRUE_WRAPPER(syscall)(number, a1, a2, a3, a4, a5, a6); // not a UBA dir fd
		if (r < 0)
		{
			errno = capturedErr;
			return -1;
		}
		return r;
	}

	case SYS_statx:
		return Shared_statx("syscall.statx", (int)(long)(uintptr_t)a1, (const char*)a2, (int)(long)(uintptr_t)a3, (unsigned int)(uintptr_t)a4, (struct statx*)a5);

#ifdef SYS_access
	case SYS_access:
		return Shared_access("syscall.access", (const char*)a1, (int)(long)(uintptr_t)a2);
#endif

	case SYS_faccessat:
	{
		int dirfd = (int)(long)(uintptr_t)a1;
		const char* pathname = (const char*)a2;
		int mode = (int)(long)(uintptr_t)a3;
		StringBuffer<> temp;
		if (const char* resolved = ResolvePath(dirfd, pathname, temp))
			return Shared_access("syscall.faccessat", resolved, mode);
		DEBUG_LOG_TRUE("syscall.faccessat", "%s", pathname);
		return TRUE_WRAPPER(syscall)(number, a1, a2, a3, a4, a5, a6);
	}

#ifdef SYS_faccessat2
	case SYS_faccessat2:
	{
		int dirfd = (int)(long)(uintptr_t)a1;
		const char* pathname = (const char*)a2;
		int mode = (int)(long)(uintptr_t)a3;
		StringBuffer<> temp;
		if (const char* resolved = ResolvePath(dirfd, pathname, temp))
			return Shared_access("syscall.faccessat2", resolved, mode);
		DEBUG_LOG_TRUE("syscall.faccessat2", "%s", pathname);
		return TRUE_WRAPPER(syscall)(number, a1, a2, a3, a4, a5, a6);
	}
#endif

	case SYS_mkdirat:
	{
		int dirfd = (int)(long)(uintptr_t)a1;
		const char* pathname = (const char*)a2;
		mode_t mode = (mode_t)(uintptr_t)a3;
		StringBuffer<> temp;
		if (const char* resolved = ResolvePath(dirfd, pathname, temp))
		{
			int err = 0;
			int rc = Shared_mkdir("syscall.mkdirat", resolved, mode, err, [](const char* p, mode_t m) { return TRUE_WRAPPER(mkdir)(p, m); });
			if (rc == -1 && err)
				errno = err;
			return rc;
		}
		return TRUE_WRAPPER(syscall)(number, a1, a2, a3, a4, a5, a6);
	}

	case SYS_fcntl:
	{
		int fd  = (int)(long)(uintptr_t)a1;
		int cmd = (int)(long)(uintptr_t)a2;
		long res = TRUE_WRAPPER(syscall)(number, a1, a2, a3, a4, a5, a6);
		if (res != -1 && (cmd == F_DUPFD || cmd == F_DUPFD_CLOEXEC))
			DuplicateFd(fd, (int)res);
		DEBUG_LOG_TRUE("syscall.fcntl", "fd=%d cmd=%d -> %ld", fd, cmd, res);
		return res;
	}

	case 425: // SYS_io_uring_setup
		errno = ENOSYS;
		return -1;

	case 435: // SYS_clone3
		UBA_NOT_IMPLEMENTED("syscall.clone3");
		break;

	case 436: // SYS_close_range
		UBA_NOT_IMPLEMENTED("syscall.close_range")
		break;

#if UBA_DEBUG_LOG_ENABLED
	default:
		DEBUG_LOG_TRUE("syscall", "%ld", number);
		break;
#endif
	}

	return TRUE_WRAPPER(syscall)(number, a1, a2, a3, a4, a5, a6);
}
#endif

// TODO: Allow multiple popen.. hacky!
FILE* g_activePopen; 
StringBuffer<64*1024>* g_activePopenResult;
u32 g_activePopenReadPos = 0;

UBA_EXPORT FILE* UBA_WRAPPER(popen)(const char* command, const char* type)
{
	UBA_INIT_DETOUR(popen, command, type);
	DEBUG_LOG_DETOURED("popen", "%s", command);

	UBA_ASSERT(!g_activePopen);
	const char* argv[] = { command, nullptr };
	g_activePopenResult = new StringBuffer<64*1024>();

	if (!ExecuteHostRun(*g_activePopenResult, argv, false))
		return nullptr;
	g_activePopenReadPos = 0;
	g_activePopen = (FILE*)1337;
	return g_activePopen;
	//return TRUE_WRAPPER(popen)(command, type);
}

UBA_EXPORT char* UBA_WRAPPER(fgets)(char* str, int count, FILE* stream)
{
	UBA_INIT_DETOUR(fgets, str, count, stream);
	DEBUG_LOG_TRUE("fgets", "(%p)", stream);
	if (stream == g_activePopen)
	{
		u32 toWrite;
		if (const char* endl = g_activePopenResult->First('\n', g_activePopenReadPos))
		{
			u32 lineLen = u32(endl - g_activePopenResult->data) - g_activePopenReadPos + 1;
			toWrite = Min(u32(count - 2), lineLen);
		}
		else
		{
			toWrite = Min(u32(count - 2), g_activePopenResult->count - g_activePopenReadPos);
		}
		memcpy(str, g_activePopenResult->data + g_activePopenReadPos, toWrite);
		str[toWrite] = 0;
		g_activePopenReadPos += toWrite;

		//DEBUG_LOG_DETOURED("fgets", "%s", str);
		return str;
	}

	auto res = TRUE_WRAPPER(fgets)(str, count, stream);
	//DEBUG_LOG_TRUE("fgets", "%s", str);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(pclose)(FILE* stream)
{
	UBA_INIT_DETOUR(pclose, stream);
	if (stream == g_activePopen)
	{
		DEBUG_LOG_DETOURED("pclose", "%p", stream);
		delete g_activePopenResult;
		g_activePopenResult = nullptr;
		g_activePopen = nullptr;
		return 0;
	}

	DEBUG_LOG_TRUE("pclose", "%p", stream);
	return TRUE_WRAPPER(pclose)(stream);
}

UBA_EXPORT int UBA_WRAPPER(kill)(pid_t pid, int sig)
{
	UBA_INIT_DETOUR(kill, pid, sig);
	int res = TRUE_WRAPPER(kill)(pid, sig);
	DEBUG_LOG_TRUE("kill", "%i %i -> %i", pid, sig, res);
	return res;
}

UBA_EXPORT void UBA_WRAPPER(exit)(int status)
{
	//UBA_INIT_DETOUR(exit, status);
	DEBUG_LOG_TRUE("exit", "(%i)", status);
	//Deinit();
	//CloseCom();
	TRUE_WRAPPER(exit)(status);
}

UBA_EXPORT void UBA_WRAPPER(_exit)(int status)
{
	DEBUG_LOG_TRUE("_exit", "(%i)", status);
	Deinit();
	CloseCom();
	TRUE_WRAPPER(_exit)(status);
}

UBA_EXPORT void UBA_WRAPPER(_Exit)(int status)
{
	DEBUG_LOG_TRUE("_Exit", "(%i)", status);
	Deinit();
	CloseCom();
	TRUE_WRAPPER(_Exit)(status);
}

UBA_EXPORT int UBA_WRAPPER(system)(const char* command)
{
	UBA_INIT_DETOUR(system, command);
	DEBUG_LOG_TRUE("system", "");
	return TRUE_WRAPPER(system)(command);
}

#if PLATFORM_LINUX

UBA_EXPORT int UBA_WRAPPER(openat64)(int dirfd, const char* pathname, int flags, ...)
{
	va_list args;
	va_start(args, flags);
	int mode = va_arg(args, int);
	va_end(args);
	UBA_INIT_DETOUR(openat64, dirfd, pathname, flags, mode);

	StringBuffer<> temp;
	if (const char* resolvedPath = ResolvePath(dirfd, pathname, temp))
		return Shared_open("openat64", resolvedPath, flags, mode, [](const char* realFile, int flags, int mode) { return TRUE_WRAPPER(open64)(realFile, flags, mode); });

	UBA_ASSERT(!g_runningRemote);

	int res = TRUE_WRAPPER(openat64)(dirfd, pathname, flags, mode);
	DEBUG_LOG_TRUE("openat64", "(NODETOUR) %s -> %i", pathname, res);
	if (res)
		TrackInput(ToView(pathname));
	return res;
}

UBA_EXPORT int UBA_WRAPPER(dup3)(int oldfd, int newfd, int flags)
{
	UBA_INIT_DETOUR(dup3, oldfd, newfd, flags);
	auto res = TRUE_WRAPPER(dup3)(oldfd, newfd, flags);
	if (res != -1)
		DuplicateFd(oldfd, newfd);
	return res;
}

UBA_EXPORT pid_t UBA_WRAPPER(clone)(int (*__fn) (void *__arg), void *__child_stack, int __flags, void *__arg, ...)
{
	DEBUG_LOG_TRUE("clone", "");
	UBA_ASSERT(false);
	return -1;//TRUE_WRAPPER(clone)();
}

UBA_EXPORT char* UBA_WRAPPER(get_current_dir_name)(void)
{
	UBA_INIT_DETOUR(get_current_dir_name);

	// GNU extension: returns a malloc'd string with the cwd. Caller frees. We return UBA's tracked virtual cwd (g_virtualWorkingDir minus the
	// trailing slash, except for "/"), matching getcwd() above. Calling the kernel getcwd is wrong for the same reason as getcwd: a remote's cwd has no relation to UBA's tracked cwd. AOSP libkmod's
	u32 len = g_virtualWorkingDir.count;
	if (len > 1 && g_virtualWorkingDir.data[len - 1] == '/')
		--len;
	char* buf = (char*)malloc(len + 1);
	memcpy(buf, g_virtualWorkingDir.data, len);
	buf[len] = 0;
	DEBUG_LOG_DETOURED("get_current_dir_name", "-> %s", buf);
	return buf;
}

#endif



#if PLATFORM_MAC
#define DETOURED_FUNCTION(func) \
	DYLD_INTERPOSE(UBA_WRAPPER(func), func);
DETOURED_FUNCTIONS
#undef DETOURED_FUNCTION
#endif



namespace uba
{
	int GetProcessExecutablePath(tchar* Path, u32 PathSize)
	{
#if PLATFORM_LINUX
		auto res = TRUE_WRAPPER(readlink)("/proc/self/exe", Path, PathSize);
		if (res != -1)
			Path[res] = 0;
		return res;
#elif PLATFORM_MAC
		if (_NSGetExecutablePath(Path, &PathSize) == 0)
			return strlen(Path);
		return -1;
#endif
	}

	void PreInit(const char* logFile, bool fromExec)
	{
		InitFileHandles();

		g_pid = getpid();
		g_isUsingLocalBinary = !g_runningRemote;

		SuppressDetourScope s;

		const char* tmpdir = getenv("TMPDIR");
		UBA_ASSERT(tmpdir);
		g_systemTemp.Append(tmpdir);

		#if PLATFORM_LINUX
			#define DETOURED_FUNCTION(func) \
			if (!(TRUE_WRAPPER(func) = (Symbol_##func*)dlsym(RTLD_NEXT, #func))) \
				;//printf("dlsym failed on %s: %s\n", #func, dlerror());
			DETOURED_FUNCTIONS
			#undef DETOURED_FUNCTION
		#endif

		// Install our SIGBUS/SIGSEGV/SIGILL/SIGFPE handler that writes
		// /tmp/uba_crash.<pid>.log + backtrace + /proc/self/maps. Done here
		// (after TRUE_WRAPPER population, before any user code runs) so even
		// processes that never call sigaction themselves get crash logs.
		// Defined in the anonymous namespace earlier in this file.
		InstallCrashHandlers();

		#if UBA_DEBUG_LOG_ENABLED
		if (g_logToScreen)
			g_debugFile = (FileHandle)open("/dev/tty", O_WRONLY);
		else if (logFile)
		{
			g_debugLogPath.Clear().Append(logFile);
			g_debugFile = (FileHandle)TRUE_WRAPPER(open)(logFile, (fromExec?O_APPEND:O_CREAT|O_TRUNC) | O_WRONLY | O_CLOEXEC, S_IRUSR | S_IWUSR);
		}
		#endif

		StringBuffer<> exePath;
		exePath.count = GetProcessExecutablePath(exePath.data, exePath.capacity);
		UBA_ASSERTF(exePath.count > 0, "exePath.count == 0");
		char* lastSlash = strrchr(exePath.data, '/');
		UBA_ASSERTF(lastSlash, "no slash found in %s", exePath.data);
		exePath.Resize(lastSlash - exePath.data);
		FixPath(g_exeDir, exePath.data);
		g_exeDir.EnsureEndsWithSlash();

#if UBA_SUPPORTS_GO
		if (IsGoBinary("/proc/self/exe"))
		{
			DEBUG_LOG(TC("Detected Go binary — patching internal/runtime/syscall.Syscall6"));
			PatchGoSyscalls();
			PatchGoExit();
		}
#endif
	}

#if UBA_SUPPORTS_GO

	// Handle absolute paths, and relative paths anchored at AT_FDCWD.
	// For AT_FDCWD + relative, Shared_* prepends g_virtualWorkingDir via FixPath,
	// giving Go a view of CWD that matches UBA's virtualisation.  Go's physical
	// CWD often differs (agent mode spawns in a session dir), but Go must resolve
	// "../foo"-style args against the virtual workdir for file lookups to hit.
	// Real dirfds are not translated — if Go has a fd-backed dir open, we can't
	// know its virtual path, so fall through to the raw syscall.
	static inline bool GoHandlesPath(int dirfd, const char* path)
	{
		if (!path || !*path)
			return false;
		if (path[0] == '/')
			return true;
		return dirfd == AT_FDCWD;
	}

	bool GoHandleOpenat(int dirfd, const char* path, int flags, int mode, long* result, int* errOut)
	{
		if (!GoHandlesPath(dirfd, path))
			return false;
		int capturedErr = 0;
		*result = Shared_open("openat(go)", path, flags, mode,
			[&capturedErr](const char* realFile, int flg, int mod) -> int {
				RawSyscallResult r = RawSyscallDirect(SYS_openat, AT_FDCWD, (long)realFile, flg, mod);
				if (r.r1 < 0 && r.r1 >= -4095) { capturedErr = (int)(-r.r1); return -1; }
				return (int)r.r1;
			});
		*errOut = (*result < 0) ? capturedErr : 0;
		return true;
	}

	bool GoHandleNewfstatat(int dirfd, const char* path, struct stat* buf, int flags, long* result, int* errOut)
	{
		if (!GoHandlesPath(dirfd, path))
			return false;
		// Use a raw syscall in the lambda to avoid glibc writing to errno TLS.
		// On goroutine OS threads the FS segment points at Go's M struct, not a glibc TCB,
		// so __errno_location() returns a wrong address — writing errno would corrupt the runtime.
		// We capture the kernel error code from the syscall return value instead.
		int capturedErr = 0;
		*result = Shared_stat("newfstatat(go)", path, buf,
			[&capturedErr](const char* realPath, struct stat* outBuf) -> int {
				RawSyscallResult r = RawSyscallDirect(SYS_newfstatat, AT_FDCWD, (long)realPath, (long)outBuf, 0);
				if (r.r1 < 0 && r.r1 >= -4095) { capturedErr = (int)(-r.r1); return -1; }
				return (int)r.r1;
			});
		*errOut = (*result < 0) ? capturedErr : 0;
		return true;
	}

	bool GoHandleStatx(int dirfd, const char* path, int flags, unsigned int mask, struct statx* statxbuf, long* result, int* errOut)
	{
		if (!GoHandlesPath(dirfd, path))
			return false;
		// Shared_statx currently requires dirfd == AT_FDCWD; pass AT_FDCWD so that
		// Shared_statx's FixPath resolves relative paths against g_virtualWorkingDir.
		*result = Shared_statx("statx(go)", AT_FDCWD, path, flags, mask, statxbuf);
		// Shared_statx internally uses raw syscalls already; read errno only if glibc TLS valid.
		*errOut = (*result < 0) ? errno : 0;
		return true;
	}

	bool GoHandleUnlinkat(int dirfd, const char* path, int flags, long* result, int* errOut)
	{
		if (flags & AT_REMOVEDIR)
			return false; // directory removal — not a tracked file operation
		if (!GoHandlesPath(dirfd, path))
			return false;
		*result = Shared_DeleteFile("unlinkat(go)", path);
		*errOut = (*result < 0) ? errno : 0;
		return true;
	}

	bool GoHandleClose(int fd, long* result, int* errOut)
	{
		// Only intercept fds that UBA tracks.  Go opens many fds itself (sockets,
		// pipes, os.Stdin/out/err) that were never registered with Shared_open;
		// those must pass through to the kernel unchanged so we don't disturb
		// Go's runtime.  If the fd isn't in g_fileHandles, leave it to the kernel.
		{
			SCOPED_READ_LOCK(g_fileHandlesLock, lock);
			if (g_fileHandles.find(fd) == g_fileHandles.end())
				return false;
		}
		*result = Shared_close("close(go)", fd, [fd]() {
			RawSyscallResult r = RawSyscallDirect(SYS_close, fd, 0, 0);
			if (r.r1 < 0 && r.r1 >= -4095) { errno = (int)(-r.r1); return -1; }
			return (int)r.r1;
		}, ldpreload_snapshot);
		*errOut = (*result < 0) ? errno : 0;
		return true;
	}

	bool GoHandleGetdents64(int fd, void* buf, unsigned int count, long* result, int* errOut)
	{
		// Only intercept fds UBA knows about AND that hold a DirInfo (i.e. came from
		// Shared_open's $d placeholder branch).  Regular file fds and untracked fds
		// pass through to the kernel's getdents64 — which returns ENOTDIR for files.
		int capturedErr = 0;
		long r = ::Shared_getdents64("getdents64(go)", fd, buf, count, &capturedErr);
		if (r < 0 && capturedErr == 0)
			return false; // fd not a UBA-tracked dir; caller falls through
		if (r < 0)
		{
			*result = -1;
			*errOut = capturedErr;
		}
		else
		{
			*result = r;
			*errOut = 0;
		}
		return true;
	}
#endif // PLATFORM_LINUX

	void LogHeader()
	{
		#if UBA_DEBUG_LOG_ENABLED
		static StringBuffer<128 * 1024> buf;
		buf.Clear();
		#if PLATFORM_LINUX
		int fd = TRUE_WRAPPER(open)("/proc/self/cmdline", O_RDONLY);
		if (fd != -1)
		{
			auto bufSize = read(fd, buf.data, buf.capacity);
			if (bufSize != -1)
			{
				char* it = buf.data;
				while (*it)
				{
					it += strlen(it);
					*it = ' ';
					++it;
				}
				buf.Resize(it - buf.data - 1);
			}
			TRUE_WRAPPER(close)(fd);
		}
		#else
		char** argv = *_NSGetArgv();
		for (int i=0, e=*_NSGetArgc(); i<e; ++i)
		{
			if (i != 0)
				buf.Append(' ');
			buf.Append(argv[i]);
		}
		#endif
		LogHeader(buf);
		#endif
	}

	void Init()
	{
		UBA_ASSERTF(!g_isInitialized, "Already initialized");
		g_isInitialized = true;

		bool trackInputs = false;
		FileMappingHandle directoryTableHandle;
		DirTableSize directoryTableSize;
		u32 directoryTableCount;
		FileMappingHandle mappedFileTableHandle;
		u32 mappedFileTableSize;
		u32 mappedFileTableCount;
		FileMappingHandle overlayTableHandle;

		{
			RPC_MESSAGE(Init, init);
			BinaryReader reader = writer.Flush();

			g_processId = reader.ReadU32();
			g_isChild = reader.ReadBool();
			trackInputs = reader.ReadBool();

			reader.ReadString(g_virtualApplication);
			reader.ReadString(g_virtualWorkingDir);

			g_sharedMemoryAllocator = SharedMemoryAllocatorHandle::FromU64(reader.ReadU64());
			reader.ReadU64(); // permanent files memory handle
			directoryTableHandle = FileMappingHandle::FromU64(reader.ReadU64());
			directoryTableSize = FromU64(reader.ReadU64());
			directoryTableCount = reader.ReadU32();
			mappedFileTableHandle = FileMappingHandle::FromU64(reader.ReadU64());
			mappedFileTableSize = reader.ReadU32();
			mappedFileTableCount = reader.ReadU32();
			overlayTableHandle = FileMappingHandle::FromU64(reader.ReadU64());

			if (u16 vfsSize = reader.ReadU16())
			{
				BinaryReader vfsReader(reader.GetPositionData(), 0, vfsSize);
				PopulateVfs(vfsReader);
			}

			DEBUG_LOG_PIPE(L"Init", L"");
		}

		VirtualizePath(g_virtualApplication);
		VirtualizePath(g_virtualWorkingDir);
		VirtualizePath(g_exeDir);

		UBA_ASSERTF(g_virtualApplicationDir.capacity > 0, "g_virtualApplicationDir.capacity > 0");

		const char* lastSlash = strrchr(g_virtualApplication.data, '/');
		UBA_ASSERTF(lastSlash, "Need fullpath for application (%s)", g_virtualApplication.data);
		g_virtualApplicationDir.Append(g_virtualApplication.data, lastSlash - g_virtualApplication.data + 1);

		if (g_virtualWorkingDir[g_virtualWorkingDir.count-1] == PathSeparator)
			g_virtualWorkingDir.Resize(g_virtualWorkingDir.count-1);
		setenv("PWD", g_virtualWorkingDir.data, 1);
		g_virtualWorkingDir.EnsureEndsWithSlash();

		if (g_runningRemote && g_virtualApplicationDir.StartsWith(g_exeDir)) // Check if we are using local binary (which means dlopen should also stay local)
			g_isUsingLocalBinary = true;


		LogHeader();

		TimerScope ts1(g_stats.fileTable);
		u8* mappedFileTableMem = FileMapping_MapFromHost(mappedFileTableHandle, FileMappingTableMaxSize,0, false, "FileTable");
		g_mappedFileTable.Init(mappedFileTableMem, mappedFileTableCount, mappedFileTableSize);
		ts1.Leave();

		TimerScope ts2(g_stats.dirTable);
		u8* dirTableMem = FileMapping_MapFromHost(directoryTableHandle, DirTableMaxSize,0, false, "DirTable");
		u8* overlayTableMem = FileMapping_MapFromHost(overlayTableHandle, OverlayTableMaxSize,0, false, "OverlayTable");
		g_directoryTable.Init(dirTableMem, directoryTableCount, directoryTableSize.main);
		g_directoryTable.InitOverlay(overlayTableMem , directoryTableSize.overlay);
		ts2.Leave();

		if (trackInputs)
			InitTrackInput();

		TrackInput(g_virtualApplication);

		if (g_isChild)
			Rpc_GetWrittenFiles();

		//pthread_atfork([]()
		//{
		//	DEBUG_LOG("FORKING!!");
		//},[](){},[](){});


		LogVfsInfo();

		g_isDetouring = true;
		DEBUG_LOG("Detouring enabled");

		// Adopt UBA_INHERIT_HANDLES if our parent execve'd into us with
		// open-for-write fds it wanted us to finalize on close. See
		// Shared_AdoptInheritedHandles for the full rationale (bash-redirect
		// fd-1-survives-execve pattern).
		if (u32 n = Shared_AdoptInheritedHandles([](const char* k) { return getenv(k); }))
			DEBUG_LOG(TC("Adopted %u inherited write handle(s) from UBA_INHERIT_HANDLES"), n);

		#if 0
		char** envs = environ;
		while (char* env = *envs++)
		{
			DEBUG_LOG("  ENV %s", env);
		}
		#endif

	}

	void Deinit()
	{
		if (!g_isInitialized)
			return;
		
		g_isInitialized = false;
		g_isDetouring = false;

		if (!g_isCancelled)
		{
			// Flush every stdio stream before we fstat/close the underlying fds.
			// Programs that freopen stdout/stderr onto real output files (e.g.
			// wayland_scanner) never call fclose — they return from main() and
			// rely on libc's atexit handler to flush. If we measure and close
			// the fd before that happens, the trailing stdio buffer (up to
			// BUFSIZ bytes) is invisible to fstat and lost on close, truncating
			// the output to the last fully-flushed page.
			fflush(nullptr);

			SCOPED_WRITE_LOCK(g_fileHandlesLock, lock);
			for (auto& kv : g_fileHandles)
			{
				int fd = kv.first;
				DetouredHandle& h = kv.second;
				FileObject* fo = h.fileObject;
				if (fo->closeId)
				{
					FileInfo& fi = *fo->fileInfo;
					SharedMemoryHandle memoryHandle;
					struct stat attr;
					int res = TRUE_WRAPPER(fstat)(fd, &attr);
					UBA_ASSERTF(res == 0, "fstat failed for file %s", fi.name);(void)res;
					u64 fileSize = attr.st_size;
					u64 fileLastWriteTime = FromTimeSpec(attr.st_mtimespec);
					u32 fileAttributes = attr.st_mode;
					const tchar* path = fi.name;
					Rpc_UpdateCloseHandle(path, fo->closeId, fo->deleteOnClose, fo->newName.c_str(), memoryHandle, fileSize, fileLastWriteTime, fileAttributes, true);
				}
				TRUE_WRAPPER(close)(fd);
			}
		}

		SendInput();

		g_stats.detoursMemory = g_memoryBlock.writtenSize;

		RPC_MESSAGE(Exit, log);
		writer.WriteU32(0); // Exit code
		writer.WriteString(""); // Log name
		g_stats.Write(writer);
		g_kernelStats.Write(writer);

		// This can't wait for response since the session process might move on and reuse shared memory with someone else
		// Note, if we start using memory mapped files we need to change this to true for child processes since Exit message is writing files to disk..
		// .. and if we don't wait to exit this process until those files are written we might end up in a race condition with the parent using those files
		writer.Flush(false);

		#if UBA_DEBUG_LOG_ENABLED
		if (isLogging())
		{
			DEBUG_LOG("Finished");
			int debugFile = (int)g_debugFile;
			g_debugFile = InvalidFileHandle;
			TRUE_WRAPPER(close)(debugFile);
		}
		#endif
	}

	#if UBA_DEBUG_LOG_ENABLED
	void WriteDebug(const void* data, u32 dataLen)
	{
		int t = errno;

		#if UBA_DETOUR_DEBUG && PLATFORM_LINUX
		TRUE_WRAPPER(write)(g_debugFile, data, dataLen);
		#else
		write(g_debugFile, data, dataLen);
		#endif
		//fsync(g_debugFile);
		errno = t;
	}
	void FlushDebugLog()
	{
		if (isLogging())
			fsync(g_debugFile);
	}
	#endif

	ANALYSIS_NORETURN void UbaAssert(const tchar* text, const char* file, u32 line, const char* expr, bool allowTerminate, u32 terminateCode, void* context, u32 skipCallstackCount)
	{
		SuppressDetourScope s;
		static CriticalSection cs;
		ScopedCriticalSection scs(cs);

		#if UBA_DEBUG_LOG_ENABLED
		FlushDebugLog();
		#endif

		static auto& sb =  *new StringBuffer<8*1024>;
		WriteAssertInfo(sb.Clear(), text, file, line, expr, context);

		if (g_isInitialized)
		{
			Rpc_ResolveCallstack(sb, 3 + skipCallstackCount, context);
			Rpc_WriteLog(sb.data, sb.count, true, true);

			if (!allowTerminate)
				return;

			g_stats.detoursMemory = g_memoryBlock.writtenSize;

			if (TakeLockForRpc())
			{
				RPC_MESSAGE_NO_LOCK(Exit, log);
				writer.WriteU32(terminateCode); // Exit code
				writer.WriteString(""); // Log name
				g_stats.Write(writer);
				g_kernelStats.Write(writer);
				writer.Flush(false);
				g_communicationLock.Leave();
			}
		}
		else
		{
			#if UBA_DEBUG_LOG_ENABLED
			g_debugFile = (FileHandle)open("/dev/tty", O_WRONLY);
			sb.Append('\n');
			WriteDebug(sb.data, sb.count);
			#endif
		}

		CloseCom();
		TRUE_WRAPPER(_exit)(int(terminateCode));
	}

	LastErrorToText::LastErrorToText(u32 lastError)
	{
		Append(strerror(int(lastError)));
	}
}

extern "C"
{
	UBA_EXPORT bool UbaRequestNextProcess2(u32 prevExitCode, char* outArguments, u32 outArgumentsCapacity, u32 timeOutMs, bool* outShouldExit)
	{
		#if UBA_DEBUG_LOG_ENABLED
		FlushDebugLog();
		#endif

		*outArguments = 0;
		bool newProcess;
		DirTableSize directoryTableSize;
		{
			RPC_MESSAGE(GetNextProcess, log);
			writer.WriteU32(prevExitCode);
			writer.WriteU32(timeOutMs);
			g_stats.Write(writer);
			g_kernelStats.Write(writer);

			BinaryReader reader = writer.Flush();
			newProcess = reader.ReadBool();
			*outShouldExit = reader.ReadBool();
			if (newProcess)
			{
				reader.ReadString(outArguments, outArgumentsCapacity);
				reader.SkipString(); // workingDir
				reader.SkipString(); // description
				reader.ReadString(g_logName.Clear());
				directoryTableSize = FromU64(reader.ReadU64());
			}
		}

		g_kernelStats = {};
		g_stats = {};

		if (newProcess)
		{
			#if UBA_DEBUG_LOG_ENABLED
			SuppressDetourScope scope;
			int debugFile = g_debugFile;
			g_debugFile = InvalidFileHandle;
			close(debugFile);
			debugFile = TRUE_WRAPPER(open)(g_logName.data, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, S_IRUSR | S_IWUSR);
			g_debugFile = (FileHandle)debugFile;
			LogHeader(ToView(outArguments));
			#endif

			const u8* overlayMemory = g_directoryTable.m_overlayMemory;
			g_directoryTable.DeinitOverlay();
			g_directoryTable.m_overlayMemory = overlayMemory;

			if (u32 overlaySize = directoryTableSize.overlay)
			{
				directoryTableSize.overlay = 0; // Want to just parse normal directory first
				g_directoryTable.ParseDirectoryTableNoLock(directoryTableSize);
				g_directoryTable.InitOverlay(overlayMemory, overlaySize);
			}
		}

		Rpc_UpdateTables();
		return newProcess;
	}

	UBA_EXPORT bool UbaRequestNextProcess(u32 prevExitCode, char* outArguments, u32 outArgumentsCapacity)
	{
		bool shouldExit;
		return UbaRequestNextProcess2(prevExitCode, outArguments, outArgumentsCapacity, 0, &shouldExit);
	}
}
