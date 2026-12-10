// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaBufferCache.h"

namespace uba
{
	// Pop and the destructor must stay in this file. malloc and free are only redirected to mimalloc by the pch,
	// which adaptive unity files are compiled without, so the pair must not be inlined into different files.

	u8* BufferCache::Pop()
	{
		SCOPED_FUTEX(m_slotsLock, lock);
		if (!m_slots.empty())
		{
			auto back = m_slots.back();
			m_slots.pop_back();
			#if UBA_FIND_MEM_LEAK
			m_memoryLeakPeakInUseSlots = Max(m_memoryLeakPeakInUseSlots, m_memoryLeakAllocatedSlots - m_slots.size());
			#endif
			return back;
		}
		#if UBA_FIND_MEM_LEAK
		++m_memoryLeakAllocatedSlots;
		m_memoryLeakPeakInUseSlots = Max(m_memoryLeakPeakInUseSlots, m_memoryLeakAllocatedSlots);
		#endif
		#if UBA_CHECK_BUFFER_SLOTS
		u8* res = (u8*)malloc(m_bufferSize + 12);
		res += 8;
		*(u32*)(res - 4) = 0xdeadbeef;
		*(u32*)(res + m_bufferSize) = 0xdeadbeef;
		return res;
		#else
		return (u8*)malloc(m_bufferSize);
		#endif
	}

	BufferCache::~BufferCache()
	{
		#if UBA_CHECK_BUFFER_SLOTS
		for (u8* slot : m_slots)
			free(slot-8);
		#else
		for (u8* slot : m_slots)
			free(slot);
		#endif
	}
}
