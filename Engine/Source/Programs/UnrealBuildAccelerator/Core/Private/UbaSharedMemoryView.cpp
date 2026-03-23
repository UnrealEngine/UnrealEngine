// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaSharedMemoryView.h"
#include "UbaBinaryReaderWriter.h"
#include "UbaHash.h"
#include "UbaMemory.h"
#include "UbaProcessStats.h"
#include "UbaTimer.h"

#if PLATFORM_WINDOWS
#include <windows.h>
#pragma comment(lib, "onecore.lib")
#endif

namespace uba
{
	////////////////////////////////////////////////////////////////////////////////////////////////////

	bool SharedMemoryView::Init(SharedMemoryAllocatorHandle handle, u64 capacity, void* baseAddress, const tchar* hint)
	{
		return InternalInit(handle, capacity, baseAddress, hint);
	}

	bool SharedMemoryView::Init(SharedMemoryAllocatorHandle handle, u8* sharedMemory, BinaryReader& reader, u64 capacity, const tchar* hint, SharedMemoryMapType type)
	{
		u32 sliceCount = reader.ReadU32();
		if (sliceCount == 1 && sharedMemory)
		{
			u64 sliceOffset = reader.Read7BitEncoded();
			m_mappedSize = capacity;
			m_capacity = ~0ull;
			m_memory = sharedMemory + sliceOffset;
			return true;
		}
		if (!InternalInit(handle, capacity, nullptr, hint))
			return false;
		return AddRequestedMemory(handle, reader, sliceCount, type, 0, hint, 0);
	}

	bool SharedMemoryView::AddRequestedMemory(SharedMemoryAllocatorHandle handle, BinaryReader& reader, SharedMemoryMapType mapType, u64 offset, const tchar* hint, u8 init)
	{
		u32 sliceCount = reader.ReadU32();
		return AddRequestedMemory(handle, reader, sliceCount, mapType, offset, hint, init);
	}

	void SharedMemoryView::Reset()
	{
		if (!m_memory)
			return;

		if (m_capacity == ~0ull)
		{
			m_memory = nullptr;
			m_capacity = 0;
			m_mappedSize = 0;
			return;
		}

		#if PLATFORM_WINDOWS
		bool res; (void)res;
		if (m_mappedSize)
		{
			auto& kernelStats = KernelStats::GetCurrent();
			{
				TimerScope ts(kernelStats.unmapViewOfFile2);
				res = UnmapViewOfFile2(GetCurrentProcess(), m_memory, MEM_PRESERVE_PLACEHOLDER);
				UBA_ASSERT(res);
			}

			for (u64 mapping : m_additionalMappings)
			{
				TimerScope ts(kernelStats.unmapViewOfFile2);
				res = UnmapViewOfFile2(GetCurrentProcess(), m_memory + mapping, MEM_PRESERVE_PLACEHOLDER);
				UBA_ASSERT(res);
			}

			if (m_mappedSize < m_capacity || !m_additionalMappings.empty())
			{
				TimerScope ts(kernelStats.virtualFree);
				res = VirtualFree(m_memory, m_capacity, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS);
				UBA_ASSERTF(res, TC("VirtualFree failed (%u)"), GetLastError());
			}

			m_additionalMappings.clear();

			m_mappedSize = 0;
		}
		res = VirtualFree(m_memory, 0, MEM_RELEASE);
		UBA_ASSERTF(res, TC("VirtualFree failed (%u)"), GetLastError());
		#else
		int res = munmap(m_memory, m_capacity);
		UBA_ASSERT(res == 0); (void)res;
		#endif

		m_memory = nullptr;
		m_capacity = 0;
	}

	u8* SharedMemoryView::DetachMemory()
	{
		u8* mem = m_memory;
		m_memory = nullptr;
		m_capacity = 0;
		m_mappedSize = 0;
		m_additionalMappings.clear();
		return mem;
	}

	SharedMemoryView::~SharedMemoryView()
	{
		Reset();
	}

	bool SharedMemoryView::InternalInit(SharedMemoryAllocatorHandle handle, u64 capacity, void* baseAddress, const tchar* hint)
	{
		UBA_ASSERT(!m_memory);

		m_capacity = AlignUp(capacity, PageSize);

		TimerScope ts(KernelStats::GetCurrent().virtualAlloc2);

		#if PLATFORM_WINDOWS
		m_memory = (u8*)VirtualAlloc2(GetCurrentProcess(), baseAddress, m_capacity, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0);
		#else
		m_memory = (u8*)mmap(NULL, m_capacity, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (m_memory == MAP_FAILED)
			m_memory = nullptr;
		#endif

		UBA_ASSERTF(m_memory, TC("VirtualAlloc2 failed (%s)"), LastErrorToText().data);
		return m_memory != nullptr;
	}

	bool SharedMemoryView::AddRequestedMemory(SharedMemoryAllocatorHandle handle, BinaryReader& reader, u32 sliceCount, SharedMemoryMapType mapType, u64 offset, const tchar* hint, u8 init)
	{
		while (sliceCount--)
		{
			u64 sliceOffset = reader.Read7BitEncoded();
			u64 sliceSize = reader.Read7BitEncoded();

			if (offset)
			{
				if (offset >= sliceSize)
				{
					offset -= sliceSize;
					continue;
				}
				else
				{
					sliceOffset += offset;
					sliceSize -= offset;
					offset = 0;
				}
			}

			if (!ExtendMemory(handle, sliceOffset, sliceSize, mapType, hint, init))
				return false;
		}
		return true;
	}

	void SharedMemoryView::ReferenceExternalMemory(u8* memory, u64 mappedSize)
	{
		m_memory = memory;
		m_mappedSize = mappedSize;
		m_capacity = ~0ull;
	}

	bool SharedMemoryView::ExtendMemory(SharedMemoryAllocatorHandle handle, u64 offset, u64 size, SharedMemoryMapType mapType, const tchar* hint, u8 init)
	{
		UBA_ASSERTF(handle.IsValid(), TC("Allocator handle not initialized (%s)"), hint);
		UBA_ASSERTF(m_memory, TC("Init failed?"));
		UBA_ASSERTF(m_capacity != ~0ull, TC("Can't extend memory on a view directly mapped on to allocator mapping (%s)"), hint);
		UBA_ASSERTF(AlignUp(offset, PageSize) == offset, TC("ExtendMemory got offset %llu parameter which is not aligned (%s)"), offset, hint);

		u8* targetAddress = m_memory + m_mappedSize;

		u64 left = m_capacity - m_mappedSize;
		UBA_ASSERTF(left >= size, TC("Want to extend memory more than capacity (Capacity: %llu, Committed: %llu, Requested: %llu)"), m_capacity, m_mappedSize, size);
		if (left < size)
			return false;

		auto& kernelStats = KernelStats::GetCurrent();

		#if PLATFORM_WINDOWS
		u32 protect = PAGE_READWRITE;
		if (mapType == SharedMemoryMapType_ReadOnly)
			protect = PAGE_READONLY;
		else if (mapType == SharedMemoryMapType_CopyOnWrite)
			protect = PAGE_WRITECOPY;

		size = AlignUp(size, 4*1024); // This is needed for VirtualFree to align properly

		if (u64 toRelease = m_capacity - m_mappedSize - size)
		{
			TimerScope ts(kernelStats.virtualFree);
			bool res = VirtualFree(targetAddress + size, toRelease, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER);
			UBA_ASSERTF(res, TC("VirtualFree for placeholder failed releasing %llu at %llu (Capacity: %llu MappedSize: %llu) - %s (%s)"), toRelease, size, m_capacity, m_mappedSize, LastErrorToText().data, hint);
			if (!res)
				return false;
		}

		kernelStats.mapViewOfFile3.bytes += size;
		TimerScope ts(kernelStats.mapViewOfFile3);
		void* viewA = MapViewOfFile3(handle.mh, GetCurrentProcess(), targetAddress, offset, size, MEM_REPLACE_PLACEHOLDER, protect, nullptr, 0);
		#else
		UBA_ASSERT(mapType != SharedMemoryMapType_CopyOnWrite);
		u32 protect = PROT_READ;
		if (mapType == SharedMemoryMapType_ReadWrite)
			protect |= PROT_WRITE;
		TimerScope ts(kernelStats.mapViewOfFile3);
		void* viewA = mmap(targetAddress, size, protect, MAP_SHARED | MAP_FIXED, handle.shmFd, offset);
		if (viewA == MAP_FAILED)
			viewA = nullptr;
		#endif

		UBA_ASSERTF(viewA == targetAddress, TC("MapViewOfFile3 failed extending memory with %llu bytes at offset %llu - %s (%s)"), size, offset, LastErrorToText().data, hint);
		if (!viewA)
			return false;

		if (init)
			memset(viewA, init, size);

		if (m_mappedSize)
			m_additionalMappings.push_back(m_mappedSize);

		m_mappedSize += size;

		return true;
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	bool IsMemoryHandle(const tchar* name)
	{
		UBA_ASSERT(name && *name);
		return *name == MemoryHandleChar || *name == FreeableMemoryHandleChar;
	}

	bool IsFreeableMemoryHandle(const tchar* name)
	{
		UBA_ASSERT(name && *name);
		return *name == FreeableMemoryHandleChar;
	}

	void GetMappingHandleAndOffset(const tchar* str, u64& outHandle, u64& outOffset)
	{
		const tchar* handleStr = str + 1;
		const tchar* handleStrEnd = TStrchr(handleStr, '-');
		outOffset = 0;
		if (!handleStrEnd)
		{
			handleStrEnd = handleStr + TStrlen(handleStr);
		}
		else
		{
			const tchar* mappingOffsetStr = handleStrEnd + 1;
			outOffset = StringToValueBase62(mappingOffsetStr, TStrlen(mappingOffsetStr));
		}
		outHandle = StringToValueBase62(handleStr, handleStrEnd - handleStr);
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
