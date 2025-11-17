// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaMemory.h"

namespace uba
{
	struct BinaryReader;

	////////////////////////////////////////////////////////////////////////////////////////////////////

	struct SharedMemoryAllocatorHandle { u64 internalHandle = 0; };
	struct SharedMemoryHandle
	{
		inline bool IsValid() const { return internalHandle != 0; }
		inline u64 ToU64() const { return internalHandle; }
		inline bool operator==(const SharedMemoryHandle& o) const { return internalHandle == o.internalHandle; }
		static SharedMemoryHandle FromU64(u64 v) { return { v }; }
		u64 internalHandle = 0;
	};

	enum SharedMemoryMapType { SharedMemoryMapType_ReadOnly, SharedMemoryMapType_ReadWrite, SharedMemoryMapType_CopyOnWrite };

	////////////////////////////////////////////////////////////////////////////////////////////////////

	class SharedMemoryView
	{
	public:
		SharedMemoryView() = default;
		SharedMemoryView(SharedMemoryView&&) = default;

		bool Init(SharedMemoryAllocatorHandle handle, u64 capacity, void* baseAddress = nullptr, const tchar* hint = TC(""));
		bool Init(SharedMemoryAllocatorHandle handle, u8* sharedMemory, BinaryReader& reader, u64 capacity, const tchar* hint = TC(""));

		bool AddRequestedMemory(SharedMemoryAllocatorHandle handle, BinaryReader& reader, SharedMemoryMapType mapType = SharedMemoryMapType_ReadWrite, u64 offset = 0, const tchar* hint = TC(""), u8 init = 0);
		void Reset();

		u8* GetMemory() { return m_memory; }
		u64 GetMappedSize() { return m_mappedSize; }
		u64 GetCapacity() { return m_capacity; }

		~SharedMemoryView();

	private:
		bool InternalInit(SharedMemoryAllocatorHandle handle, u64 capacity, void* baseAddress, const tchar* hint);
		bool AddRequestedMemory(SharedMemoryAllocatorHandle handle, BinaryReader& reader, u32 sliceCount, SharedMemoryMapType mapType, u64 offset, const tchar* hint, u8 init);
		void ReferenceExternalMemory(u8* memory, u64 mappedSize);
		bool ExtendMemory(SharedMemoryAllocatorHandle handle, u64 offset, u64 size, SharedMemoryMapType mapType, const tchar* hint, u8 init = 0);

		u8* m_memory = nullptr;
		u64 m_mappedSize = 0;
		u64 m_capacity = 0;

		List<u64> m_additionalMappings;

		SharedMemoryView(const SharedMemoryView&) = delete;
		SharedMemoryView& operator=(const SharedMemoryView&) = delete;
		friend class SharedMemoryAllocator;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
