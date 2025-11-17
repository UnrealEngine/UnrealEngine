// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaMemory.h"
#include "UbaPlatform.h"
#include "UbaSharedMemoryView.h"

namespace uba
{
	struct BinaryWriter;
	class Logger;
	class Trace;

	////////////////////////////////////////////////////////////////////////////////////////////////////

	class SharedMemoryAllocator
	{
	public:
		bool Init(u64 capacity, u64 commitStepSize = 16ull*1024*1024);

		operator SharedMemoryAllocatorHandle() const;
		u64 GetReserved();

		SharedMemoryHandle CreateHandle(Logger& logger, const tchar* hint, bool priority = false); // Priority means it will have a compressable handle id
		void ClearHandle(SharedMemoryHandle handle);
		void CloseHandle(Logger& logger, SharedMemoryHandle handle, const tchar* hint);

		void ExtendMemory(BinaryWriter& out, SharedMemoryHandle handle, u64 size, const tchar* hint = TC(""), bool zeroMemory = true);
		void ExtendMemory(SharedMemoryHandle handle, u64 size, const tchar* hint = TC(""), bool zeroMemory = true);
		void ExtendMemory(SharedMemoryView& view, SharedMemoryHandle handle, u64 size, const tchar* hint = TC(""), bool zeroMemory = true, u64 preferredOffset = 0);

		u64 GetCommitted(SharedMemoryHandle handle);
		u64 GetRefCount(SharedMemoryHandle handle);

		void WriteViewSlices(BinaryWriter& out, SharedMemoryHandle handle, u64 offset = 0, u64 size = ~0llu);
		bool MapView(SharedMemoryView& view, SharedMemoryHandle handle, const tchar* hint, SharedMemoryMapType mapType = SharedMemoryMapType_ReadOnly, u64 offset = 0, u64 size = ~0llu);


		u8* MapView(SharedMemoryHandle handle, SharedMemoryMapType mapType = SharedMemoryMapType_ReadOnly);
		void UnmapView(SharedMemoryHandle handle, u8* memory);


		void TraceStats(Trace& trace, u32 startRow);

		SharedMemoryAllocator(Logger& logger);
		~SharedMemoryAllocator();

	private:
		struct InternalHandle;
		struct Slice;

		InternalHandle& GetHandle(SharedMemoryHandle h);
		void ReleaseHandle(SharedMemoryHandle h);
		void ExtendHandle(InternalHandle& handle, u64 size, const tchar* hint, bool zeroMemory, u64 preferredOffset);
		void ClearHandle(InternalHandle& handle);
		Slice AllocateNoLock(u64 desiredSize, u64 preferredOffset);
		void FreeNoLock(Slice slice);

		Logger& m_logger;

		u64 m_commitStepSize;
		FileMappingHandle m_fileMapping;
		u64 m_reserved = 0;
		u8* m_memory = nullptr;
		u64 m_committed = 0;

		u64 m_used = 0;

		Futex m_lock;

		Map<u64, u64> m_freeMemory; // memory slots. Key is offset, value is size

		struct SizeAndOffset { u64 size; u64 offset; bool operator<(const SizeAndOffset& o) const { return size != o.size ? size < o.size : offset < o.offset; } };
		Set<SizeAndOffset> m_freeMemoryBySize; // Sorted by size and then offset. To find best fit allocations

		Atomic<u64> m_handleCount = 0;

		InternalHandle* m_priorityHandles[8];
		Atomic<u32> m_priorityHandleCounter = 0;

		SharedMemoryAllocator(const SharedMemoryAllocator&) = delete;
		SharedMemoryAllocator& operator=(const SharedMemoryAllocator&) = delete;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
