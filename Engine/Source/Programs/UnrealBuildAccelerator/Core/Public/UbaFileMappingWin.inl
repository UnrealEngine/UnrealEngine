// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace uba
{
	HANDLE g_hostProcess;

	namespace internal
	{
		#include "UbaFileMapping.inl"
	}

	FileMappingHandle CreateMemoryMappingW(Logger& logger, u32 flProtect, u64 maxSize, const tchar* name, const tchar* hint)
	{
		return internal::CreateMemoryMappingW(logger, flProtect, maxSize, name, hint);
	}

	FileMappingHandle CreateFileMappingW(Logger& logger, FileHandle file, u32 flProtect, u64 maxSize, const tchar* hint)
	{
		return internal::CreateFileMappingW(logger, file, flProtect, maxSize, hint);
	}

	u8* MapViewOfFile(Logger& logger, FileMappingHandle fileMappingObject, u32 dwDesiredAccess, u64 offset, u64 dwNumberOfBytesToMap, bool allowDiscard)
	{
		return internal::MapViewOfFile(logger, fileMappingObject, dwDesiredAccess, offset, dwNumberOfBytesToMap, allowDiscard);
	}

	bool MapViewCommit(Logger& logger, void* address, u64 size, bool allowDiscard)
	{
		return internal::MapViewCommit(logger, address, size, allowDiscard);
	}

	bool UnmapViewOfFile(Logger& logger, const void* lpBaseAddress, u64 bytesToUnmap, const tchar* hint, bool allowDiscard)
	{
		return internal::UnmapViewOfFile(logger, lpBaseAddress, bytesToUnmap, hint, allowDiscard);
	}

	bool CloseFileMapping(Logger& logger, FileMappingHandle h, const tchar* hint)
	{
		return internal::CloseFileMapping(logger, h, hint);
	}

	void* ReserveMemory(void* baseAddress, u64 capacity)
	{
		return internal::ReserveMemory(baseAddress, capacity);
	}

	void* MapMemory(FileMappingHandle handle, MemoryMapType mapType, void* targetAddress, u64 targetOffset, u64 targetCapacity, u64 handleOffset, u64 size)
	{
		return internal::MapMemory(handle, mapType, targetAddress, targetOffset, targetCapacity, handleOffset, size);
	}

	FileMappingHandle DuplicateMappingFromHost(FileMappingHandle handle, const char* hint)
	{
		return internal::DuplicateMappingFromHost(handle, hint);
	}

	u8* GetMemoryFromMapping(FileMappingHandle handle, u64 size, u64 offset, bool writable, const char* hint)
	{
		return internal::GetMemoryFromMapping(handle, size, offset, writable, hint);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
