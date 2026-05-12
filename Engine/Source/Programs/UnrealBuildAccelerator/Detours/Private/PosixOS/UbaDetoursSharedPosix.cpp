// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaDetoursSharedPosix.h"
#include "UbaDetoursShared.h"
#include "UbaDetoursFileMappingTable.h"
#include "UbaProtocol.h"
#include "UbaStringBuffer.h"
#include "UbaPathUtils.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>

#if !UBA_STUB_BUILD
#include <stdlib.h>
#endif

#if PLATFORM_MAC
#include <mach-o/dyld.h>
#endif

// =========================================================================
// CanDetour2 — global-scope by historical convention; the LD_PRELOAD detour
// originally placed it at file scope and many call sites in
// UbaDetoursFunctionsPosix.cpp rely on the unqualified name.  Moved here so
// the static-stub build can link the same definition.
// =========================================================================
bool CanDetour2(const uba::StringView& file)
{
	if (!uba::g_isDetouring || t_disallowDetour)
		return false;

	if (file.StartsWith("/dev/") || file.StartsWith("/etc/"))
		return false;

	#if PLATFORM_LINUX
	if (file.StartsWith("/sys/") || file.StartsWith("/run/"))
		return false; // Don't know if this is needed for macos.. but is needed for linux
	#endif

	if (uba::g_isUsingLocalBinary)
		if (file.StartsWith("/usr/lib64") || file.StartsWith("/lib64"))
			return false;

	// UBA's own session staging dirs (where stub-patched binaries live —
	// path pattern <build-root>/.uba/sessions/<timestamp>/bin/.../<hash>)
	// are NOT build artifacts. UBA's dirtable doesn't track them, so a
	// detoured openat of the staged binary itself returns ENOENT and Go
	// programs that resolve os.Executable() to look at sibling files
	// fail (observed: licenseMetadataRule reading rsp file ends up with
	// "flag needs an argument: -o"). Match the substring anywhere in
	// the path because users can put their build root anywhere.
	//
	// IMPORTANT: only exclude the bin/ subtree, NOT the entire .uba/
	// session. Sibling paths under the same session — most notably
	// `<session>/temp/<id>/` (UBA sets TMPDIR there for child
	// processes) — MUST be detoured. Otherwise opens in TMPDIR aren't
	// tracked, the file's closeId is never registered with the host's
	// dirtable, and a subsequent rename(2) on it returns ENOENT in
	// Shared_rename's Rpc_GetEntryInformation lookup. Python's
	// `_write_atomic` (used by py_compile in every precompilePython
	// edge) fails this way: it writes a temp file to TMPDIR, closes,
	// and renames over the destination — the rename can't find the
	// just-closed source if it wasn't tracked.
	if (file.Contains("/.uba/sessions/") && file.Contains("/bin/"))
		return false;

	return true;
}

namespace uba
{
	// =========================================================================
	// Globals shared between LD_PRELOAD and the static stub.
	// =========================================================================
	// On the LD_PRELOAD path UbaDetoursFunctionsPosix sets these during init.
	// On the static-stub path they're set true in UbaStaticStubCore::uba_detour_init
	// (the stub is always the only detour layer in its process).
	bool g_isDetouring;
	bool g_isUsingLocalBinary;

	VARIABLE_MEM(FileHandles, g_fileHandles);
	VARIABLE_MEM(ReaderWriterLock, g_fileHandlesLock);

#if UBA_STUB_BUILD
	void* g_fileHandlesStorage()     { return g_fileHandlesMem.data; }
	void* g_fileHandlesLockStorage() { return g_fileHandlesLockMem.data; }
#endif

	void InitFileHandles()
	{
		g_fileHandlesMem.Create();
		g_fileHandlesLockMem.Create();
	}

	const char* ResolveProcSelfFd(const char* pathname)
	{
		if (!pathname || !StartsWith(pathname, "/proc/self/fd/"))
			return pathname;
		const char* digits = pathname + 14;
		StringBuffer<16> fdStr;
		fdStr.Append(digits);
		u32 fd;
		if (!fdStr.Parse(fd))
			return pathname;
		ScopedReadLock lock(g_fileHandlesLock);
		auto findIt = g_fileHandles.find(int(fd));
		if (findIt == g_fileHandles.end())
			return pathname;
		FileObject* fo = findIt->second.fileObject;
		if (!fo || !fo->fileInfo || !fo->fileInfo->originalName)
			return pathname;
		return fo->fileInfo->originalName;
	}

	const char* ResolvePath(int dirfd, const char* pathname, StringBufferBase& temp)
	{
		if (pathname && *pathname == '/')
			return pathname;
		if (dirfd == AT_FDCWD)
			return pathname;
		ScopedReadLock lock(g_fileHandlesLock);
		auto findIt = g_fileHandles.find(dirfd);
		if (findIt == g_fileHandles.end())
			return nullptr;
		DetouredHandle& h = findIt->second;
		FileObject* fo = h.fileObject;
		if (!fo || !fo->fileInfo)
			return nullptr;
		FileInfo& info = *fo->fileInfo;
		temp.Append(info.originalName);
		if (pathname)
			temp.EnsureEndsWithSlash().Append(pathname);
		return temp.data;
	}

	// =========================================================================
	// GetFileAccessFlags / ToFilenameKey — pure helpers, no globals touched.
	// =========================================================================
	u8 GetFileAccessFlags(int flags)
	{
		u8 access = 0;
		if (!flags)
			access |= AccessFlag_Read;
		else if (flags & O_RDWR)
			access |= AccessFlag_Read | AccessFlag_Write;
		else if (flags & O_RDONLY)
			access |= AccessFlag_Read;
		else if (flags & O_WRONLY)
			access |= AccessFlag_Write;
		return access;
	}

	StringKey ToFilenameKey(const StringBufferBase& b) { return CaseInsensitiveFs ? ToStringKeyLower(b) : ToStringKey(b); }
	StringKey ToFilenameKey(StringView b)              { return CaseInsensitiveFs ? ToStringKeyLower(b) : ToStringKey(b); }

	// Posix files aren't compressed by UBA — always false. Defined here so the
	// stub can link Shared_GetFileAttributes (which references it).
	bool CouldBeCompressedFile(const StringView&) { return false; }

	SharedReadlinkAction Shared_prepareReadlink(const char* funcName, const char* pathname, char* buf, u64 bufsiz, u64& outLen, int& error)
	{
		if (!pathname || !buf || !bufsiz)
			return SharedReadlinkAction::Passthrough;

		auto copyOut = [&](const char* src, u64 srcLen) -> SharedReadlinkAction
		{
			UBA_ASSERTF(srcLen < bufsiz, TC("readlink buf too small (%llu < %llu) for %s"), bufsiz, srcLen + 1, pathname);
			memcpy(buf, src, srcLen);
			buf[srcLen] = 0;
			outLen = srcLen;
			DEBUG_LOG_DETOURED(funcName, "(%s) (%s) -> %llu", pathname, buf, outLen);
			return SharedReadlinkAction::Synthesized;
		};

		if (Equals(pathname, "/proc/self/exe"))
		{
			// Local: return the kernel-resolved binary path so self-locating launchers (py3-cmd, java, Go runtime) find their sibling resources.
			// Remote: agent's /proc/self/exe is a staging path; synthesize from g_virtualApplication instead.
			if (!g_runningRemote)
			{
#if PLATFORM_LINUX
				return SharedReadlinkAction::Passthrough;
#elif PLATFORM_MAC
				uint32_t sz = u32(bufsiz);
				if (_NSGetExecutablePath(buf, &sz) != 0)
					return SharedReadlinkAction::Passthrough;
				outLen = strlen(buf);
				DEBUG_LOG_DETOURED(funcName, "(%s) (%s) -> %llu", pathname, buf, outLen);
				return SharedReadlinkAction::Synthesized;
#else
				return SharedReadlinkAction::Passthrough;
#endif
			}
			return copyOut(g_virtualApplication.data, g_virtualApplication.count);
		}

		if (Equals(pathname, "/proc/self/cwd"))
		{
			u64 len = g_virtualWorkingDir.count;
			if (len > 1 && g_virtualWorkingDir.data[len - 1] == '/')
				--len;
			return copyOut(g_virtualWorkingDir.data, len);
		}

		if (StartsWith(pathname, "/proc/self/fd/"))
		{
			const char* original = ResolveProcSelfFd(pathname);
			if (original == pathname)
				return SharedReadlinkAction::Passthrough; // fd not tracked
			return copyOut(original, strlen(original));
		}

		// /proc/* (other than the cases above): kernel-authoritative; never
		// run UBA's dirtable lookup on these — that would issue
		// Rpc_UpdateDirectory("/proc/self") which the server rejects.
		if (StartsWith(pathname, "/proc/"))
			return SharedReadlinkAction::Passthrough;

		UBA_ASSERTF(!StartsWith(pathname, "/UEVFS"), TC("Need to devirtualize %s"), pathname);

		// VFS / remote: a tracked file lives in UBA's CAS, not as a real
		// symlink on the host. Return EINVAL ("exists but isn't a symlink")
		// so callers don't get spurious ENOENT from the kernel.
		if (g_runningRemote || IsVfsEnabled())
		{
			StringBuffer<> fixedPath;
			if (FixPath(fixedPath, pathname) && CanDetour2(fixedPath))
			{
				StringBuffer<> devirtualized(fixedPath);
				DevirtualizePath(devirtualized);
				FileAttributes fileAttr;
				Shared_GetFileAttributes(fileAttr, devirtualized);
				if (fileAttr.exists)
				{
					error = EINVAL;
					DEBUG_LOG_DETOURED(funcName, "(%s) -> -1 (EINVAL, VFS regular file not a symlink)", pathname);
					return SharedReadlinkAction::Error;
				}
			}
		}

		return SharedReadlinkAction::Passthrough;
	}

	SharedDeleteAction Shared_prepareDelete(const char* funcName, const char* pathname, int& error, StringBufferBase& fixedNameOut)
	{
		pathname = ResolveProcSelfFd(pathname);
		FixPath(fixedNameOut, pathname);
		DevirtualizePath(fixedNameOut);
		StringBufferBase& fixedName = fixedNameOut;

		if (!CanDetour2(fixedName))
			return SharedDeleteAction::Passthrough;

		StringKey fileNameKey = ToFilenameKey(fixedName);

		DirectoryTableEntryInformation entryInfo;
		if (!Rpc_GetEntryInformation(entryInfo, fileNameKey, fixedName, false))
		{
			DEBUG_LOG_DETOURED(funcName, "(DIRTABLE) %s (%s) -> Error (ENOENT)", pathname, fixedName.data);
			error = ENOENT;
			return SharedDeleteAction::Error;
		}

		// Mirror kernel spec: unlink / unlinkat-without-AT_REMOVEDIR on a
		// directory must return EISDIR. Without this, callers like Go's
		// os.RemoveAll trust the phantom "0" we'd otherwise return and skip
		// their recursive-cleanup branch — leaving stale on-disk content
		// inside a dir that DIRTABLE thinks is gone. The detour must only
		// claim success when it's confident the op would succeed; rejecting
		// dirs here keeps the rmdir / RemoveDirectory path the only way to
		// remove a directory entry.
		if (IsDirectory(entryInfo.attributes))
		{
			DEBUG_LOG_DETOURED(funcName, "(DIRTABLE) %s (%s) -> Error (EISDIR)", pathname, fixedName.data);
			error = EISDIR;
			return SharedDeleteAction::Error;
		}

		u32 closeId = 0;
		DirTableSize directoryTableSize;
		{
			RPC_MESSAGE(DeleteFile, deleteFile);
			writer.WriteString(fixedName);
			writer.WriteStringKey(fileNameKey);
			writer.WriteU32(closeId);
			BinaryReader reader = writer.Flush();
			// Drain the response fields the host writes (kept in the wire
			// format for backward compatibility / debugging) but do NOT
			// surface result/errorCode to the caller. By the time we get
			// here, the dirtable said this path exists, so the caller has
			// already validated success. The host's actual disk delete
			// might fail internally (e.g. uba::DeleteFileW returning
			// ENOTEMPTY because of stale on-disk content the dirtable
			// doesn't know about) — that is a host-internal concern, not
			// something we expose to the detoured process. The overlay is
			// already updated by RegisterOverlayDelete on the host so the
			// dirtable view stays consistent: future stats see "deleted".
			reader.ReadBool();
			reader.ReadU32();
			directoryTableSize = FromU64(reader.ReadU64());
		}

		g_directoryTable.ParseDirectoryTable(directoryTableSize);
		g_mappedFileTable.SetDeleted(fileNameKey, fixedName.data, true);

		DEBUG_LOG_DETOURED(funcName, "%s (%s) -> 0", pathname, fixedName.data);
		return SharedDeleteAction::Success;
	}

	int Shared_fchdir(int fd, int& error)
	{
		ScopedReadLock lock(g_fileHandlesLock);
		auto it = g_fileHandles.find(fd);
		if (it == g_fileHandles.end())
		{
			error = 9; // EBADF
			DEBUG_LOG_TRUE("fchdir", "fd=%d -> -1 (EBADF, untracked)", fd);
			return -1;
		}
		FileObject* fo = it->second.fileObject;
		if (!fo || !fo->fileInfo || !fo->fileInfo->originalName)
		{
			error = 9; // EBADF
			DEBUG_LOG_TRUE("fchdir", "fd=%d -> -1 (EBADF, no fileInfo)", fd);
			return -1;
		}
		const char* path = fo->fileInfo->originalName;
		lock.Leave();
		return Shared_chdir("fchdir", path, error);
	}

	const char* StrError(int res, int error)
	{
		if (res != -1)
			return "Success";
		return strerror(error);
	}

	DetouredHandle& CreateFileTableEntry(int fd, const SharedOpenPrep& prep, bool isDirectory, const char* funcName, const char* hint)
	{
		UBA_ASSERT(prep.fileInfo);
		ScopedWriteLock lock(g_fileHandlesLock);
		auto insres = g_fileHandles.insert({ fd, DetouredHandle() });
		UBA_ASSERTF(insres.second, TC("File handle %i already added. %s (%s)"), fd, funcName, hint);
		DetouredHandle& h = insres.first->second;
		auto fo = new FileObject();
		fo->closeId = prep.closeId;
		fo->fileInfo = prep.fileInfo;
		fo->desiredAccess = prep.desiredAccess;
		fo->isDirectory = isDirectory;
		h.fileObject = fo;
		return h;
	}

	int Shared_chdir(const char* func, const char* path, int& error)
	{
		size_t pathlen = strlen(path);
		if (pathlen >= g_virtualWorkingDir.capacity)
		{
			error = ENAMETOOLONG;
			DEBUG_LOG_TRUE(func, "(TOO_LONG) %s -> -1", path);
			return -1;
		}
		StringBuffer<> fixedName;
		FixPath(fixedName, StringView(path, pathlen));
		UBA_ASSERT(fixedName.count < g_virtualWorkingDir.capacity);

		memcpy(g_virtualWorkingDir.data, fixedName.data, fixedName.count + 1);
		g_virtualWorkingDir.count = fixedName.count;
#if !UBA_STUB_BUILD
		// Some glibc-using tools read PWD directly instead of
		// calling getcwd. Keep it in sync on the LD_PRELOAD path.
		// The static-stub build has no glibc / setenv.
		setenv("PWD", g_virtualWorkingDir.data, 1);
#endif
		g_virtualWorkingDir.EnsureEndsWithSlash();
		DEBUG_LOG_TRUE(func, "%s -> 0", fixedName.data);
		return 0;
	}

	int ProcessCreator::SendMessage(MessageType messageType, const char* messageName, const char* path, char* const argv[], char* const envp[], bool fixupPath, bool isExec)
	{
		fixedArgv = argv;

		auto prefixArgv = [&](u32 prefixCount, u32 skipCount)
			{
				UBA_ASSERT(fixedArgv != tempArgv.data());
				u32 count = 0;
				for (int i = skipCount; argv[i]; ++i)
					++count;
				tempArgv.resize(count + prefixCount + 1);
				for (int i = skipCount; argv[i]; ++i)
					tempArgv[i - skipCount + prefixCount] = argv[i];
				tempArgv[count + prefixCount] = nullptr;
				fixedArgv = (char* const*)tempArgv.data();
			};

		if (fixupPath)
		{
			if (!path || !*path)
				FixPath(result, argv[0]);
			else
				FixPath(result, path);

			DevirtualizePath(result);
			path = result.data;

			// If the executable is a shell script, wrap it with an explicit
			// interpreter so the kernel doesn't need to parse the shebang
			// — and so UBA's virtual FS interception doesn't prevent the
			// script from being opened by the kernel's exec path. Use
			// /bin/bash rather than /bin/sh because Android's build
			// scripts (e.g. build/soong/scripts/strip.sh) declare
			// #!/bin/bash and use bash-only features like
			// `set -o pipefail`. On distros where /bin/sh is dash
			// (Debian/Ubuntu), running these scripts through /bin/sh
			// fails immediately with "Illegal option -o pipefail" before
			// any real work. /bin/bash is universally available on the
			// systems UBA targets, and bash respects sh-mode behavior
			// when invoked with sh-only inputs.
			u32 plen = result.count;
			if (plen >= 3 && result.data[plen-3] == '.' && result.data[plen-2] == 's' && result.data[plen-1] == 'h')
			{
				prefixArgv(2, 1);
				tempArgv[0] = "/bin/bash";
				tempArgv[1] = path; // the .sh script (still in result.data)
				path = "/bin/bash";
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

		RPC_MESSAGE2(messageType, messageName, createProcess);
		writer.WriteString(path); // Application
		writer.WriteLongString(cmdLineWithoutApplication, CommunicationMemSize - 4096);
		writer.WriteString(g_virtualWorkingDir); // Current dir
		writer.WriteBool(false); // Start suspended
		writer.WriteBool(true); // Is child

		BinaryReader reader = writer.Flush();
		processId = reader.ReadU32();

		if (!processId)
		{
			DEBUG_LOG("Rpc %s failed for application %s", messageName, path);
			// Two callers reach this:
			//   - Disconnected session (rare; the worker is dying anyway).
			//   - Host saw PrepareProcess fail because the binary file does
			//     not exist (Python's _posixsubprocess.fork_exec PATH walk
			//     calls execve once per candidate; most return ENOENT).
			// Returning -ENOENT (= -2) lets the LD_PRELOAD execve wrapper
			// translate it to errno=ENOENT so the caller's PATH-walk loop
			// continues to the next candidate. Stub callers receive the
			// same negative errno and translate identically.
			return -ENOENT;
		}

		StringBuffer<1024> temp;

		rulesStr = temp.Append("UBA_RULES=").AppendValue(reader.ReadU32()).ToStringAndClear();

		StringBuffer<256> detoursLibPath;
		reader.ReadString(detoursLibPath);

		virtualApplication = reader.ReadString();

		currentDir = temp.Append("UBA_CWD=").ReadString(reader).ToStringAndClear();
		realApplication = reader.ReadString();

		#if UBA_USE_NATIVE_MAC_SEMAPHORES
		pidVar = temp.Append("UBA_PID=").AppendValue(reader.ReadU32()).ToStringAndClear();
		#endif

		comIdVar = temp.Append("UBA_COMID=").AppendValue(reader.ReadU64()).Append('+').AppendValue(reader.ReadU32()).ToStringAndClear();
		logFile = temp.Append("UBA_LOGFILE=").ReadString(reader).ToStringAndClear();
		RPC_MESSAGE_END;

		// Shebang?
		StringView sv(realApplication);
		if (!sv.GetFileName().Equals(ToView(path).GetFileName()) && !sv.Contains("/1111/")) // TODO: This will break if application is BOTH a patched binary and a sheback
		{
			DEBUG_LOG("Application is a shebang (%s -> %s)", path, virtualApplication.c_str());
			prefixArgv(1, 0);
			tempArgv[0] = virtualApplication.c_str();
		}

		#if PLATFORM_LINUX
		constexpr auto libPathName = TCV("LD_LIBRARY_PATH=");
		#else
		constexpr auto libPathName = TCV("DYLD_LIBRARY_PATH=");
		#endif

		StringView callerLibPath;
		bool hasLdPreload = false;
		bool hasTmpDir = false;

		for (u32 i = 0; envp[i]; ++i)
		{
			if (StartsWith(envp[i], "UBA_")) // Remove all  UBA_ variables. On some distros they are removed and some not.. easier to just redo
				continue;

			if (StartsWith(envp[i], libPathName.data, false))
			{
				callerLibPath = ToView(envp[i]).Skip(libPathName.count);
				continue;
			}
			hasLdPreload = hasLdPreload || StartsWith(envp[i], "LD_PRELOAD=", false);
			hasTmpDir = hasTmpDir || StartsWith(envp[i], "TMPDIR=", false);

			envvars.push_back(envp[i]);
		}

		{
			temp.Append(libPathName);
			bool isFirst = true;
			auto append = [&](StringView s) { if (!isFirst) temp.Append(':'); temp.Append(s); isFirst = false; };
			if (!callerLibPath.Contains(detoursLibPath))
				append(detoursLibPath);
			if (g_runningRemote && !callerLibPath.Contains(realApplication))
				append(ToView(realApplication).GetPath());
			if (callerLibPath.count) // TODO: DO WE REALLY WANT THIS? We will end up with the parent's directory path as well
				append(callerLibPath);
			ldLibraryPath = temp.ToStringAndClear();
		}

		if (g_runningRemote)
			envvars.push_back("UBA_REMOTE=1");

		// EnvLookup against envp[] instead of getenv() so this code works in
		// the static stub (no libc). LD_PRELOAD also forwards through envp,
		// so behaviour is identical.
		const char* sessionProc = EnvLookup(envp, "UBA_SESSION_PROCESS=");
		envvars.push_back((sessionProcess = temp.Append("UBA_SESSION_PROCESS=").Append(sessionProc ? sessionProc : "").ToStringAndClear()).data());

		if (!hasLdPreload)
			envvars.push_back("LD_PRELOAD=libUbaDetours.so");

		if (!hasTmpDir)
		{
			const char* tmpdirEnv = EnvLookup(envp, "TMPDIR=");
			envvars.push_back((tmpDir = temp.Append(TCV("TMPDIR=")).Append(tmpdirEnv ? tmpdirEnv : "").ToStringAndClear()).data());
		}

		UBA_ASSERT(!g_runningRemote || !ldLibraryPath.empty());

		envvars.push_back(comIdVar.data());
		envvars.push_back(currentDir.data());
		envvars.push_back(rulesStr.data());
		envvars.push_back(logFile.data());
		envvars.push_back(ldLibraryPath.data());

		if (isExec)
			envvars.push_back("UBA_EXEC=1");
		//envvars.push_back("LD_DEBUG=bindings");
		//envvars.push_back("LD_DEBUG=libs");

		#if UBA_USE_NATIVE_MAC_SEMAPHORES
		envvars.push_back(pidVar.data);
		#endif

		envvars.push_back(nullptr);

		#if 0
		DEBUG_LOG("SPAWNING %s", envvars.data()[0]);
		for (int i=1;envvars.data()[i]; ++i)
			DEBUG_LOG("env: %s", envvars.data()[i]);
		#endif

		return 0;
	}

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

	pid_t Shared_fork()
	{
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

		pid_t pid = uba_real_fork();

		// Without this barrier bash sometimes fails to start downstream after fork.
		__asm__ volatile("" ::: "memory");

		if (pid == 0)
		{
			uba_real_prctl_pdeathsig();

			#if UBA_DEBUG_LOG_ENABLED
			g_debugLogPath.Clear().Append(logFile);
			g_debugFile = (FileHandle)uba_real_open(logFile.data, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, S_IRUSR | S_IWUSR);
			#endif

			DEBUG_LOG(TC("FORKED pid: %i"), (int)uba_real_getpid());

			// Inline parse of "<u64-uid>+<u32-offset>" — stub has no libc strtoul.
			const char* plusIndex = comId.First('+');
			u64 comIdUid = 0;
			for (const char* p = comId.data; p < plusIndex; ++p)
			{
				if (*p < '0' || *p > '9')
				{
					DEBUG_LOG(TC("Shared_fork: bad uid digit in comId: %s"), comId.data);
					return -1;
				}
				comIdUid = comIdUid * 10u + (u64)(*p - '0');
			}
			u32 comIdOffset = 0;
			for (const char* p = plusIndex + 1; *p >= '0' && *p <= '9'; ++p)
				comIdOffset = comIdOffset * 10u + (u32)(*p - '0');

			// Inline build of "/uba_<hex_uid>" matching AppendPrefixAndValue (2 hex/byte, stops at 0).
			char comIdName[64];
			{
				const char prefix[] = "/uba_";
				const char hexChars[] = "0123456789abcdef";
				u32 idx = 0;
				for (u32 k = 0; k < sizeof(prefix) - 1; ++k)
					comIdName[idx++] = prefix[k];
				u64 v = comIdUid;
				for (int i = 0; i < 8; ++i)
				{
					comIdName[idx++] = hexChars[(v >> 4) & 0xf];
					comIdName[idx++] = hexChars[v & 0xf];
					v = v >> 8;
					if (v == 0)
						break;
				}
				comIdName[idx] = 0;
			}

			g_comFd = uba_real_shm_open(comIdName, O_RDWR, S_IRUSR | S_IWUSR);
			if (g_comFd == -1)
			{
				DEBUG_LOG(TC("Shared_fork: shm_open failed for %s"), comIdName);
				return -1;
			}

			u8* rptr = (u8*)uba_real_mmap_shared(g_comFd, CommunicationMemSize, (off_t)comIdOffset);
			if (rptr == MAP_FAILED)
			{
				DEBUG_LOG(TC("Shared_fork: mmap failed for fd=%d"), g_comFd);
				return -1;
			}

			uba_real_fcntl_setfd(g_comFd, FD_CLOEXEC); // Keep grandchildren from inheriting this fd.

			g_messageMappingMem = rptr;
			g_cancelEvent = ((SharedEvent*)rptr);
			g_readEvent   = ((SharedEvent*)rptr) + 1;
			g_writeEvent  = ((SharedEvent*)rptr) + 2;
			g_messageMappingMem += sizeof(SharedEvent) * 3;

			// TODO: Implement this
			// We need to track files with closeId over forks (posix_spawn too?)
#if 0
			for (auto it=g_fileHandles.begin(); it!=g_fileHandles.end();)
			{
				if (kv.second.fileObject->closeId == 0)
					it = g_fileHandles.erase(it);
				else
					++it;
			}
			if (!g_fileHandles.empty())
			{
				RPC_MESSAGE(InheritFiles, createProcess);
				for (auto& kv : g_fileHandles)
					writer.WriteU32(kv.second.fileObject->closeId);
				writer.WriteU32(0);
				writer.Flush();
			}
#else
			g_fileHandles.clear();
#endif
		}
		else
		{
			SendStartProcess(childProcessId, pid, true, 0);
			DEBUG_LOG("         Process forked (child pid: %i)", pid);
		}

		return pid;
	}
}