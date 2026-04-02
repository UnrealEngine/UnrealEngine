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

	FileMappingHandle FileMapping_Create(Logger& logger, u32 flProtect, u64 maxSize, const tchar* name, const tchar* hint)
	{
		return internal::FileMapping_Create(logger, flProtect, maxSize, name, hint);
	}

	FileMappingHandle FileMapping_CreateFromFile(Logger& logger, FileHandle file, u32 flProtect, u64 maxSize, const tchar* hint)
	{
		return internal::FileMapping_CreateFromFile(logger, file, flProtect, maxSize, hint);
	}

	u8* FileMapping_Map(Logger& logger, FileMappingHandle fileMappingObject, u32 dwDesiredAccess, u64 offset, u64 dwNumberOfBytesToMap, bool allowDiscard)
	{
		return internal::FileMapping_Map(logger, fileMappingObject, dwDesiredAccess, offset, dwNumberOfBytesToMap, allowDiscard);
	}

	bool FileMapping_Commit(Logger& logger, void* address, u64 size, bool allowDiscard)
	{
		return internal::FileMapping_Commit(logger, address, size, allowDiscard);
	}

	bool FileMapping_Unmap(Logger& logger, const void* lpBaseAddress, u64 bytesToUnmap, const tchar* hint, bool allowDiscard)
	{
		return internal::FileMapping_Unmap(logger, lpBaseAddress, bytesToUnmap, hint, allowDiscard);
	}

	bool FileMapping_Close(Logger& logger, FileMappingHandle h, const tchar* hint)
	{
		return internal::FileMapping_Close(logger, h, hint);
	}

	void* FileMapping_ReservePlaceholder(void* baseAddress, u64 capacity)
	{
		return internal::FileMapping_ReservePlaceholder(baseAddress, capacity);
	}

	void* FileMapping_MapPlaceholder(FileMappingHandle handle, MemoryMapType mapType, void* targetAddress, u64 targetOffset, u64 targetCapacity, u64 handleOffset, u64 size)
	{
		return internal::FileMapping_MapPlaceholder(handle, mapType, targetAddress, targetOffset, targetCapacity, handleOffset, size);
	}

	bool FileMapping_UnmapPlaceholder(void* memory, u64 capacity, u64 mappedSize, u64* subMappings, u64 subMappingsCount)
	{
		return internal::FileMapping_UnmapPlaceholder(memory, capacity, mappedSize, subMappings, subMappingsCount);
	}

	FileMappingHandle FileMapping_DuplicateFromHost(FileMappingHandle handle, const char* hint)
	{
		return internal::FileMapping_DuplicateFromHost(handle, hint);
	}

	u8* FileMapping_MapFromHost(FileMappingHandle handle, u64 size, u64 offset, bool writable, const char* hint)
	{
		return internal::FileMapping_MapFromHost(handle, size, offset, writable, hint);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
