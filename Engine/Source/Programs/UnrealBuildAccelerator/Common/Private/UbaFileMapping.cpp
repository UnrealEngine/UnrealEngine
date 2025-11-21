// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaFileMapping.h"
#include "UbaBottleneck.h"
#include "UbaDirectoryIterator.h"
#include "UbaProcessStats.h"

#if !PLATFORM_WINDOWS
#include <sys/file.h>
#endif

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace uba
{
	#if UBA_DEBUG_FILE_MAPPING
	Futex g_fileMappingsLock;
	struct DebugFileMapping { TString hint; Atomic<u64> viewCount = 0; };
	UnorderedMap<HANDLE, DebugFileMapping> g_fileMappings;
	UnorderedMap<const void*, HANDLE> g_viewMappings;
	#endif

	bool g_memoryLockEnabled;

#if PLATFORM_WINDOWS
	Bottleneck& g_createFileHandleBottleneck = *new Bottleneck(8); // Allocated and leaked just to prevent shutdown asserts in debug

	HANDLE asHANDLE(FileHandle fh);

	HANDLE InternalCreateFileMappingW(Logger& logger, HANDLE hFile, DWORD flProtect, DWORD dwMaximumSizeHigh, DWORD dwMaximumSizeLow, LPCWSTR lpName, const tchar* hint)
	{
		HANDLE res;
		if (flProtect == PAGE_READWRITE)
		{
			// Experiment to try to prevent lock happening on AWS servers when lots of helpers are sending back obj files.
			Timer timer;
			BottleneckScope bs(g_createFileHandleBottleneck, timer);
			res = ::CreateFileMappingW(hFile, NULL, flProtect, dwMaximumSizeHigh, dwMaximumSizeLow, lpName);
		}
		else
			res = ::CreateFileMappingW(hFile, NULL, flProtect, dwMaximumSizeHigh, dwMaximumSizeLow, lpName);

		#if UBA_DEBUG_FILE_MAPPING
		if (res)
		{
			SCOPED_FUTEX(g_fileMappingsLock, lock);
			auto insres = g_fileMappings.try_emplace(res, hint);(void)insres;
			UBA_ASSERT(insres.second);
			//logger.Info(TC("FILEMAPPING CREAT: %s %llu (%llu)"), hint, u64(res), g_fileMappings.size());
		}
		#endif

		return res;
	}
#else
	int asFileDescriptor(FileHandle fh);

	Futex g_mappingUidCounterLock;
	Atomic<u64> g_mappingUidCounter = 0;
#endif

	FileMappingHandle CreateMemoryMappingW(Logger& logger, u32 flProtect, u64 maxSize, const tchar* name, const tchar* hint)
	{
		ExtendedTimerScope ts(KernelStats::GetCurrent().createFileMapping);
#if PLATFORM_WINDOWS
		return { 0, InternalCreateFileMappingW(logger, INVALID_HANDLE_VALUE, flProtect, (DWORD)ToHigh(maxSize), ToLow(maxSize), name, hint) };
#else
		UBA_ASSERT(!name);
		UBA_ASSERT((flProtect & (~u32(PAGE_READWRITE | SEC_RESERVE))) == 0);

		// Since we need to not leak file mappings we use files as a trick to know which ones are used and not
		StringBuffer<64> lockDir;
		lockDir.Append("/tmp/uba_shm_locks");

		SCOPED_FUTEX(g_mappingUidCounterLock, lock);
		if (!g_mappingUidCounter)
		{
			// Create dir
			if (mkdir(lockDir.data, 0777) == -1)
				if (errno != EEXIST)
				{
					logger.Error(TC("Failed to create %s for memory mapping (%s)"), lockDir.data, strerror(errno));
					return {};
				}

			// Clear out all orphaned shm_open
			TraverseDir(logger, lockDir,
				[&](const DirectoryEntry& e)
				{
					u32 uid = strtoul(e.name, nullptr, 10);

					StringBuffer<128> lockFile;
					lockFile.Append(lockDir).EnsureEndsWithSlash().Append(e.name);
					int lockFd = open(lockFile.data, O_RDWR, S_IRUSR | S_IWUSR | O_CLOEXEC);
					if (lockFd == -1)
					{
						if (errno == EPERM)
						{
							g_mappingUidCounter = uid;
							return;
						}
						logger.Warning("Failed to open %s for memory mapping (%s)", lockFile.data, strerror(errno));
						UBA_ASSERTF(false, "Failed to open %s (%s)", lockFile.data, strerror(errno));
						return;
					}

					if (flock(lockFd, LOCK_EX | LOCK_NB) == 0)
					{
						StringBuffer<64> uidName;
						GetMappingHandleName(uidName, uid);
						if (shm_unlink(uidName.data) == 0)
							;// logger.Info("Removed old shared memory %s", uidName.data);
						remove(lockFile.data);
					}
					else
					{
						g_mappingUidCounter = uid;
					}
					close(lockFd);
				});

			if (g_mappingUidCounter)
				logger.Info("Starting shared memory files at %u", g_mappingUidCounter.load());
		}
		lock.Leave();

		// Let's find a free shm name
		StringBuffer<128> lockFile;
		u64 uid;
		int shmFd;
		int lockFd;

		int retryCount = 4;
		while (true)
		{
			uid = ++g_mappingUidCounter;

			lockFile.Clear().Append(lockDir).EnsureEndsWithSlash().AppendValue(uid);

			lockFd = open(lockFile.data, O_CREAT | O_RDWR | O_NOFOLLOW | O_EXCL, S_IRUSR | S_IWUSR | O_CLOEXEC);
			if (lockFd == -1)
			{
				if (errno == EEXIST)
					continue;
				logger.Warning(TC("Failed to open/create %s (%s)"), lockFile.data, strerror(errno));
				UBA_ASSERTF(false, "Failed to open/create %s (%s)", lockFile.data, strerror(errno));
				continue;
			}

			if (flock(lockFd, LOCK_EX | LOCK_NB) != 0) // Some other process is using this one
			{
				close(lockFd);
				continue;
			}

			StringBuffer<64> uidName;
			GetMappingHandleName(uidName, uid);

			int oflags = O_CREAT | O_RDWR | O_NOFOLLOW | O_EXCL;
			shmFd = shm_open(uidName.data, oflags, S_IRUSR | S_IWUSR);
			if (shmFd != -1)
				break;

			bool retry = retryCount-- > 0;

			int err = errno;
			auto logType = retry ? LogEntryType_Warning : LogEntryType_Error;
			logger.Logf(logType, TC("Failed to create shm %s after getting lock-file %s (%s)"), uidName.data, lockFile.data, strerror(err));

			if (retry)
				continue;

			remove(lockFile.data);
			close(lockFd);
			SetLastError(err);
			return {};
		}

		if (maxSize != 0)
		{
			if (ftruncate(shmFd, (s64)maxSize) == -1)
			{
				SetLastError(errno);
				close(shmFd);
				remove(lockFile.data);
				close(lockFd);
				//UBA_ASSERTF(false, "Failed to truncate file mapping '%s' to size %llu (%s)", name, maxSize, strerror(errno));
				return {};
			}
		}
		SetLastError(0);
		return { shmFd, lockFd, uid };
#endif
	}

	FileMappingHandle CreateFileMappingW(Logger& logger, FileHandle file, u32 protect, u64 maxSize, const tchar* hint)
	{
		ExtendedTimerScope ts(KernelStats::GetCurrent().createFileMapping);
#if PLATFORM_WINDOWS
		return { 0, InternalCreateFileMappingW(logger, asHANDLE(file), protect, (DWORD)ToHigh(maxSize), ToLow(maxSize), NULL, hint) };
#else
		FileMappingHandle h;
		int fd = asFileDescriptor(file);
		if (maxSize && (protect & (~PAGE_READONLY)) != 0)
		{
#if PLATFORM_MAC // For some reason lseek+write does not work on apple silicon platform
			if (ftruncate(fd, maxSize) == -1)
			{
				logger.Error("ftruncate to %llu on fd %i failed for %s: %s\n", maxSize, fd, hint, strerror(errno));
				return h;
			}
#else
			if (lseek(fd, maxSize - 1, SEEK_SET) != maxSize - 1)
			{
				logger.Error("lseek to %llu failed for %s: %s\n", maxSize - 1, hint, strerror(errno));
				return h;
			}

			errno = 0;
			int res = write(fd, "", 1);
			if (res != 1)
			{
				logger.Error("write one byte at %llu on fd %i (%s) failed (res: %i): %s\n", maxSize - 1, fd, hint, res, strerror(errno));
				return h;
			}
#endif
		}

		h.shmFd = fd;
		return h;
#endif
	}

	static void InternalDiscard(Logger& logger, u8* mem, u64 size, const tchar* from, const tchar* hint)
	{
#if PLATFORM_WINDOWS
		u64 stepSize = 16ull*1024*1024*1024; // Extremely large.. here to test if it is faster to do multiple calls
		u64 left = size;
		while (left)
		{
			u64 toDiscard = Min(left, stepSize);
			DWORD res = DiscardVirtualMemory(mem, AlignUp(toDiscard, 4*1024));
			if (res != ERROR_SUCCESS)
				logger.Warning(TC("%s - Failed to discard memory (%s) (%u)"), from, hint, res);
			mem += toDiscard;
			left -= toDiscard;
		}
#endif
	}

	u8* MapViewOfFile(Logger& logger, FileMappingHandle fileMappingObject, u32 desiredAccess, u64 offset, u64 bytesToMap, bool allowDiscard)
	{
		ExtendedTimerScope ts(KernelStats::GetCurrent().mapViewOfFile);
#if PLATFORM_WINDOWS
		u8* res = (u8*)::MapViewOfFile(fileMappingObject.mh, desiredAccess, (DWORD)ToHigh(offset), ToLow(offset), bytesToMap);
		if (!res)
			return nullptr;
		if (allowDiscard)
			InternalDiscard(logger, res, bytesToMap, TC("MapViewOfFile"), TC(""));
#else
		int prot = 0;
		if (desiredAccess & FILE_MAP_READ)
			prot |= PROT_READ;
		if (desiredAccess & FILE_MAP_WRITE)
			prot |= PROT_WRITE;
		UBA_ASSERT(fileMappingObject.IsValid());
		int shmFd = fileMappingObject.shmFd;
		void* rptr = mmap(NULL, bytesToMap, prot, MAP_SHARED, shmFd, s64(offset));
		if (rptr == MAP_FAILED)
		{
			SetLastError(errno);
			return nullptr;
		}
		u8* res = (u8*)rptr;
		//UBA_ASSERTF(false, "Failed to map file with fd %i, desiredAccess %u offset %llu, bytesToMap %llu (%s)", fd, desiredAccess, offset, bytesToMap, strerror(errno));
#endif

		#if UBA_DEBUG_FILE_MAPPING
		{
			SCOPED_FUTEX(g_fileMappingsLock, lock);
			auto findIt = g_fileMappings.find(fileMappingObject.mh);
			UBA_ASSERTF(findIt != g_fileMappings.end(), TC("Mapping nonexisting handle: %llu"), u64(fileMappingObject.mh));
			auto insres = g_viewMappings.try_emplace(res, fileMappingObject.mh);
			UBA_ASSERT(insres.second);
			++findIt->second.viewCount;
		}
		#endif

		return res;
	}

	bool MapViewCommit(Logger& logger, void* address, u64 size, bool allowDiscard)
	{
#if PLATFORM_WINDOWS
		ExtendedTimerScope ts(KernelStats::GetCurrent().virtualAlloc);
		if (!::VirtualAlloc(address, size, MEM_COMMIT, PAGE_READWRITE))
			return false;
		if (allowDiscard)
			InternalDiscard(logger, (u8*)address, size, TC("MapViewCommit"), TC(""));
		return true;
#else
		return true;
#endif
	}

	bool UnmapViewOfFile(Logger& logger, const void* address, u64 bytesToUnmap, const tchar* hint, bool allowDiscard)
	{
		if (!address)
			return true;

		ExtendedTimerScope ts(KernelStats::GetCurrent().unmapViewOfFile);

		#if UBA_DEBUG_FILE_MAPPING
		{
			SCOPED_FUTEX(g_fileMappingsLock, lock);
			auto findIt = g_viewMappings.find(address);
			UBA_ASSERT(findIt != g_viewMappings.end());
			auto findIt2 = g_fileMappings.find(findIt->second);
			g_viewMappings.erase(findIt);
			UBA_ASSERTF(findIt2 != g_fileMappings.end(), TC("Unmap nonexisting handle: %llu"), u64(findIt->second));
			--findIt2->second.viewCount;
		}
		#endif

#if PLATFORM_WINDOWS
		if (allowDiscard)
			InternalDiscard(logger, (u8*)address, bytesToUnmap, TC("UnmapViewOfFile"), hint);
		return ::UnmapViewOfFile(address);
#else
		UBA_ASSERTF(bytesToUnmap, TC("bytesToUnmap is zero unmapping %p (%s)"), address, hint);
		if (munmap((void*)address, bytesToUnmap) == 0)
			return true;
		UBA_ASSERT(false);
		return false;
#endif
	}

	void DiscardFileMapping(Logger& logger, FileMappingHandle h, u64 size, const tchar* hint)
	{
		#if PLATFORM_WINDOWS
		void* mem = MapViewOfFile(logger, h, FILE_MAP_WRITE|FILE_MAP_READ, 0, size, true);
		UnmapViewOfFile(logger, mem, size, TC(""));
		#endif
	}

	bool CloseFileMapping(Logger& logger, FileMappingHandle h, const tchar* hint)
	{
		if (!h.IsValid())
			return true;

		#if UBA_DEBUG_FILE_MAPPING
		SCOPED_FUTEX(g_fileMappingsLock, lock);
		auto findIt = g_fileMappings.find(h.mh);
		UBA_ASSERTF(findIt != g_fileMappings.end(), TC("Handle: %llu"), u64(h.mh));
		UBA_ASSERTF(!findIt->second.viewCount.load(), TC("Closing file mapping with %llu open views (%s)"), findIt->second.viewCount.load(), findIt->second.hint.c_str());
		logger.Info(TC("FILEMAPPING CLOSE: %s %llu (%llu)"), findIt->second.hint.c_str(), u64(h.mh), g_fileMappings.size() - 1);
		g_fileMappings.erase(findIt);
		#endif

#if PLATFORM_WINDOWS
		if (h.fh)
			CloseHandle(h.fh);
		return CloseHandle(h.mh);
#else
		if (h.uid == ~u64(0))
			return true;
		if (close(h.shmFd) != 0)
			UBA_ASSERTF(false, "Failed to close file mapping (%s)", strerror(errno));

		StringBuffer<64> uidName;
		GetMappingHandleName(uidName, h.uid);
		if (shm_unlink(uidName.data) != 0)
		{
			SetLastError(errno);
			UBA_ASSERTF(false, "Failed to unlink %s (%s)", uidName.data, strerror(errno));
			return false;
		}

		StringBuffer<128> lockFile;
		lockFile.Append("/tmp/uba_shm_locks").EnsureEndsWithSlash().AppendValue(h.uid);
		remove(lockFile.data);
		close(h.lockFd);
		return true;
#endif
	}

	bool DuplicateFileMapping(Logger& logger, ProcHandle sourceProcessHandle, FileMappingHandle source, ProcHandle targetProcessHandle, FileMappingHandle& targetHandle, u32 dwDesiredAccess, bool bInheritHandle, u32 dwOptions, const tchar* hint)
	{
#if PLATFORM_WINDOWS
		if (!DuplicateHandle((HANDLE)sourceProcessHandle, source.mh, (HANDLE)targetProcessHandle, &targetHandle.mh, dwDesiredAccess, bInheritHandle, dwOptions))
			return false;
		if (source.fh)
			if (!DuplicateHandle((HANDLE)sourceProcessHandle, source.fh, (HANDLE)targetProcessHandle, &targetHandle.fh, dwDesiredAccess, bInheritHandle, dwOptions))
				return false;
#else
		UBA_ASSERT(false);
		if (true)
			return false;
#endif

		#if UBA_DEBUG_FILE_MAPPING
		{
			SCOPED_FUTEX(g_fileMappingsLock, lock);
			auto insres = g_fileMappings.try_emplace(targetHandle.mh, hint);(void)insres;
			UBA_ASSERT(insres.second);
			//logger.Info(TC("FILEMAPPING DUPLI: %s %llu (%llu)"), hint, targetHandle.mh, g_fileMappings.size());
		}
		#endif

		return true;
	}

	void MapMemoryCopy(void* dest, const void* source, u64 size)
	{
		auto& stats = KernelStats::GetCurrent();
		ExtendedTimerScope ts(stats.memoryCopy);
		stats.memoryCopy.bytes += size;
		memcpy(dest, source, size);
	}

	void SetMemoryWorkingSet(Logger& logger, u64 minWorkingSet)
	{
		if (!SetMemoryWorkingSet(minWorkingSet))
		{
			LogEntryType type = LogEntryType_Detail;
			#if UBA_DEBUG
			type = LogEntryType_Error;
			#endif
			logger.Logf(type, TC("Failed to set memory working set (%s)"), LastErrorToText().data);
			return;
		}

		logger.Detail(TC("MemoryWorkingSet min set to %s"), BytesToText(minWorkingSet).str);
		g_memoryLockEnabled = true;
	}

	void LockMemory(Logger& logger, void* dest, u64 size, const tchar* hint)
	{
		if (!g_memoryLockEnabled)
			return;

		#if PLATFORM_WINDOWS
		if (!VirtualLock(dest, size))
		{
			g_memoryLockEnabled = false;
			LogEntryType type = LogEntryType_Detail;
			#if UBA_DEBUG
			type = LogEntryType_Error;
			#endif
			logger.Logf(type, TC("LockMemory of %s failed for %s (%s)"), BytesToText(size).str, hint, LastErrorToText().data);
		}
		#endif
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	FixedSizeFileMappingAllocator::FixedSizeFileMappingAllocator(Logger& logger, const tchar* name)
	:	m_logger(logger)
	,	m_name(name)
	{
	}

	FixedSizeFileMappingAllocator::~FixedSizeFileMappingAllocator()
	{
		if (m_mappingHandle.IsValid())
			CloseFileMapping(m_logger, m_mappingHandle, TC("FixedSizeFileMappingAllocator"));
	}

	bool FixedSizeFileMappingAllocator::Init(u64 blockSize, u64 capacity)
	{
		m_mappingHandle = uba::CreateMemoryMappingW(m_logger, PAGE_READWRITE|SEC_RESERVE, capacity, nullptr, TC("FixedSizeFileMappingAllocator"));
		if (!m_mappingHandle.IsValid())
			return m_logger.Error(TC("%s - Failed to create memory map with capacity %llu (%s)"), m_name, capacity, LastErrorToText().data);

		m_blockSize = blockSize;
		m_capacity = capacity;
		return true;
	}

	FileMappingAllocation FixedSizeFileMappingAllocator::Alloc(const tchar* hint)
	{
		SCOPED_FUTEX(m_mappingLock, lock);

		u64 index = m_mappingCount;
		bool needCommit = false;
		if (!m_availableBlocks.empty())
		{
			auto it = m_availableBlocks.begin();
			index = *it;
			m_availableBlocks.erase(it);
		}
		else
		{
			++m_mappingCount;
			needCommit = true;
		}
		lock.Leave();

		u64 offset = index*m_blockSize;
		u8* data = MapViewOfFile(m_logger, m_mappingHandle, FILE_MAP_READ|FILE_MAP_WRITE, offset, m_blockSize);
		if (!data)
		{
			if (m_capacity < m_mappingCount*m_blockSize)
				m_logger.Error(TC("%s - Out of capacity (%llu) need to bump capacity for %s (%s)"), m_name, m_capacity, hint, LastErrorToText().data);
			else
				m_logger.Error(TC("%s - Alloc failed to map view of file for %s (%s)"), m_name, hint, LastErrorToText().data);
			return { {}, 0, 0 };
		}

		if (needCommit)
		{
			if (!MapViewCommit(m_logger, data, m_blockSize, true))
			{
				m_logger.Error(TC("%s - Failed to allocate memory for %s (%s)"), m_name, hint, LastErrorToText().data);
				return { {}, 0, 0 };
			}
		}
		LockMemory(m_logger, data, m_blockSize, hint);

		return {m_mappingHandle, offset, data};
	}

	void FixedSizeFileMappingAllocator::Free(FileMappingAllocation allocation)
	{
		UBA_ASSERT(allocation.handle == m_mappingHandle);
		if (!UnmapViewOfFile(m_logger, allocation.memory, m_blockSize, m_name, true))
			m_logger.Error(TC("%s - Failed to unmap view of file (%s)"), m_name, LastErrorToText().data);
		u64 index = allocation.offset / m_blockSize;
		SCOPED_FUTEX(m_mappingLock, lock);
		m_availableBlocks.insert(index);
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
