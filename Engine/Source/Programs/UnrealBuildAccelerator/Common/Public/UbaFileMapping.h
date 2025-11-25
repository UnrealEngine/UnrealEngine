// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaDefinitions.h"
#include "UbaEnvironment.h"
#include "UbaEvent.h"
#include "UbaHash.h"
#include "UbaSharedMemoryView.h"
#include "UbaSynchronization.h"

namespace uba
{
	class Logger;

	////////////////////////////////////////////////////////////////////////////////////////////////////

#if !PLATFORM_WINDOWS
	inline constexpr u32 FILE_MAP_WRITE = 0x0002;
	inline constexpr u32 FILE_MAP_READ = 0x0004;
	inline constexpr u32 FILE_MAP_ALL_ACCESS = FILE_MAP_WRITE | FILE_MAP_READ;
	inline constexpr u32 SEC_RESERVE = 0x04000000;
	inline constexpr u32 PAGE_READWRITE = PROT_READ | PROT_WRITE;

	#if PLATFORM_MAC
	inline constexpr u32 SHM_MAX_FILENAME = PSHMNAMLEN;
	#else
	inline constexpr u32 SHM_MAX_FILENAME = 38;
	#endif
#endif

	FileMappingHandle CreateMemoryMappingW(Logger& logger, u32 flProtect, u64 maxSize, const tchar* name, const tchar* hint);
	FileMappingHandle CreateFileMappingW(Logger& logger, FileHandle file, u32 flProtect, u64 maxSize, const tchar* hint);
	u8* MapViewOfFile(Logger& logger, FileMappingHandle fileMappingObject, u32 dwDesiredAccess, u64 offset, u64 dwNumberOfBytesToMap, bool allowDiscard = false);
	bool MapViewCommit(Logger& logger, void* address, u64 size, bool allowDiscard = false);
	bool UnmapViewOfFile(Logger& logger, const void* lpBaseAddress, u64 bytesToUnmap, const tchar* hint, bool allowDiscard = false);
	void DiscardFileMapping(Logger& logger, FileMappingHandle h, u64 size, const tchar* hint);
	bool CloseFileMapping(Logger& logger, FileMappingHandle h, const tchar* hint);
	bool DuplicateFileMapping(Logger& logger, ProcHandle sourceProcessHandle, FileMappingHandle sourceHandle, ProcHandle targetProcessHandle, FileMappingHandle& targetHandle, u32 dwDesiredAccess, bool bInheritHandle, u32 dwOptions, const tchar* hint);
	void MapMemoryCopy(void* dest, const void* source, u64 size);
	void SetMemoryWorkingSet(Logger& logger, u64 minWorkingSet);
	void LockMemory(Logger& logger, void* dest, u64 size, const tchar* hint);

	////////////////////////////////////////////////////////////////////////////////////////////////////

	struct FileMappingAllocation
	{
		FileMappingHandle handle;
		u64 offset = 0;
		u8* memory = nullptr;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////

	class FixedSizeFileMappingAllocator
	{
	public:
		FixedSizeFileMappingAllocator(Logger& logger, const tchar* name);
		~FixedSizeFileMappingAllocator();

		bool Init(u64 blockSize, u64 capacity);

		FileMappingAllocation Alloc(const tchar* hint);
		void Free(FileMappingAllocation allocation);

		u64 GetSize();

	private:
		Logger& m_logger;
		const tchar* m_name;
		u64 m_capacity = 0;
		u64 m_blockSize = 0;

		Futex m_mappingLock;
		FileMappingHandle m_mappingHandle;
		u64 m_mappingCount = 0;

		Set<u64> m_availableBlocks;

		FixedSizeFileMappingAllocator(const FixedSizeFileMappingAllocator&) = delete;
		void operator=(const FixedSizeFileMappingAllocator&) = delete;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
