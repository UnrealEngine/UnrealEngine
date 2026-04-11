// Copyright Epic Games, Inc. All Rights Reserved.

#define UBA_IS_DETOURED_INCLUDE 1

#include "UbaDetoursFileMappingTable.h"
#include "UbaBinaryReaderWriter.h"
#include "UbaDefinitions.h"
#include "UbaDirectoryTable.h"
#include "UbaEvent.h"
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

// undefs for mimalloc
#undef realpath
#undef malloc

#if PLATFORM_LINUX
#include <sys/prctl.h>
//long clone3(struct clone_args *cl_args, size_t size);
#else
#include <crt_externs.h>
extern char** environ;
#endif

#define UBA_DETOUR_DEBUG 0//UBA_DEBUG

namespace uba
{
	#include "UbaFileMapping.inl"

	constexpr bool g_logToScreen = false;

	bool g_isDetouring;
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
	DETOURED_FUNCTION(unlink) \
	DETOURED_FUNCTION(unlinkat) \
	DETOURED_FUNCTION(symlink) \
	DETOURED_FUNCTION(access) \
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
	DETOURED_FUNCTION(exit) \
	DETOURED_FUNCTION(_exit) \
	DETOURED_FUNCTION(_Exit) \
	DETOURED_FUNCTION_DEBUG \
	DETOURED_FUNCTION_LINUX \
	DETOURED_FUNCTION_MACOS \

	//DETOURED_FUNCTION(clone)
	//DETOURED_FUNCTION(clone3)
	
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
	DETOURED_FUNCTION(get_current_dir_name) \
	DETOURED_FUNCTION(fopen64) \
	DETOURED_FUNCTION(secure_getenv) \
	DETOURED_FUNCTION(fcntl) \
	DETOURED_FUNCTION(__xstat) \
	DETOURED_FUNCTION(__xstat64) \
	DETOURED_FUNCTION(__lxstat) \
	DETOURED_FUNCTION(__fxstat) \
	DETOURED_FUNCTION(__fxstat64) \
	DETOURED_FUNCTION(__fxstatat) \
	DETOURED_FUNCTION(__fxstatat64) \
	DETOURED_FUNCTION(open64) \
	DETOURED_FUNCTION(readdir64) \
	DETOURED_FUNCTION(fstatat64) \
	DETOURED_FUNCTION(fpathconf) \
	DETOURED_FUNCTION(pathconf) \
	DETOURED_FUNCTION(syscall) \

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
	#define UBA_WRAPPER(func) func
	#define TRUE_WRAPPER(func) True_##func

	#define DETOURED_FUNCTION(func) \
		using Symbol_##func = decltype(func); \
		Symbol_##func* True_##func; 
	DETOURED_FUNCTIONS
	#undef DETOURED_FUNCTION
#endif

#include "UbaBinaryParser.h"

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

	const char* StrError(int res, int error)
	{
		if (res != -1)
			return "Success";
		return strerror(error);
	}

	u8 GetFileAccessFlags(int flags)
	{
		u8 access = 0;
		if (flags & O_RDWR)
			access |= AccessFlag_Read | AccessFlag_Write;
		else if (flags & O_RDONLY)
			access |= AccessFlag_Read;
		else if (flags & O_WRONLY)
			access |= AccessFlag_Write;
		return access;
	}

	struct FileObject
	{
		FileInfo* fileInfo = nullptr;
		u32 refCount = 1;
		u32 closeId = 0;
		u32 desiredAccess = 0;
		bool deleteOnClose = false;
		bool ownsFileInfo = false;
		TString newName;
	};

	// TODO: Change this to same style as windows implementation
	struct DetouredHandle
	{
		FileObject* fileObject = nullptr;
	};

	using FileHandles = UnorderedMap<int, DetouredHandle>;
	VARIABLE_MEM(FileHandles, g_fileHandles);
	VARIABLE_MEM(ReaderWriterLock, g_fileHandlesLock);


	StringKey ToFilenameKey(const StringBufferBase& b)
	{
		return CaseInsensitiveFs ? ToStringKeyLower(b) : ToStringKey(b);
	}

	bool CouldBeCompressedFile(const StringView& fileName) { return false; }
	bool CanDetour(StringView file)
	{
		if (t_disallowDetour)
			return false;
		return g_rules->CanDetour(file, g_runningRemote);
	}

}

bool CanDetour2(const StringView& file)
{
	return g_isDetouring && !t_disallowDetour
		&& !file.StartsWith("/dev/")
		&& !file.StartsWith("/etc/")
	#if PLATFORM_LINUX
		&& !file.StartsWith("/sys/") // Don't know if this is needed for macos.. but is needed for linux
	#endif
		&& !file.StartsWith(g_systemTemp.data)
		;
}

// Shared functions

template<typename TrueOpen>
int Shared_open(const char* funcName, const char* file, int flags, int mode, const TrueOpen& trueOpen)
{
	StringBuffer<> fileName;
	FixPath(fileName, file);
	DevirtualizePath(fileName);

	u32 desiredAccess = GetFileAccessFlags(flags);
	bool isWrite = desiredAccess & AccessFlag_Write;

	#if UBA_DEBUG_LOG_ENABLED
	const char* isWriteStr = isWrite ? " WRITE" : ""; (void)isWriteStr;
	#endif

	if (!CanDetour2(fileName) || fileName.Equals("/"))
	{
		TimerScope ts(g_kernelStats.getFileInfo);
		int res = trueOpen(file, flags, mode);
		ts.Leave();

		DEBUG_LOG_TRUE(funcName, "NODETOUR%s (%s) -> %i", isWriteStr, file, res);
		if (res != -1)
			TrackInput(fileName);
		return res;
	}

	#if PLATFORM_LINUX
	if (fileName.StartsWith("/proc/"))
	{
		if (fileName.StartsWith("/proc/self/cmdline"))
			DEBUG_LOG("TODO!!! /proc/self/cmdline");
		int res = trueOpen(file, flags, mode);
		DEBUG_LOG_TRUE(funcName, "NODETOUR (%s) -> %i", file, res);
		return res;
	}
	#endif


	StringKey fileNameKey = ToFilenameKey(fileName);

	bool keepInMemory = false;

	u64 size = InvalidValue;
	u32 closeId = 0;
	DirTableOffset dirTableOffset;

	if (g_allowDirectoryCache)
	{
		if (!isWrite) // We need to skip SystemTemp.. lots of stuff going on there.
		{
			bool allowEarlyOut = true;
			if (!Rpc_GetEntryOffset(dirTableOffset, fileNameKey, fileName, false))
			{
				// This could be a written file not reported to server yet
				{
					SCOPED_READ_LOCK(g_mappedFileTable.m_lookupLock, lock);
					auto findIt = g_mappedFileTable.m_lookup.find(fileNameKey);
					if (findIt != g_mappedFileTable.m_lookup.end())
						allowEarlyOut = findIt->second.deleted;
				}
				if (allowEarlyOut)
				{
					//SetLastError(ERROR_FILE_NOT_FOUND); // Don't think this is needed
					errno = ENOENT;
					DEBUG_LOG_DETOURED(funcName, "NOTFOUND_USINGTABLE (%s) (%s) -> -1", fileName.data, KeyToString(fileNameKey).data);
					return -1;
				}
			}
			else
			{
				// File could have been deleted.
				DirectoryTable::EntryInformation entryInfo;
				g_directoryTable.GetEntryInformation(entryInfo, dirTableOffset);
				if (entryInfo.attributes == 0)
				{
					DEBUG_LOG_DETOURED(funcName, "DELETED (%s) (%s) -> -1", fileName.data, KeyToString(fileNameKey).data);
					errno = ENOENT;
					return -1;
				}
			}
		}
	}

	const char* realFileName = fileName.data;

	SCOPED_WRITE_LOCK(g_mappedFileTable.m_lookupLock, fileTableLock);
	auto insres = g_mappedFileTable.m_lookup.try_emplace(fileNameKey);
	FileInfo& info = insres.first->second;
	FileInfo* fileInfo = &info;
	u32 lastDesiredAccess = info.lastDesiredAccess;
	if (insres.second)
	{
		info.originalName = g_memoryBlock.Strdup(fileName).data;
		info.name = info.originalName;
		if (!keepInMemory)
		{
			char newFileName[512];
			Rpc_CreateFileW(fileName, fileNameKey, u8(desiredAccess), newFileName, sizeof_array(newFileName), size, closeId, false);
			info.name = g_memoryBlock.Strdup(newFileName);
			realFileName = info.name;
		}

		info.size = size;
		info.fileNameKey = fileNameKey;
		info.lastDesiredAccess = desiredAccess;
	}
	else
	{
		if (!info.originalName)
			info.originalName = g_memoryBlock.Strdup(fileName).data;
		if (isWrite)
		{
			//UBA_ASSERT(!info.isFileMap);
			bool isTruncating = (flags & O_TRUNC) != 0;
			bool shouldReport = !(info.lastDesiredAccess & AccessFlag_Write) || info.deleted || isTruncating;
			shouldReport = shouldReport && !keepInMemory;
			if (shouldReport)
			{
				info.deleted = false;
				char newFileName[1024];
				Rpc_CreateFileW(fileName, fileNameKey, u8(desiredAccess), newFileName, sizeof_array(newFileName), size, closeId, false);
				info.name = g_memoryBlock.Strdup(newFileName);
				realFileName = info.name;
			}
			if (desiredAccess == 0 || info.lastDesiredAccess == 0)
				realFileName = info.name;
			info.lastDesiredAccess |= desiredAccess;
		}
		else if (info.deleted)
		{
			realFileName = "";
		}
		else
		{
			size = info.size;
			realFileName = info.name;
		}
	}
	fileTableLock.Leave();

	if (realFileName[0] == '$')
	{
		if (realFileName[1] == 'd') // This is a directory and we will need to fake it locally.. 
		{
			int fd = TRUE_WRAPPER(open)("/dev/null", O_RDONLY);
			SCOPED_WRITE_LOCK(g_fileHandlesLock, lock);
			auto insres2 = g_fileHandles.insert({ fd, DetouredHandle() });
			UBA_ASSERTF(insres2.second, "File handle for directory already added");
			DetouredHandle& h = insres2.first->second;
			auto fo = new FileObject();
			fo->closeId = closeId;
			fo->fileInfo = fileInfo;
			fo->desiredAccess = desiredAccess;
			h.fileObject = fo;
			return fd;
		}

		DEBUG_LOG_DETOURED(funcName, "FAILED %s (%s)", fileName.data, realFileName);
		UBA_ASSERTF(false, "unsupported filename %s", realFileName);
		return -1;
	}

	if (IsMemoryHandle(realFileName))
	{
		DEBUG_LOG_DETOURED(funcName, "FAILED %s (%s)", fileName.data, realFileName);
		UBA_ASSERTF(false, "^ filenames not implemented");
		return -1;
	}

	if (keepInMemory)// || info.memoryFile)
	{
		DEBUG_LOG_DETOURED(funcName, "FAILED %s (%s)", fileName.data, realFileName);
		UBA_ASSERTF(false, "keepInMemory not implemented");
		return -1;
	}

	const char* tempFileName = realFileName;
	if (tempFileName[0] == '#')
		tempFileName = fileName.data;
	else
		tempFileName = info.name;

	TimerScope ts(g_kernelStats.getFileInfo);
	int fd = trueOpen(tempFileName, flags, mode);
	ts.Leave();

	DEBUG_LOG_TRUE(funcName, "%s%s (%s) %i %i -> %i (%s)", file, isWriteStr, tempFileName, flags, mode, fd, StrError(fd, errno));
	if (fd == -1)
		return fd;

	TrackInput(fileName);

	SCOPED_WRITE_LOCK(g_fileHandlesLock, lock);
	auto insres2 = g_fileHandles.insert({ fd, DetouredHandle() });
	UBA_ASSERTF(insres2.second, "File handle already added");
	DetouredHandle& h = insres2.first->second;
	auto fo = new FileObject();
	fo->closeId = closeId;
	fo->fileInfo = fileInfo;
	fo->desiredAccess = desiredAccess;
	h.fileObject = fo;
	return fd;
}

template<typename TrueOpen>
FILE* Shared_fopen(const char* funcName, const char* path, const char* mode, const char* trueOpenName, const TrueOpen& trueOpen)
{
	bool r = strchr(mode, 'r');
	bool w = strchr(mode, 'w');
	bool a = strchr(mode, 'a');
	bool p = strchr(mode, '+');
	//bool b = strchr(mode, 'b');
	//bool t = strchr(mode, 't');
	if (a)
	{
		//if (StartsWith(path, g_systemTemp.data))
		{
			FILE* res = TRUE_WRAPPER(fopen)(path, mode);
			DEBUG_LOG_TRUE(funcName, "(%s  %s) -> %p", path, mode, res);
			if (res)
				TrackInput(ToView(path));
			return res;
		}
		//UBA_ASSERTF(false, "%s with append (%s) not implemented (%s)", funcName, mode, path);
	}

	int flags = 0;
	if (r)
	{
		UBA_ASSERTF(!p, "%s with + not implemented (%s)", funcName, mode);
		flags = O_RDONLY | O_NONBLOCK;
	}
	else if (w)
	{
		flags = O_CREAT | O_TRUNC;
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

	DEBUG_LOG_TRUE(funcName, "%i (%s  %s) -> %p", fd, path, mode, res);
	return res;
}

template<typename TrueClose>
void Shared_close(int fd, const TrueClose& trueClose)
{
	if (!g_isDetouring)
	{
		TimerScope ts(g_kernelStats.closeFile);
		trueClose();
		return;
	}

	SCOPED_WRITE_LOCK(g_fileHandlesLock, lock);
	auto findIt = g_fileHandles.find(fd);
	if (findIt == g_fileHandles.end())
	{
		TimerScope ts(g_kernelStats.closeFile);
		trueClose();
		return;
	}

	DetouredHandle& h = findIt->second;
	FileObject* fo = h.fileObject;
	UBA_ASSERTF(fo->refCount >= 1, "FileObject needs to have ref count when closed");
	g_fileHandles.erase(findIt);
	lock.Leave();

	auto closeGuard = MakeGuard([&]()
	{
		TimerScope ts(g_kernelStats.closeFile);
		trueClose();
	});

	if (--fo->refCount)
		return;

	SharedMemoryHandle memoryHandle;
	u64 memoryWritten = 0;
	FileInfo& fi = *fo->fileInfo;
	const tchar* path = fi.name;

	if (fo->closeId)
	{
		fi.created = true; // TODO: Should be set earlier
		// Dup the fd before closing so we can measure the true file size AFTER fclose
		// flushes any stdio buffers. Measuring via lseek before fclose misses any bytes
		// still sitting in the stdio buffer (e.g. when 'as' uses fdopen on top of open64).
		int dupFd = TRUE_WRAPPER(dup)(fd);
		closeGuard.Execute();
		if (dupFd != -1)
		{
			fi.size = TRUE_WRAPPER(lseek)(dupFd, 0, SEEK_END);
			TRUE_WRAPPER(close)(dupFd);
		}
		//for (auto& kv : g_fileHandles)
		//	UBA_ASSERT(&fi != kv.second.fileObject->fileInfo);
		if (fi.size == (off_t)-1)
		{
			// Non-seekable fd (pipe etc.) — should not happen for tracked output files
			UBA_ASSERT(false);
			delete fo;
			return;
		}
		Rpc_UpdateCloseHandle(path, fo->closeId, fo->deleteOnClose, fo->newName.c_str(), memoryHandle, memoryWritten, true);
	}
	delete fo;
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

	if (!fileAttr.useCache)
	{
		lock.Leave();
		TimerScope ts(g_kernelStats.getFileInfo);
		int res = trueFstat(fd, attr);
		ts.Leave();
		DEBUG_LOG_TRUE(funcName, "(%i) NOCACHE (%s size: %llu) -> %i (%s)", fd, fi.originalName, fileAttr.data.st_size, res, StrError(res, errno));
		return res;
	}


	int res = fileAttr.lastError == 0 ? 0 : -1;

	DEBUG_LOG_DETOURED(funcName, "(%i) (%s size: %llu id: %llu dev: %u)-> %i (%s)", fd, fi.originalName, fileAttr.data.st_size, fileAttr.data.st_ino, fileAttr.data.st_dev, res, StrError(res, fileAttr.lastError));

	errno = fileAttr.lastError;
	if (res == 0)
		memcpy(attr, &fileAttr.data, sizeof(struct stat));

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
int Shared_stat(const char* funcName, const char* file, struct stat* attr, const True_stat& trueStat)
{
	StringBuffer<> fixedFile;
	if (!FixPath(fixedFile, file) || fixedFile.Equals("/") || !CanDetour2(fixedFile))
	{
		TimerScope ts(g_kernelStats.getFileInfo);
		int res = trueStat(file, attr);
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
	const char* realName = Shared_GetFileAttributes(fileAttr, fixedFile);

	if (!fileAttr.useCache)
	{
		TimerScope ts(g_kernelStats.getFileInfo);
		int res = trueStat(realName, attr);
		DEBUG_LOG_TRUE(funcName, "%s (%s) -> %i", file, realName, res);
		return res;
	}

	int res = fileAttr.lastError == 0 ? 0 : -1;

	DEBUG_LOG_DETOURED(funcName, "%s (%s size: %llu id: %llu dev: %u)-> %i (%s)", file, realName, fileAttr.data.st_size, fileAttr.data.st_ino, fileAttr.data.st_dev, res, StrError(res, fileAttr.lastError));

	if (res == 0) // If success and original path had ".." in path, we need to verify that the path that leads to the ".." actually exists.
	{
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

//template<typename True_stat>
int Shared_access(const char* funcName, const char* pathname, int mode)
{
	StringView original(ToView(pathname));

	StringBuffer<> fixedPath;
	if (!FixPath(fixedPath, original) || fixedPath.StartsWith("/proc") || !CanDetour2(fixedPath))
	{
		TimerScope ts(g_kernelStats.getFileInfo);
		auto res = TRUE_WRAPPER(access)(original.data, mode);
		ts.Leave();
		DEBUG_LOG_TRUE("access", "%s %i -> %i (%s)", original.data, mode, res, StrError(res, errno));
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
		auto res = TRUE_WRAPPER(access)(original.data, mode);
		ts.Leave();
		DEBUG_LOG_TRUE(funcName, "%s %i -> %i (%s)", original.data, mode, res, StrError(res, errno));
		return res;
	}

	FileAttributes attr;
	const char* realName = Shared_GetFileAttributes(attr, fixedPath, checkIfDir);

	if (!attr.useCache)
	{
		TimerScope ts(g_kernelStats.getFileInfo);
		auto res = TRUE_WRAPPER(access)(realName, mode);
		ts.Leave();
		DEBUG_LOG_TRUE(funcName, "%s %i (%s) -> %i %s", original.data, mode, realName, res, StrError(res, errno));
		return res;
	}

	int res = attr.lastError == 0 ? 0 : -1;
	
	DEBUG_LOG_DETOURED(funcName, "%s %i (%s) -> %i %s", original.data, mode, realName, res, StrError(res, attr.lastError));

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
	size_t pathlen = strlen(path);
	if (pathlen >= g_virtualWorkingDir.capacity)
	{
		errno = ENAMETOOLONG;
		DEBUG_LOG_TRUE("chdir", "(TOO_LONG) %s -> -1", path);
		return -1;
	}
	memcpy(g_virtualWorkingDir.data, path, pathlen + 1);
	g_virtualWorkingDir.count = u32(pathlen);
	setenv("PWD", g_virtualWorkingDir.data, 1);
	g_virtualWorkingDir.EnsureEndsWithSlash();
	DEBUG_LOG_TRUE("chdir", "%s -> 0", path);
	return 0;
}

UBA_EXPORT int UBA_WRAPPER(fchdir)(int fd)
{
	UBA_INIT_DETOUR(fchdir, fd);
	UBA_ASSERTF(false, "fchdir not implemented");
	return TRUE_WRAPPER(fchdir)(fd);
}

UBA_EXPORT int UBA_WRAPPER(mkdir)(const char* path, mode_t mode)
{
	UBA_INIT_DETOUR(mkdir, path, mode);

	StringBuffer<> pathName;
	if (!FixPath(pathName, path) || !CanDetour2(pathName) || (pathName.count == 1 && pathName[0] == '/'))
	{
		int res = TRUE_WRAPPER(mkdir)(path, mode);
		DEBUG_LOG_TRUE("mkdir", "%s -> %i", path, res);
		return res;
	}
	DevirtualizePath(pathName);

	DirTableSize directoryTableSize;
	int res;
	u32 errorCode = 0;
	StringKey pathNameKey = ToFilenameKey(pathName);

	{
		RPC_MESSAGE(CreateDirectory, createFile);
		writer.WriteStringKey(pathNameKey);
		writer.WriteString(pathName);
		BinaryReader reader = writer.Flush();
		res = reader.ReadBool() ? 0 : -1;
		errorCode = reader.ReadU32();
		directoryTableSize = FromU64(reader.ReadU64());
	}

	g_directoryTable.ParseDirectoryTable(directoryTableSize);

	errno = errorCode;
	DEBUG_LOG_DETOURED("mkdir", "%s -> %i (%u)", path, res, errorCode);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(rmdir)(const char* path)
{
	UBA_INIT_DETOUR(rmdir, path);

	StringBuffer<> pathName;
	if (!FixPath(pathName, path) || !CanDetour2(pathName))
	{
		int res = TRUE_WRAPPER(rmdir)(path);
		DEBUG_LOG_TRUE("rmdir", "%s -> %i", path, res);
		return res;
	}

	DevirtualizePath(pathName);

	DirTableSize directoryTableSize;
	bool res;
	u32 errorCode = 0;
	StringKey pathNameKey = ToFilenameKey(pathName);

	{
		RPC_MESSAGE(RemoveDirectory, deleteFile);
		writer.WriteStringKey(pathNameKey);
		writer.WriteString(pathName);
		BinaryReader reader = writer.Flush();;
		res = reader.ReadBool();
		errorCode = reader.ReadU32();
		directoryTableSize = FromU64(reader.ReadU64());
	}

	g_directoryTable.ParseDirectoryTable(directoryTableSize);

	errno = errorCode;
	DEBUG_LOG_DETOURED("rmdir", "%s -> %i (%u)", path, res, errorCode);
	return res ? 0 : -1;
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
		DEBUG_LOG_DETOURED("getcwd", "-> null (Size 0)");

		if (buf == nullptr)
		{
			buf = (char*)malloc(len + 1);
			memcpy(buf, g_virtualWorkingDir.data, len);
			buf[len] = 0;
			return buf;
		}

		errno = EINVAL;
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
	if (!fileAttr.useCache)
	{
		auto res = TRUE_WRAPPER(realpath)(path, resolved_path);
		DEBUG_LOG_TRUE("realpath", "(%s) -> %s (%s)", path, res, StrError(res == 0 ? -1 : 0, errno));
		return res;
	}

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

	if (Equals(pathname, "/proc/self/exe"))
	{
		UBA_ASSERTF(g_virtualApplication.count < bufsiz, "readLink: buffer size smaller than path not implemented");
		memcpy(buf, g_virtualApplication.data, g_virtualApplication.count + 1);
		DEBUG_LOG_DETOURED("readlink", "(%s) (%s) -> %u", pathname, buf, g_virtualApplication.count);
		return g_virtualApplication.count;
	}
	else if (StartsWith(pathname, "/proc/self/fd/"))
	{
		StringBuffer<16> fdStr;
		fdStr.Append(pathname + 14);
		u32 fd;
		if (!fdStr.Parse(fd))
			UBA_ASSERTF(false, "Failed to parse /proc/self/fd");
		SCOPED_READ_LOCK(g_fileHandlesLock, lock);
		auto findIt = g_fileHandles.find(fd);
		if (findIt != g_fileHandles.end())
		{
			DetouredHandle& h = findIt->second;
			FileObject* fo = h.fileObject;
			FileInfo& info = *fo->fileInfo;
			u32 len = TStrlen(info.originalName);
			UBA_ASSERTF(len < bufsiz, "buffer size is smaller than length of name");
			memcpy(buf, info.originalName, len + 1);
			DEBUG_LOG_DETOURED("readlink", "(%s) (%s) -> %u", pathname, buf, len);
			return len;
		}
	}
	else
	{
		UBA_ASSERTF(!StartsWith(pathname, "/UEVFS"), "Need to devirtualize %s", pathname);
	}

	auto res = TRUE_WRAPPER(readlink)(pathname, buf, bufsiz);
	DEBUG_LOG_TRUE("readlink", "(%s) (%s) -> %llu", pathname, buf, u64(res));

	if (res && res < bufsiz && IsVfsEnabled())
	{
		StringBuffer<> temp(buf);
		UBA_ASSERT(!DevirtualizePath(temp));
	}

	return res;
}

ssize_t UBA_WRAPPER(readlinkat)(int dirfd, const char* pathname, char* buf, size_t bufsiz)
{
	UBA_INIT_DETOUR(readlinkat, dirfd, pathname, buf, bufsiz);
	DEBUG_LOG_TRUE("readlinkat","(%s)", pathname);
	UBA_ASSERTF(false, "readlinkat not implemented");
	return TRUE_WRAPPER(readlinkat)(dirfd, pathname, buf, bufsiz);
}

//UBA_EXPORT int UBA_WRAPPER(fcntl)(int fd, int cmd, ...)
//{
//	DEBUG_LOG_TRUE("fcntl", "(%i)", cmd);
//	//UBA_ASSERT cmd == F_GETPATH);
//	UBA_ASSERT(false);
//	return -1;
//}

// [HONK]: This can't be detoured for some odd reason when running certain executables (such as ispc)
// I suspect it is related to libUbaDetours.so actually don't pulling in the right shared libraries.. and if the application such as ispc
// does not depend on a version that contains shm_open this fails... and since we need shm_open for UbaDetours to work it will fail early
//UBA_EXPORT int UBA_WRAPPER(shm_open)(const char* name, int oflag, mode_t mode)
//{
//	UBA_INIT_DETOUR(shm_open, name, oflag, mode);
//	DEBUG_LOG_TRUE("shm_open", "(%s)", name);
//	return TRUE_WRAPPER(shm_open)(name, oflag, mode);
//}

#if PLATFORM_LINUX
UBA_EXPORT int UBA_WRAPPER(open64)(const char* file, int flags, ...)
{
	va_list args;
	va_start(args, flags);
	int mode = va_arg(args, int);
	va_end(args);
	UBA_INIT_DETOUR(open64, file, flags, mode);
	return Shared_open("open64", file, flags, mode, [](const char* realFile, int flags, int mode) { return TRUE_WRAPPER(open64)(realFile, flags, mode); });
}
UBA_EXPORT char* UBA_WRAPPER(secure_getenv)(const char* name)
{
	UBA_INIT_DETOUR(secure_getenv, name);
	auto res = TRUE_WRAPPER(secure_getenv)(name);
	DEBUG_LOG_TRUE("secure_getenv", "(%s) -> %s", name, res ? res : "<null>");
	return res;
}

#endif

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

	if (dirfd == AT_FDCWD)
		return Shared_open("openat", pathname, flags, mode, [](const char* realFile, int flags, int mode) { return TRUE_WRAPPER(open)(realFile, flags, mode); });

	UBA_ASSERT(!g_runningRemote);
	
	int res = TRUE_WRAPPER(openat)(dirfd, pathname, flags, mode);
	DEBUG_LOG_TRUE("openat", "(NODETOUR) %s -> %s", pathname, res);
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

//UBA_EXPORT int fcntl(int __fd, int __cmd, ...)
//{
//	UBA_STDOUT("fcntl");
//	return -1;
//}

void DuplicateFd(int oldFd, int newFd)
{
	SCOPED_WRITE_LOCK(g_fileHandlesLock, lock);
	auto findIt = g_fileHandles.find(oldFd);
	if (findIt == g_fileHandles.end())
		return;
	DetouredHandle& h = findIt->second;
	FileObject* fo = h.fileObject;
	++fo->refCount;
	g_fileHandles[newFd].fileObject = fo;
}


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
	int res = 0;
	int error = 0;
	Shared_close(fd, [&]() { res = TRUE_WRAPPER(close)(fd); error = errno; });
	DEBUG_LOG_TRUE("close", "(%i) -> %i (%s)", fd, res, StrError(res, error));
	errno = error;
	return res;
}

#if PLATFORM_LINUX
UBA_EXPORT FILE* UBA_WRAPPER(fopen64)(const char* path, const char* mode)
{
	UBA_INIT_DETOUR(fopen64, path, mode);
	return Shared_fopen("fopen64", path, mode, "open64", [](const char* realFile, int flags, int openMode) { return TRUE_WRAPPER(open64)(realFile, flags, openMode); });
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
	DEBUG_LOG_TRUE("freopen", "%s", filename);
	TimerScope ts(g_kernelStats.createFile);
	return TRUE_WRAPPER(freopen)(filename, mode, stream);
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
	if (dirfd == AT_FDCWD)
		return Shared_stat("fstatat", pathname, statbuf, [](const char* file, struct stat* attr) { return TRUE_WRAPPER(stat)(file, attr); });
	UBA_ASSERT(!g_runningRemote);
	DEBUG_LOG_TRUE("fstatat", "%s", pathname);
	TimerScope ts(g_kernelStats.getFileInfo);
	return TRUE_WRAPPER(fstatat)(dirfd, pathname, statbuf, flags);
}

UBA_EXPORT int UBA_WRAPPER(futimens)(int fd, const struct timespec* times)
{
	UBA_INIT_DETOUR(futimens, fd, times);
	DEBUG_LOG_TRUE("futimens", "(%i)", fd);
	return TRUE_WRAPPER(futimens)(fd, times);
}

UBA_EXPORT int UBA_WRAPPER(fclose)(FILE* stream)
{
	UBA_INIT_DETOUR(fclose, stream);

	#define FCLOSE_STD(x) if (stream == x) { DEBUG_LOG_TRUE("fclose", "(" #x ")"); return TRUE_WRAPPER(fclose)(stream); }

	FCLOSE_STD(stdin)
	FCLOSE_STD(stdout)
	FCLOSE_STD(stderr)

	int fd = fileno(stream);
	int res = 0;
	int error = 0;
	Shared_close(fd, [&]() { res = TRUE_WRAPPER(fclose)(stream); error = errno; });
	DEBUG_LOG_TRUE("fclose", "(%p) -> %i (%s)", stream, res, StrError(res, error));
	errno = error;
	return res;
}

struct DirInfo
{
	Vector<DirTableOffset> fileTableOffsets;
	int it = -1;
	dirent ent;
};

bool IsDirInfo(DIR* dir) { return (u64(dir) & 0x1000'0000'0000'0000) != 0; }
DirInfo* AsDirInfo(DIR* dir) { return (DirInfo*)(uintptr_t(dir) & ~0x1000'0000'0000'0000); }

UBA_EXPORT DIR* UBA_WRAPPER(opendir)(const char* name)
{
	UBA_INIT_DETOUR(opendir, name);
	StringBuffer<> dirName;

	if (!FixPath(dirName, name) || !CanDetour2(dirName))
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
		UBA_ASSERT(false);
		return 1;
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
#endif

UBA_EXPORT void UBA_WRAPPER(rewinddir)(DIR* dirp)
{
	UBA_INIT_DETOUR(rewinddir, dirp);
	UBA_ASSERTF(!IsDirInfo(dirp), "rewinddir");
	DEBUG_LOG_TRUE("rewinddir", "(%p)", dirp);
	return TRUE_WRAPPER(rewinddir)(dirp);
}

UBA_EXPORT int UBA_WRAPPER(scandir)(const char* dirp, dirent*** namelist, int (*filter)(const dirent*), int (*compar)(const dirent**, const dirent**))
{
	UBA_INIT_DETOUR(scandir, dirp, namelist, filter, compar);
	UBA_ASSERTF(!g_runningRemote, "scandir not implemented for remote");
	DEBUG_LOG_TRUE("scandir", "(%p)", dirp);
	return TRUE_WRAPPER(scandir)(dirp, namelist, filter, compar);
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
	UBA_ASSERTF(false, "fdopendir");
	DEBUG_LOG_TRUE("fdopendir", "(%i)", fd);
	return TRUE_WRAPPER(fdopendir)(fd);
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
	DEBUG_LOG_TRUE("fstatat64", "");
	UBA_ASSERT(false);
	return TRUE_WRAPPER(fstatat64)(dirfd, pathname, buf, flags);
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
	int res = TRUE_WRAPPER(lstat)(path, buf);
	DEBUG_LOG_TRUE("lstat", "%s -> %i", path, res);
	return res;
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

UBA_EXPORT int UBA_WRAPPER(truncate)(const char* path, off_t length)
{
	UBA_INIT_DETOUR(truncate, path, length);
	UBA_ASSERTF(!g_runningRemote, "truncate not implemented for remote execution (path: %s)", path); // TODO: Implement this if it is ever called
	return TRUE_WRAPPER(truncate)(path, length);
}

UBA_EXPORT int UBA_WRAPPER(access)(const char* pathname, int mode)
{
	UBA_INIT_DETOUR(access, pathname, mode);
	return Shared_access("access", pathname, mode);
}

UBA_EXPORT int UBA_WRAPPER(faccessat)(int dirfd, const char *pathname, int mode, int flags)
{
	UBA_INIT_DETOUR(faccessat, dirfd, pathname, mode, flags);
	if (dirfd == AT_FDCWD)
		return Shared_access("faccessat", pathname, mode);
	UBA_ASSERT(!g_runningRemote);
	return TRUE_WRAPPER(faccessat)(dirfd, pathname, mode, flags);
}

#if PLATFORM_LINUX
UBA_EXPORT int UBA_WRAPPER(__fxstatat)(int ver, int dirfd, const char* pathname, struct stat* buf, int flags)
{
	UBA_INIT_DETOUR(__fxstatat, ver, dirfd, pathname, buf, flags);
	DEBUG_LOG_TRUE("__fxstatat", "");
	return TRUE_WRAPPER(__fxstatat)(ver, dirfd, pathname, buf, flags);
}

UBA_EXPORT int UBA_WRAPPER(__fxstatat64)(int ver, int dirfd, const char* pathname, struct stat64* buf, int flags)
{
	UBA_INIT_DETOUR(__fxstatat64, ver, dirfd, pathname, buf, flags);
	DEBUG_LOG_TRUE("__fxstatat64", "");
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

#endif

UBA_EXPORT int UBA_WRAPPER(rename)(const char* oldpath, const char* newpath)
{
	UBA_INIT_DETOUR(rename, oldpath, newpath);

	StringBuffer<> fixedOldPath;
	FixPath(fixedOldPath, oldpath);
	DevirtualizePath(fixedOldPath);
	StringKey oldKey = ToFilenameKey(fixedOldPath);

	StringBuffer<> fixedNewPath;
	FixPath(fixedNewPath, newpath);
	DevirtualizePath(fixedNewPath);
	StringKey newKey = ToFilenameKey(fixedNewPath);

	// TODO: This might be really slow but it seems you can rename files on linux while they are open and they won't be properly renamed until closed
	{
		SCOPED_READ_LOCK(g_fileHandlesLock, lock);
		for (auto& kv : g_fileHandles)
		{
			FileObject& fo = *kv.second.fileObject;
			FileInfo& fi = *fo.fileInfo;
			if (fi.fileNameKey == oldKey)
			{
				UBA_ASSERTF(fo.desiredAccess & AccessFlag_Write, "Unsupported access flags");
				fo.newName = fixedNewPath.data;
				if (!fo.closeId)
				{
					char temp[1024];
					u64 size;
					Rpc_CreateFileW(fixedNewPath, newKey, AccessFlag_Write, temp, sizeof_array(temp), size, fo.closeId, true);
				}

				bool wasTempFile = fixedNewPath.StartsWith(g_systemTemp.data);
				if (g_runningRemote && !wasTempFile)
				{
					// TODO: We need to make sure this actually worked
					errno = 0;
					DEBUG_LOG_DETOURED("rename", "IS_OPEN (%i) (from %s to %s) -> %i (%s)", kv.first, fixedOldPath.data, fixedNewPath.data, 0, StrError(0, errno));
					return 0;
				}
				bool isTempFile = fixedOldPath.StartsWith(g_systemTemp.data);
				UBA_ASSERTF(wasTempFile == isTempFile, "File changing from temp to not or vice versa not implemented");

				int res = TRUE_WRAPPER(rename)(fixedOldPath.data, fixedNewPath.data);
				DEBUG_LOG_DETOURED("rename", "IS_OPEN (%i) (from %s to %s) -> %i (%s)", kv.first, fixedOldPath.data, fixedNewPath.data, 0, StrError(res, errno));
				return res;
			}
		}
	}

	bool canDetourOld = CanDetour2(fixedOldPath);
	bool canDetourNew = CanDetour2(fixedNewPath);
	if (!canDetourOld)
	{
		if (!canDetourNew)
		{
			int res = TRUE_WRAPPER(rename)(oldpath, newpath);
			DEBUG_LOG_TRUE("rename", "(from %s to %s) -> %i (%s)", fixedOldPath.data, fixedNewPath.data, res, StrError(res, errno));
			return res;
		}
	}
	else
	{
		//UBA_ASSERT(!canDetourNew);
	}


	DirTableSize directoryTableSize;
	u32 errorCode;
	bool result;
	{
		RPC_MESSAGE(MoveFile, moveFile);
		writer.WriteStringKey(oldKey);
		writer.WriteString(fixedOldPath);
		writer.WriteStringKey(newKey);
		writer.WriteString(fixedNewPath);
		writer.WriteU32(0);// dwFlags);
		BinaryReader reader = writer.Flush();
		result = reader.ReadBool();
		errorCode = reader.ReadU32();
		directoryTableSize = FromU64(reader.ReadU64());
		//DEBUG_LOG_PIPE(L"MoveFile", L"%ls to %ls", lpExistingFileName, lpNewFileName);
	}

	//DEBUG_LOG_DETOURED(L"rena", L"(PIPE) (%ls to %ls) -> %ls", lpExistingFileName, lpNewFileName, ToString(result));

	// We need to add new into g_mappingFileTable since it will not be part of directory table (SHOULD THIS BE FIXED?)
	if (g_runningRemote)
	{
		SCOPED_WRITE_LOCK(g_mappedFileTable.m_lookupLock, _);
		auto insres = g_mappedFileTable.m_lookup.try_emplace(newKey);
		FileInfo& info = insres.first->second;

		auto findIt = g_mappedFileTable.m_lookup.find(oldKey);
		if (findIt != g_mappedFileTable.m_lookup.end())
			info = findIt->second;
		info.originalName = g_memoryBlock.Strdup(fixedNewPath).data;
		info.name = info.originalName;
		info.created = true;
	}

	g_directoryTable.ParseDirectoryTable(directoryTableSize);
	g_mappedFileTable.SetDeleted(oldKey, fixedOldPath.data, true);
	g_mappedFileTable.SetDeleted(newKey, fixedNewPath.data, false);

	int res = result ? 0 : -1;
	DEBUG_LOG_DETOURED("rename", "(from %s to %s) -> %i (%s)", fixedOldPath.data, fixedNewPath.data, res, StrError(res, errorCode));

	errno = errorCode;
	return res;
	//return TRUE_WRAPPER(rename)(oldpath, newpath);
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
	DEBUG_LOG_TRUE("renameat", "(from %s to %s)", oldpath, newpath);
	UBA_ASSERTF(false, "Not implemented");
	return TRUE_WRAPPER(renameat)(olddirfd, oldpath, newdirfd, newpath);
}

UBA_EXPORT int UBA_WRAPPER(utimensat)(int dirfd, const char* pathname, const struct timespec* times, int flags)
{
	UBA_INIT_DETOUR(utimensat, dirfd, pathname, times, flags);
	DEBUG_LOG_TRUE("utimensat", "(%s)", pathname);
	UBA_ASSERTF(false, "Not implemented");
	return TRUE_WRAPPER(utimensat)(dirfd, pathname, times, flags);
}

UBA_EXPORT int UBA_WRAPPER(symlink)(const char* path1, const char* path2)
{
	UBA_INIT_DETOUR(symlink, path1, path2);

	StringBuffer<> fromPath;
	FixPath(fromPath, path1);
	DevirtualizePath(fromPath);
	StringBuffer<> toPath;
	FixPath(toPath, path2);
	DevirtualizePath(toPath);

	if (!CanDetour2(fromPath) && !CanDetour2(toPath))
	{
		DEBUG_LOG_TRUE("symlink", "(from %s to %s)", path1, path2);
		return TRUE_WRAPPER(symlink)(path1, path2);
	}

	StringKey fromKey = ToStringKeyLower(fromPath);
	StringKey toKey = ToStringKeyLower(toPath);

	StringBuffer<> newFromName;
	StringBuffer<> newToName;
	u32 closeId;
	u32 lastError;
	DirTableSize directoryTableSize;
	{
		RPC_MESSAGE(CopyFile, copyFile)
		writer.WriteStringKey(fromKey);
		writer.WriteString(fromPath);
		writer.WriteStringKey(toKey);
		writer.WriteString(toPath);
		BinaryReader reader = writer.Flush();
		reader.ReadString(newFromName);
		reader.ReadString(newToName);
		closeId = reader.ReadU32();
		lastError = reader.ReadU32();
		directoryTableSize = FromU64(reader.ReadU64());
	}

	UBA_ASSERT(closeId != ~0u);

	//UBA_ASSERTF(false, "symlink not implemented (from %s to %s)", path1, path2);
	DEBUG_LOG_DETOURED("symlink", "(from %s to %s)", path1, path2);
	int res = TRUE_WRAPPER(symlink)(newFromName.data, newToName.data);

	if (!closeId)
		return res;

	bool deleteOnClose = res != 0; // If failing to copy we set deleteOnClose
	Rpc_UpdateCloseHandle(newToName.data, closeId, deleteOnClose, "", {}, 0, true);

	return res;
}

UBA_EXPORT ssize_t UBA_WRAPPER(pread)(int __fd, void * __buf, size_t __nbyte, off_t __offset)
{
	// char filePath[PATH_MAX];
	// if (fcntl(__fd, F_GETPATH, filePath) != -1)
	// {
	// 	// printf("***** PREAD: %d %s bytes: 0x%lx\n",__fd, filePath, __nbyte);
	// 	// do something with the file path
	// }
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
	return TRUE_WRAPPER(read)(fd, buf, nbyte);
}

int Shared_DeleteFile(const char* funcName, const char* pathname)
{
	StringBuffer<> fixedName;
	FixPath(fixedName, pathname);
	DevirtualizePath(fixedName);

	if (!CanDetour2(fixedName))
	{
		int res = TRUE_WRAPPER(unlink)(pathname);
		DEBUG_LOG_TRUE(funcName, "(%s) -> %i (%s)", pathname, res, StrError(res, errno));
		return res;
	}


	StringKey fileNameKey = ToFilenameKey(fixedName);

	DirTableSize directoryTableSize;
	bool result;
	u32 errorCode;
	{
		u32 closeId = 0;
		RPC_MESSAGE(DeleteFile, deleteFile);
		writer.WriteString(fixedName);
		writer.WriteStringKey(fileNameKey);
		writer.WriteU32(closeId);
		BinaryReader reader = writer.Flush();
		result = reader.ReadBool();
		errorCode = reader.ReadU32();
		directoryTableSize = FromU64(reader.ReadU64());
		pcs.Leave();
		DEBUG_LOG_PIPE(L"DeleteFile", L"%s", lpFileName);
	}
	//DEBUG_LOG_DETOURED(L"DeleteFile", L"(%ls) -> %ls", pathname, ToString(result));

	g_directoryTable.ParseDirectoryTable(directoryTableSize);
	g_mappedFileTable.SetDeleted(fileNameKey, fixedName.data, true);

	int res = result != 0 ? 0 : -1;
	DEBUG_LOG_DETOURED(funcName, "%s (%s) -> %i (%s)", pathname, fixedName.data, res, StrError(res, errorCode));
	errno = errorCode;
	return res;
}

UBA_EXPORT int UBA_WRAPPER(remove)(const char* pathname)
{
	UBA_INIT_DETOUR(remove, pathname);
	// TODO: Should check if pathname is a dir, in that case call rmdir
	return Shared_DeleteFile("remove", pathname);
}

UBA_EXPORT int UBA_WRAPPER(link)(const char* oldpath, const char* newpath)
{
	UBA_INIT_DETOUR(link, oldpath, newpath);

	StringBuffer<> fixedOldPath;
	FixPath(fixedOldPath, oldpath);
	DevirtualizePath(fixedOldPath);
	StringBuffer<> fixedNewPath;
	FixPath(fixedNewPath, newpath);
	DevirtualizePath(fixedNewPath);

	if (!CanDetour2(fixedNewPath))
	{
		UBA_ASSERT(!CanDetour2(fixedOldPath));
		int res = TRUE_WRAPPER(link)(oldpath, newpath);
		DEBUG_LOG_TRUE("link", "(%s -> %s) -> %i (%s)", oldpath, newpath, res, StrError(res, errno));
		return res;
	}

	UBA_ASSERT(false);
	int res = TRUE_WRAPPER(link)(oldpath, newpath);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(unlink)(const char* pathname)
{
	UBA_INIT_DETOUR(unlink, pathname);
	return Shared_DeleteFile("unlink", pathname);
}

UBA_EXPORT int UBA_WRAPPER(unlinkat)(int dirfd, const char *pathname, int flags)
{
	UBA_INIT_DETOUR(unlinkat, dirfd, pathname, flags);
	UBA_ASSERT(!g_runningRemote);
	UBA_ASSERT(dirfd == AT_FDCWD);
	return Shared_DeleteFile("unlinkat", pathname);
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

struct ProcessCreator
{
	int SendMessage(MessageType messageType, const char* messageName, const char* path, char* const argv[], char* const envp[], bool fixupPath, bool isExec)
	{
		fixedArgv = argv;

		if (fixupPath)
		{
			if (!path || !*path)
				FixPath(result, argv[0]);
			else
				FixPath(result, path);

			DevirtualizePath(result);
			path = result.data;

			// If the executable is a shell script, wrap it with /bin/sh so the kernel
			// does not need to parse the shebang — and so UBA's virtual FS interception
			// does not prevent the script from being opened by the kernel's exec path.
			u32 plen = result.count;
			if (plen >= 3 && result.data[plen-3] == '.' && result.data[plen-2] == 's' && result.data[plen-1] == 'h')
			{
				u32 argc2 = 0;
				tempArgv[argc2++] = "/bin/sh";
				tempArgv[argc2++] = path; // the .sh script (still in result.data)
				for (int i = 1; argv[i]; ++i)
					tempArgv[argc2++] = argv[i];
				tempArgv[argc2] = nullptr;
				fixedArgv = (char* const*)tempArgv;
				path = "/bin/sh";
			}
		}
		else if (path && strchr(path, '/'))
		{
			// execvp-style (no fixup for bare filenames), but if the path contains a slash
			// it may still be a virtualized absolute/relative path — devirtualize it.
			result.Append(path);
			DevirtualizePath(result);
			path = result.data;
		}

		for (u32 i = 1; fixedArgv[i]; ++i)
		{
			if (i != 1)
				cmdLineWithoutApplication.append(" ");
			const char* arg = fixedArgv[i];
			// Quote arguments that contain spaces or double-quotes so ParseArguments
			// on the receiving end reconstructs the correct argv (e.g. sed -e scripts).
			bool needsQuoting = false;
			for (const char* p = arg; *p; ++p)
				if (*p == ' ' || *p == '\t' || *p == '"') { needsQuoting = true; break; }
			if (needsQuoting)
			{
				cmdLineWithoutApplication.append("\"");
				for (const char* p = arg; *p; ++p)
				{
					if (*p == '"') cmdLineWithoutApplication.append("\\\"");
					else           cmdLineWithoutApplication += *p;
				}
				cmdLineWithoutApplication.append("\"");
			}
			else
				cmdLineWithoutApplication.append(arg);
		}

		{
			RPC_MESSAGE2(messageType, messageName, createProcess);

			const char* pwd = "";
#if 0
			for (char* const* env = envp; *env;++env)
			{
				if (StartsWith(*env, "PWD="))
				{
					printf("%s\n", *env);
					pwd = *env + 4;
					break;
				}
			}
#endif

			writer.WriteString(path); // Application
			writer.WriteLongString(cmdLineWithoutApplication, CommunicationMemSize - 4096);
			writer.WriteString(pwd); // Current dir
			writer.WriteBool(false); // Start suspended
			writer.WriteBool(true); // Is child
			BinaryReader reader = writer.Flush();

			processId = reader.ReadU32();

			if (!processId) // Can happen if session client got disconnected from server session
			{
				errno = EINVAL; // This is not really correct but there is no errno for this failure
				return -1;
			}

			rulesStr.Append("UBA_RULES=").AppendValue(reader.ReadU32());

			while (true)
			{
				u32 dllNameSize = reader.ReadU32();
				if (!dllNameSize)
					break;
				reader.Skip(dllNameSize);
			}

			currentDir.Append("UBA_CWD=");
			reader.ReadString(currentDir);

			realApplication = reader.ReadString();

			#if UBA_USE_NATIVE_MAC_SEMAPHORES
			pidVar.Append("UBA_PID=").AppendValue(reader.ReadU32());
			#endif

			comIdVar.Append("UBA_COMID=").AppendValue(reader.ReadU64()).Append('+').AppendValue(reader.ReadU32());

			logFile.Append("UBA_LOGFILE=");
			reader.ReadString(logFile);
		}

		for (u32 i = 0; envp[i]; ++i)
			envvars.push_back(envp[i]);
		envvars.push_back(comIdVar.data);
		envvars.push_back(currentDir.data);
		envvars.push_back(rulesStr.data);
		envvars.push_back(logFile.data);
		if (isExec)
			envvars.push_back("UBA_EXEC=1");
		//envvars.push_back("LD_DEBUG=bindings");

		#if UBA_USE_NATIVE_MAC_SEMAPHORES
		envvars.push_back(pidVar.data);
		#endif

		envvars.push_back(nullptr);

		//	int i=0;
		//	printf("spawnng %s\n", envvars.data()[i]);
		//	while (envvars.data()[i])
		//	{
		//		printf("env: %s\n", envvars.data()[i]);
		//		i++;
		//	}
		return 0;
	}

	TString realApplication;
	TString cmdLineWithoutApplication;
	u32 processId = 0;
	StringBuffer<512> currentDir;
	StringBuffer<256> comIdVar;
	StringBuffer<32> rulesStr;
	StringBuffer<512> logFile;
	#if UBA_USE_NATIVE_MAC_SEMAPHORES
	StringBuffer<64> pidVar;
	#endif
	StringBuffer<> result;
	const char* tempArgv[1024];
	char* const* fixedArgv;
	std::vector<const char*> envvars;
};

void SendStartProcess(u32 processId, u32 pid, bool success, u32 res)
{
	RPC_MESSAGE(StartProcess, createProcess);
	writer.WriteU32(processId);
	writer.WriteBool(success);
	writer.WriteU32(res);
	writer.WriteU64(1); // Process handle
	writer.WriteU32(pid);
	writer.WriteU64(0); // Thread handle
	writer.Flush();
}

int shared_posix_spawn(pid_t* pid, const char* path, const posix_spawn_file_actions_t* file_actions, const posix_spawnattr_t* attrp, char* const argv[], char* const envp[])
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
		return res;
	
	#if UBA_DEBUG_LOG_ENABLED
	DEBUG_LOG_TRUE("posix_spawn", "%s (%s)", pc.realApplication.data(), pc.logFile.data);
	for (u32 i = 0; pc.fixedArgv[i]; ++i)
		DEBUG_LOG("            %s", pc.fixedArgv[i]);
	#endif

	res = TRUE_WRAPPER(posix_spawn)(pid, pc.realApplication.data(), file_actions, attrp, pc.fixedArgv, (char**)pc.envvars.data());
	bool success = res == 0;

	SendStartProcess(pc.processId, *pid, success, res);
	DEBUG_LOG("         Child process started %s -> %i (pid: %i)", path, res, *pid);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(posix_spawn)(pid_t* pid, const char* path, const posix_spawn_file_actions_t* file_actions, const posix_spawnattr_t* attrp, char* const argv[], char* const envp[])
{
	return shared_posix_spawn(pid, path, file_actions, attrp, argv, envp);
}

UBA_EXPORT int UBA_WRAPPER(posix_spawnp)(pid_t* pid, const char* file, const posix_spawn_file_actions_t* file_actions, const posix_spawnattr_t* attrp, char* const argv[], char* const envp[])
{
	UBA_INIT_DETOUR(posix_spawnp, pid, file, file_actions, attrp, argv, envp);
	DEBUG_LOG_TRUE("posix_spawnp", "");
	return TRUE_WRAPPER(posix_spawnp)(pid, file, file_actions, attrp, argv, envp);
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
	// TODO: Should probably report id to session
	// Always pass status to waitpid() so that we know whether to call Rpc_UpdateTables()
	int resStatus = 0;
	pid_t res = TRUE_WRAPPER(waitpid)(pid, &resStatus, options);
	DEBUG_LOG_TRUE("waitpid", "(%i) -> %i (%i)", pid, res, resStatus);
	if (WIFEXITED(resStatus))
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
	if (infop->si_code == CLD_EXITED)
		Rpc_UpdateTables();
	return res;
}

UBA_EXPORT pid_t UBA_WRAPPER(wait3)(int* status, int options, struct rusage* rusage)
{
	UBA_INIT_DETOUR(wait3, status, options, rusage);
	pid_t res =TRUE_WRAPPER(wait3)(status, options, rusage);
	DEBUG_LOG_TRUE("wait3", "-> %i (%i)", res, *status);
	if (WIFEXITED(*status))
		Rpc_UpdateTables();
	return res;
}

UBA_EXPORT pid_t UBA_WRAPPER(wait4)(pid_t pid, int* status, int options, struct rusage* rusage)
{
	UBA_INIT_DETOUR(wait4, pid, status, options, rusage);
	pid_t res = TRUE_WRAPPER(wait4)(pid, status, options, rusage);
	if (WIFEXITED(*status))
		Rpc_UpdateTables();
	DEBUG_LOG_TRUE("wait4", "(pid %i) -> %i (%i)", pid, res, *status);
	return res;
}

Set<TString> g_handledLibraries;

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

	StringBuffer<> tempBuf;
	if (g_runningRemote && path && *path)
	{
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
		if (!IsKnownSystemFile(path))
		{
			const char* loaderPaths[] = { "/", 0 };
			if (g_handledLibraries.insert(path).second)
				Shared_LoadLibrary(path, loaderPaths, tempBuf);
			if (const char* name = TStrrchr(path, '/'))
				path = name + 1;
		}
	#endif
	}

	void* res = TRUE_WRAPPER(dlopen)(path, mode);
	DEBUG_LOG_TRUE("dlopen", "%s (%i) -> 0x%x", path, mode, res);
	return res;
}

UBA_EXPORT int UBA_WRAPPER(dladdr)(const void *addr, Dl_info *info)
{
	UBA_INIT_DETOUR(dladdr, addr, info);
	int res = TRUE_WRAPPER(dladdr)(addr, info);
	if (StartsWith(info->dli_fname, g_exeDir.data))
	{
		StringBuffer<> newPath;
		newPath.Append(g_virtualApplication.data).Append(info->dli_fname + g_exeDir.count - 1); // TODO: Make g_handledLibraries a map and store the real path
		info->dli_fname = g_memoryBlock.Strdup(newPath).data;
	}
	DEBUG_LOG_TRUE("dladdr", "%s -> %i", info->dli_fname, res);
	return res;
}

int Internal_exec(const char* func, const char* pathname, char* const _Nullable argv[], char* const _Nullable envp[], bool fixupPath)
{
	UBA_INIT_DETOUR(execve, pathname, argv, envp);

	ProcessCreator pc;
	int res = pc.SendMessage(MessageType_ExecProcess, "ExecProcess", pathname, argv, envp, fixupPath, true);
	if (res != 0)
		return res;

	DEBUG_LOG_TRUE(func, "%s %s", pc.realApplication.data(), pc.cmdLineWithoutApplication.data());

	// TODO: We should clean up stuff here
	#if UBA_DEBUG_LOG_ENABLED
	FlushDebugLog();
	int debugFile = g_debugFile;
	g_debugFile = InvalidFileHandle;
	close(debugFile);
	#endif

	return TRUE_WRAPPER(execve)(pc.realApplication.data(), pc.fixedArgv, (char**)pc.envvars.data());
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

#if PLATFORM_MAC
UBA_EXPORT int UBA_WRAPPER(execvP)(const char *file, const char *search_path, char *const argv[])
{
	DEBUG_LOG_TRUE("execvP", "");
	UBA_ASSERTF(false, "execvP NotImplemented");
	return -1;
}

UBA_EXPORT pid_t UBA_WRAPPER(fork)(void)
{
	UBA_INIT_DETOUR(fork);
	DEBUG_LOG_TRUE("fork", "");
	return TRUE_WRAPPER(fork)();
}
#endif

pid_t Internal_fork()
{
	UBA_INIT_DETOUR(fork);

	u32 childProcessId = ~0u;
	StringBuffer<256> comId;
	StringBuffer<512> logFile;
	{
		RPC_MESSAGE(ForkProcess, createProcess);
		BinaryReader reader = writer.Flush();
		childProcessId = reader.ReadU32();
		comId.AppendValue(reader.ReadU64()).Append('+').AppendValue(reader.ReadU32());
		reader.ReadString(logFile);
	}

	pid_t pid = TRUE_WRAPPER(fork)();
	if (pid == 0)
	{
		#if PLATFORM_LINUX
		prctl(PR_SET_PDEATHSIG, SIGHUP, 0, 0, 0); // We want the process to die if the parent die
		#endif

		#if UBA_DEBUG_LOG_ENABLED
		g_debugFile = (FileHandle)TRUE_WRAPPER(open)(logFile.data, O_CREAT | O_TRUNC | O_WRONLY, S_IRUSR | S_IWUSR);
		#endif

		DEBUG_LOG(TC("FORKED pid: %i"), getpid());
		StringBuffer<256> comIdName;
		const char* plusIndex = comId.First('+');
		comIdName.Append(comId.data, u64(plusIndex - comId.data));
		u64 comIdUid;
		if (!comIdName.Parse(comIdUid))
			UBA_ASSERT(false);

		u32 comIdOffset = strtoul(plusIndex + 1, nullptr, 10);
		GetMappingHandleName(comIdName.Clear(), comIdUid);

		g_comFd = shm_open(comIdName.data, O_RDWR, S_IRUSR | S_IWUSR);

		if (g_comFd == -1)
		{
			printf("UbaDetours: Failed to open shared mem: %s\n", comIdName.data);
			UBA_ASSERTF(false, "UbaDetours: Failed to open shared mem: %s", comIdName.data);
		}
		u8* rptr = (u8*)mmap(NULL, CommunicationMemSize, PROT_READ | PROT_WRITE, MAP_SHARED, g_comFd, s64(comIdOffset));
		if (rptr == MAP_FAILED)
		{
			printf("UbaDetours: Failed to mmap fd: %u\n", g_comFd);
			UBA_ASSERT(false);
		}
		fcntl(g_comFd, F_SETFD, FD_CLOEXEC); // Don't let grandchild processes inherit this fd

		g_messageMappingMem = rptr;
		g_cancelEvent = ((SharedEvent*)rptr);
		g_readEvent = ((SharedEvent*)rptr) + 1;
		g_writeEvent = ((SharedEvent*)rptr) + 2;
		g_messageMappingMem += sizeof(SharedEvent) * 3;
	}
	else
	{
		SendStartProcess(childProcessId, pid, true, 0);
		DEBUG_LOG("         Process forked (child pid: %i)", pid);
	}

	return pid;
}

#if PLATFORM_LINUX
UBA_EXPORT pid_t UBA_WRAPPER(fork)(void)
{
	DEBUG_LOG_TRUE("fork", "");
	return Internal_fork();
}
#endif

#if PLATFORM_MAC
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif

UBA_EXPORT pid_t UBA_WRAPPER(vfork)(void)
{
	DEBUG_LOG_DETOURED("vfork", "");
	return Internal_fork();
}
/*
UBA_EXPORT int UBA_WRAPPER(clone)(int (*fn)(void *), void *stack, int flags, void *args, ...)
{
	va_list ap;
	va_start(ap, args);

	UBA_INIT_DETOUR(clone, fn, stack, flags, va_arg(ap, void *), va_arg(ap, void *), va_arg(ap, void *));

	pid_t *parent_tid = NULL;
	void *tls = NULL;
	pid_t *child_tid = NULL;

	if (flags & CLONE_PARENT_SETTID)
		parent_tid = va_arg(ap, pid_t *);

	if (flags & CLONE_SETTLS)
		tls = va_arg(ap, void *);

	if (flags & CLONE_CHILD_CLEARTID)
		child_tid = va_arg(ap, pid_t *);

	va_end(ap);

	DEBUG_LOG_TRUE("CLONE!!!", "");
	//fprintf(stderr, "clone intercepted: flags=0x%x\n", flags);

	if ((flags & CLONE_PARENT_SETTID) && (flags & CLONE_SETTLS) && (flags & CLONE_CHILD_CLEARTID))
		return TRUE_WRAPPER(clone)(fn, stack, flags, args, parent_tid, tls, child_tid);
	if ((flags & CLONE_PARENT_SETTID) && (flags & CLONE_SETTLS))
		return TRUE_WRAPPER(clone)(fn, stack, flags, args, parent_tid, tls);
	if ((flags & CLONE_PARENT_SETTID))
		return TRUE_WRAPPER(clone)(fn, stack, flags, args, parent_tid);
	return TRUE_WRAPPER(clone)(fn, stack, flags, args);
}

UBA_EXPORT long UBA_WRAPPER(clone3)(struct clone_args *cl_args, size_t size)
{
	UBA_INIT_DETOUR(clone3, cl_args, size);
	DEBUG_LOG_TRUE("CLONE3!!!", "");
	long ret = TRUE_WRAPPER(clone3)(cl_args, size);
	if (ret == 0)
	{
		#if PLATFORM_LINUX
		prctl(PR_SET_PDEATHSIG, SIGHUP, 0, 0, 0); // We want the process to die if the parent die
		#endif
	}
	return ret;
}
*/
#if PLATFORM_LINUX
UBA_EXPORT long UBA_WRAPPER(syscall)(long number, ...)
{
	va_list args;
	va_start(args, number);

	UBA_INIT_DETOUR(syscall, number, va_arg(args, void *), va_arg(args, void *), va_arg(args, void *), va_arg(args, void *), va_arg(args, void *));
	DEBUG_LOG_TRUE("syscall", "%ld", number);

	bool isClone = number == SYS_clone;
	#ifdef SYS_clone3
	isClone |= number == SYS_clone3;
	#endif

	if (isClone)
		return Internal_fork();

	long ret = TRUE_WRAPPER(syscall)(number, va_arg(args, void *), va_arg(args, void *), va_arg(args, void *), va_arg(args, void *), va_arg(args, void *));
	va_end(args);
	return ret;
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

		DEBUG_LOG_DETOURED("fgets", "%s", str);
		return str;
	}

	auto res = TRUE_WRAPPER(fgets)(str, count, stream);
	DEBUG_LOG_TRUE("fgets", "%s", str);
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

/*

UBA_EXPORT int __fxstat64(int ver, int fd, struct stat64* attr)
{
	UBA_NOT_IMPLEMENTED(__fxstat64);
	return TRUE_WRAPPER(__fxstat64)(ver, fd, attr);

}
UBA_EXPORT int __xstat64(int ver, const char* file, struct stat64* attr)
{
	UBA_NOT_IMPLEMENTED(__xstat64);
	return TRUE_WRAPPER(__xstat64)(ver, file, attr);
}
UBA_EXPORT int openat64(int __fd, const char* __file, int __oflag, ...)
{
	UBA_NOT_IMPLEMENTED(openat64);
	return -1;
}

UBA_EXPORT int openat64(int __fd, const char* __file, int __oflag, mode_t mode, ...)
{
	UBA_NOT_IMPLEMENTED(open64);
	return -1;
}
*/

#if PLATFORM_LINUX

UBA_EXPORT char* UBA_WRAPPER(get_current_dir_name)(void)
{
	UBA_ASSERTF(false, "get_current_dir_name");
	return TRUE_WRAPPER(get_current_dir_name)();
}

#endif

// These macros need to be at the end of the file to avoid having to forward declare
// the Apple versions of these since they are all decorated with uba_<func>.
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
		g_fileHandlesMem.Create();
		g_fileHandlesLockMem.Create();

		g_pid = getpid();

		SuppressDetourScope s;

		g_systemTemp.Append(getenv("TMPDIR"));
		//g_systemTemp.Append("/tmp/");

		#if PLATFORM_LINUX
		#define DETOURED_FUNCTION(func) \
		if (!(TRUE_WRAPPER(func) = (Symbol_##func*)dlsym(RTLD_NEXT, #func))) \
			;//printf("dlsym failed on %s: %s\n", #func, dlerror());
		DETOURED_FUNCTIONS
		#undef DETOURED_FUNCTION
		#endif

		#if UBA_DEBUG_LOG_ENABLED
		if (g_logToScreen)
			g_debugFile = (FileHandle)open("/dev/tty", O_WRONLY);
		else if (logFile)
			g_debugFile = (FileHandle)TRUE_WRAPPER(open)(logFile, (fromExec?O_APPEND:O_CREAT|O_TRUNC) | O_WRONLY, S_IRUSR | S_IWUSR);
		#endif

		StringBuffer<> exePath;
		exePath.count = GetProcessExecutablePath(exePath.data, exePath.capacity);
		UBA_ASSERTF(exePath.count > 0, "exePath.count == 0");
		char* lastSlash = strrchr(exePath.data, '/');
		UBA_ASSERTF(lastSlash, "no slash found in %s", exePath.data);
		exePath.Resize(lastSlash - exePath.data);
		FixPath(g_exeDir, exePath.data);
		g_exeDir.EnsureEndsWithSlash();
	}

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

		//char** envs = environ;
		//while (char* env = *envs++)
		//{
		//	UBA_STDOUT("ENV %s", env);
		//}

	}

	void Deinit()
	{
		if (!g_isInitialized)
			return;
		
		g_isInitialized = false;
		g_isDetouring = false;

		if (!g_isCancelled)
		{
			SCOPED_WRITE_LOCK(g_fileHandlesLock, lock);
			for (auto& kv : g_fileHandles)
			{
				TRUE_WRAPPER(close)(kv.first);
				DetouredHandle& h = kv.second;
				FileObject* fo = h.fileObject;
				if (!fo->closeId)
					continue;
				TRUE_WRAPPER(close)(kv.first);
				SharedMemoryHandle memoryHandle;
				u64 memoryWritten = 0;
				FileInfo& fi = *fo->fileInfo;
				const tchar* path = fi.name;
				Rpc_UpdateCloseHandle(path, fo->closeId, fo->deleteOnClose, fo->newName.c_str(), memoryHandle, memoryWritten, true);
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
			debugFile = open(g_logName.data, O_CREAT | O_TRUNC | O_WRONLY, S_IRUSR | S_IWUSR);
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
