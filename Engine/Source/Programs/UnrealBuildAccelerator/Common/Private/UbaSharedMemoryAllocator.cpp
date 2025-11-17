// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaSharedMemoryAllocator.h"
#include "UbaBinaryReaderWriter.h"
#include "UbaHash.h"
#include "UbaTrace.h"

#if PLATFORM_WINDOWS
#include <windows.h>
#else
#define GetCurrentProcess() 0
#define UnmapViewOfFile2(...) false
#define VirtualFree(...) false
#define VirtualAlloc(...) nullptr
#define VirtualAlloc2(...) nullptr
#define MapViewOfFile3(...) nullptr
#define ZeroMemory(...) {}
#define PAGE_READONLY 0x02
#define PAGE_READWRITE 0x04
#define PAGE_WRITECOPY 0x08
#endif

#define UBA_DEBUG_HINTS 1

namespace uba
{
	////////////////////////////////////////////////////////////////////////////////////////////////////

	u8 g_emptyMemory;

	struct SharedMemoryAllocator::Slice
	{
		u64 offset;
		u64 size;
	};

	struct SharedMemoryAllocator::InternalHandle
	{
		using Slices = Vector<Slice>;
		Slices slices;
		Atomic<u32> refCount = 1;

		#if UBA_DEBUG_HINTS
		TString hint;
		const tchar* GetHint() { return hint.c_str(); }
		#else
		const tchar* GetHint() { return TC("EnableDebugHints"); }
		#endif
	};

	#define UBA_REF_COUNT(f) UBA_ASSERTF(h.refCount, TC( #f " accessing released shared memory handle (%s)"), h.GetHint());

	////////////////////////////////////////////////////////////////////////////////////////////////////

	bool SharedMemoryAllocator::Init(u64 capacity, u64 commitStepSize)
	{
		m_commitStepSize = commitStepSize;
		m_reserved = AlignUp(capacity, 64 * 1024);
		m_fileMapping = CreateMemoryMappingW(m_logger, PAGE_READWRITE|SEC_RESERVE, m_reserved, nullptr, TC("SharedMemoryAllocator"));
		if (!m_fileMapping.IsValid())
			return false;

		m_memory = MapViewOfFile(m_logger, m_fileMapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, m_reserved);
		if (!m_memory)
		{
			CloseFileMapping(m_logger, m_fileMapping, TC("SharedMemoryAllocator"));
			return false;
		}
		return true;
	}

	SharedMemoryAllocator::operator SharedMemoryAllocatorHandle() const
	{
		return { m_fileMapping.ToU64() };
	}

	u64 SharedMemoryAllocator::GetReserved()
	{
		return m_reserved;
	}

	SharedMemoryHandle SharedMemoryAllocator::CreateHandle(Logger& logger, const tchar* hint, bool priority)
	{
		++m_handleCount;
		auto h = new InternalHandle();

		#if UBA_DEBUG_HINTS
		h->hint = hint;
		#endif

		if (priority)
		{
			u32 index = m_priorityHandleCounter++;
			if (index < sizeof_array(m_priorityHandles))
			{
				m_priorityHandles[index] = h;
				return { index + 1 };
			}
		}

		//LoggerWithWriter(g_consoleLogWriter, TC("")).Info(TC("CREATED %s (%llu)"), hint, h);

		return { u64(h) };
	}

	void SharedMemoryAllocator::ClearHandle(SharedMemoryHandle handle)
	{
		if (!handle.internalHandle)
			return;
		auto& h = GetHandle(handle);
		UBA_REF_COUNT(ClearHandle)
		ClearHandle(h);
	}

	void SharedMemoryAllocator::CloseHandle(Logger& logger, SharedMemoryHandle handle, const tchar* hint)
	{
		if (handle.internalHandle)
			ReleaseHandle(handle);
	}

	void SharedMemoryAllocator::ExtendMemory(BinaryWriter& out, SharedMemoryHandle handle, u64 size, const tchar* hint, bool zeroMemory)
	{
		UBA_ASSERT(handle.internalHandle);
		auto& h = GetHandle(handle);
		UBA_REF_COUNT(ExtendMemory);

		auto& slices = h.slices;
		
		u32 sliceCount = u32(slices.size());
		ExtendHandle(h, size, hint, zeroMemory, 0);
		u32 newCount = u32(slices.size());

		out.WriteU32(newCount - sliceCount);
		for (u32 i = sliceCount, e = newCount; i != e; ++i)
		{
			out.Write7BitEncoded(slices[i].offset);
			out.Write7BitEncoded(slices[i].size);
		}
	}

	void SharedMemoryAllocator::ExtendMemory(SharedMemoryHandle handle, u64 size, const tchar* hint, bool zeroMemory)
	{
		UBA_ASSERTF(m_fileMapping.IsValid(), TC("Allocator handle not initialized"));
		UBA_ASSERT(handle.internalHandle);
		auto& h = GetHandle(handle);
		UBA_REF_COUNT(ExtendMemory);
		ExtendHandle(h, size, hint, zeroMemory, 0);
	}

	void SharedMemoryAllocator::ExtendMemory(SharedMemoryView& view, SharedMemoryHandle handle, u64 size, const tchar* hint, bool zeroMemory, u64 preferredOffset)
	{
		UBA_ASSERT(handle.internalHandle);
		auto& h = GetHandle(handle);
		UBA_REF_COUNT(ExtendMemory);

		auto& slices = h.slices;
		u32 sliceCount = u32(slices.size());
		ExtendHandle(h, size, hint, zeroMemory, preferredOffset);

		for (u32 i=sliceCount, e= u32(slices.size()); i!=e; ++i)
			view.ExtendMemory(*this, slices[i].offset, slices[i].size, SharedMemoryMapType_ReadWrite, hint);
	}

	u64 SharedMemoryAllocator::GetCommitted(SharedMemoryHandle handle)
	{
		auto& h = GetHandle(handle);
		UBA_REF_COUNT(GetCommitted);
		u64 committed = 0;
		for (auto& slice : h.slices)
			committed += slice.size;
		return committed;
	}

	u64 SharedMemoryAllocator::GetRefCount(SharedMemoryHandle handle)
	{
		auto& h = GetHandle(handle);
		UBA_REF_COUNT(GetRefCount);
		return h.refCount;
	}

	void SharedMemoryAllocator::WriteViewSlices(BinaryWriter& out, SharedMemoryHandle handle, u64 offset, u64 size)
	{
		auto& h = GetHandle(handle);
		UBA_REF_COUNT(WriteViewSlices);
		auto& totCount = *(u32*)out.AllocWrite(4);
		u32 count = 0;
		for (auto& slice : h.slices)
		{
			u64 sliceOffset = slice.offset;
			u64 sliceSize = slice.size;
			if (offset >= sliceSize)
			{
				offset -= sliceSize;
				continue;
			}
			else if (offset)
			{
				sliceOffset += offset;
				sliceSize -= offset;
				offset = 0;
			}

			++count;

			out.Write7BitEncoded(sliceOffset);

			if (size <= sliceSize)
			{
				out.Write7BitEncoded(AlignUp(size, 64*1024));
				break;
			}

			out.Write7BitEncoded(sliceSize);
			size -= sliceSize;
			if (!size)
				break;
		}

		//wprintf(L"WRITING %u slices for %s\n", count, h.GetHint());

		totCount = count;
	}

	bool SharedMemoryAllocator::MapView(SharedMemoryView& view, SharedMemoryHandle handle, const tchar* hint, SharedMemoryMapType mapType, u64 offset, u64 size)
	{
		if (!handle.internalHandle)
			return false;

		auto& h = GetHandle(handle);
		UBA_REF_COUNT(MapView);

		if (size == 0)
			return true;

		u64 totalSize = size;
		if (totalSize == ~0ull)
		{
			totalSize = 0;
			for (auto& slice : h.slices)
				totalSize += slice.size;
		}
		view.Init(*this, totalSize);

		bool initialized = false;

		for (auto& slice : h.slices)
		{
			u64 sliceOffset = slice.offset;
			u64 sliceSize = slice.size;
			if (offset >= sliceSize)
			{
				offset -= sliceSize;
				continue;
			}
			else if (offset)
			{
				sliceOffset += offset;
				sliceSize -= offset;
				offset = 0;
			}

			if (totalSize <= sliceSize)
			{
				if (!initialized)
					view.ReferenceExternalMemory(m_memory + sliceOffset, totalSize);
				else
					view.ExtendMemory(*this, sliceOffset, totalSize, mapType, hint);
				break;
			}

			if (!initialized)
				view.Init(*this, totalSize);
			initialized = true;

			view.ExtendMemory(*this, sliceOffset, sliceSize, mapType, hint);
			totalSize -= sliceSize;
			if (!totalSize)
				break;
		}
		return true;
	}

	u8* SharedMemoryAllocator::MapView(SharedMemoryHandle handle, SharedMemoryMapType mapType)
	{
		if (!handle.internalHandle)
			return nullptr;

		auto& h = GetHandle(handle);
		UBA_REF_COUNT(MapView);

		if (h.slices.empty())
			return &g_emptyMemory;

		++h.refCount;

		if (h.slices.size() == 1)
			return m_memory + h.slices.front().offset;

		u64 committed = 0;
		for (auto& slice : h.slices)
			committed += slice.size;

		u32 protect = PAGE_READWRITE;
		if (mapType == SharedMemoryMapType_ReadOnly)
			protect = PAGE_READONLY;
		else if (mapType == SharedMemoryMapType_CopyOnWrite)
			protect = PAGE_WRITECOPY;

		u8* memory = (u8*)VirtualAlloc2(GetCurrentProcess(), nullptr, committed, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0);
		UBA_ASSERT(memory);

		auto& stats = KernelStats::GetCurrent().mapViewOfFile3;
		u64 pos = 0;
		for (Slice slice : h.slices)
		{
			u8* targetAddress = memory + pos;

			if (pos + slice.size < committed)
			{
				bool res = VirtualFree(targetAddress, slice.size, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER);
				UBA_ASSERTF(res, TC("VirtualFree failed for pos %llu with size %llu (%s)"), pos, slice.size, LastErrorToText().data); (void)res;
			}

			stats.bytes += slice.size;
			TimerScope ts(stats);

			void* viewA = MapViewOfFile3(m_fileMapping.mh, GetCurrentProcess(), targetAddress, slice.offset, slice.size, MEM_REPLACE_PLACEHOLDER, protect, nullptr, 0);
			UBA_ASSERTF(viewA, TC("MapViewOfFile3 failed in MapView 0x%p %llu for % s (%s)"), memory, pos, h.GetHint(), LastErrorToText().data); (void)viewA;
			pos += slice.size;
		}

		return memory;
	}

	void SharedMemoryAllocator::UnmapView(SharedMemoryHandle handle, u8* memory)
	{
		if (!memory || memory == &g_emptyMemory)
			return;

		UBA_ASSERT(handle.internalHandle);
		auto& h = GetHandle(handle);
		UBA_REF_COUNT(UnmapView);

		if (h.slices.size() == 1)
		{
			UBA_ASSERT(memory >= m_memory && memory < m_memory + m_committed);
			ReleaseHandle(handle);
			return;
		}
		u64 pos = 0;
		u32 res; (void)res;

		auto& stats = KernelStats::GetCurrent().unmapViewOfFile2;

		for (Slice slice : h.slices)
		{
			stats.bytes += slice.size;
			TimerScope ts(stats);
			res = UnmapViewOfFile2(GetCurrentProcess(), memory + pos, MEM_PRESERVE_PLACEHOLDER);
			UBA_ASSERTF(res, TC("UnmapViewOfFile2 failed on pos %llu for %s (%s)"), pos, h.GetHint(), LastErrorToText().data);
			pos += slice.size;
		}
		if (h.slices.size() > 1)
		{
			res = VirtualFree(memory, pos, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS);
			UBA_ASSERTF(res, TC("VirtualFree failed (%s)"), LastErrorToText().data);
		}

		res = VirtualFree(memory, 0, MEM_RELEASE);
		UBA_ASSERTF(res, TC("VirtualFree failed (%s)"), LastErrorToText().data);

		ReleaseHandle(handle);
	}

	SharedMemoryAllocator::SharedMemoryAllocator(Logger& logger)
	:	m_logger(logger)
	{
	}

	SharedMemoryAllocator::~SharedMemoryAllocator()
	{
		if (m_memory)
			UnmapViewOfFile(m_logger, m_memory, m_reserved, TC("SharedMemoryAllocator"));
		if (m_fileMapping.IsValid())
			CloseFileMapping(m_logger, m_fileMapping, TC("SharedMemoryAllocator"));
	}

	SharedMemoryAllocator::InternalHandle& SharedMemoryAllocator::GetHandle(SharedMemoryHandle h)
	{
		if (h.internalHandle <= sizeof_array(m_priorityHandles))
			return *m_priorityHandles[h.internalHandle - 1];
		return *(InternalHandle*)h.internalHandle;
	}

	void SharedMemoryAllocator::ReleaseHandle(SharedMemoryHandle h)
	{
		InternalHandle& handle = GetHandle(h);
		UBA_ASSERT(handle.refCount);
		if (--handle.refCount)
			return;
		ClearHandle(handle);
		#if !UBA_DEBUG_HINTS
		delete& handle;
		#endif
		if (h.internalHandle <= sizeof_array(m_priorityHandles))
			m_priorityHandles[h.internalHandle - 1] = 0;
		--m_handleCount;
	}

	void SharedMemoryAllocator::ExtendHandle(InternalHandle& handle, u64 size, const tchar* hint, bool zeroMemory, u64 preferredOffset)
	{
		size = AlignUp(size, 64 * 1024);
		u64 left = size;

		auto& slices = handle.slices;
		u32 sliceCount = u32(slices.size());

		SCOPED_FUTEX(m_lock, lock);
		while (left)
		{
			Slice slice = AllocateNoLock(left, preferredOffset);
			slices.push_back(slice);
			left -= slice.size;
		}
		lock.Leave();

		if (zeroMemory)
			for (u32 i = sliceCount, e = u32(slices.size()); i != e; ++i)
				ZeroMemory(m_memory + slices[i].offset, slices[i].size);
	}

	void SharedMemoryAllocator::ClearHandle(InternalHandle& handle)
	{
		if (handle.slices.empty())
			return;
		SCOPED_FUTEX(m_lock, lock);
		for (auto& slice : handle.slices)
			FreeNoLock(slice);
		lock.Leave();
		handle.slices.clear();
	}

	SharedMemoryAllocator::Slice SharedMemoryAllocator::AllocateNoLock(u64 desiredSize, u64 preferredOffset)
	{
		// Find best fit.
		// Will return first iterator not less than desiredSize
		auto it = m_freeMemoryBySize.lower_bound({ desiredSize, 0 });
		if (it == m_freeMemoryBySize.end())
		{
			if (!m_freeMemory.empty())
			{
				--it;
				u64 size = it->size;
				if (size >= desiredSize / 2) // Half the size is ok
				{
					u64 offset = it->offset;
					m_freeMemoryBySize.erase(it);
					m_freeMemory.erase(offset);
					m_used += size;
					return { offset, size };
				}
			}

			// No block is big enough, create new one
			u64 toCommit = Min(AlignUp(desiredSize, m_commitStepSize), m_reserved);
			UBA_SHIPPING_ASSERTF(m_committed + toCommit <= m_reserved, TC("Not enough space reserved for commit (Reserved: %llu, Committed: %llu Requested: %llu"), m_reserved, m_committed, toCommit);
			void* res = VirtualAlloc(m_memory + m_committed, toCommit, MEM_COMMIT, PAGE_READWRITE);
			UBA_SHIPPING_ASSERTF(res == m_memory + m_committed, TC("VirtualAlloc failed (%s)"), LastErrorToText().data);
			u64 offset = m_committed;
			m_committed += toCommit;
			u64 size = toCommit;
			if (toCommit > desiredSize)
			{
				u64 newOffset = offset + desiredSize;
				u64 newSize = toCommit - desiredSize;
				m_freeMemory.emplace(newOffset, newSize);
				m_freeMemoryBySize.insert({ newSize, newOffset });
				size = desiredSize;
			}
			m_used += size;
			return { offset, size };
		}
		else
		{
			u64 offset = it->offset;
			u64 size = it->size;
			if (size == desiredSize) // Perfect fit
			{
				m_freeMemoryBySize.erase(it);
				m_freeMemory.erase(offset);
				m_used += desiredSize;
				return { offset, desiredSize };
			}
			else // Slot is larger, take first part of it
			{
				m_freeMemory.erase(offset);
				m_freeMemoryBySize.erase(it);

				u64 newOffset = offset + desiredSize;
				u64 newSize = size - desiredSize;

				m_freeMemory.emplace(newOffset, newSize);
				m_freeMemoryBySize.insert({ newSize, newOffset });

				m_used += desiredSize;
				return { offset, desiredSize };
			}
		}
	}

	void SharedMemoryAllocator::FreeNoLock(Slice slice)
	{
		// Returns it to first slice not earlier than offset
		auto it = m_freeMemory.lower_bound(slice.offset);

		UBA_ASSERT(slice.size);

		m_used -= slice.size;

		if (it == m_freeMemory.end()) // The slice to add is after last
		{
			if (m_freeMemory.empty()) // No slices found at all
			{
				m_freeMemory.try_emplace(slice.offset, slice.size);
				m_freeMemoryBySize.insert({ slice.size, slice.offset });
				return;
			}
			else // There are slots before, let's check if we can coalece
			{
				--it;
				u64 end = it->first + it->second;
				if (end == slice.offset) // We can combine the previous slot
				{
					m_freeMemoryBySize.erase({ it->second, it->first });
					it->second += slice.size;
					m_freeMemoryBySize.insert({ it->second, it->first });
					return;
				}
				else // This is a new slot
				{
					m_freeMemory.try_emplace(slice.offset, slice.size);
					m_freeMemoryBySize.insert({ slice.size, slice.offset });
					return;
				}
			}
		}
		else
		{
			bool addedToPrev = false;

			if (it != m_freeMemory.begin()) // There are slots both before and after
			{
				auto prevIt = it; --prevIt;
				u64 end = prevIt->first + prevIt->second;
				if (end == slice.offset) // This slice can be coaleced with previous slice (reuse the already added one
				{
					m_freeMemoryBySize.erase({ prevIt->second, prevIt->first });
					prevIt->second += slice.size;
					it = prevIt;
					addedToPrev = true;
					slice.offset = prevIt->first;
					slice.size = prevIt->second;
				}
			}

			if (!addedToPrev)
			{
				it = m_freeMemory.emplace(slice.offset, slice.size).first;
			}

			auto next = it; ++next;
			if (it->first + it->second == next->first) // We can coalece with the one after
			{
				u64 nextSize = next->second;
				m_freeMemoryBySize.erase({ nextSize, next->first });
				it->second += nextSize;
				m_freeMemory.erase(next);
				slice.size = it->second;
			}

			m_freeMemoryBySize.insert({ slice.size, slice.offset });
			return;
		}
	}

	void SharedMemoryAllocator::TraceStats(Trace& trace, u32 startRow)
	{
		trace.StatusUpdate(startRow, 1, TCV("SharedMemory"), LogEntryType_Info);

		StringBuffer<> str;
		str.Appendf(TC("%s/%s (%llu)"), BytesToText(m_used).str, BytesToText(m_committed).str, m_handleCount.load());
		trace.StatusUpdate(startRow, 7, str, LogEntryType_Info);
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
