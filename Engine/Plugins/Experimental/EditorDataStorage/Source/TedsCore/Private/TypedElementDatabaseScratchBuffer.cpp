// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TypedElementDatabaseScratchBuffer.h"

#include "AutoRTFM.h"
#include "UObject/Class.h"

namespace UE::Editor::DataStorage
{
	namespace Private
	{
		// The allocator backing the scratch buffer can only track the destructor of a C++ type, so a struct that's
		// only known through its UScriptStruct needs a typed stand-in to carry the destruction call.
		struct FStructDestructor
		{
			FStructDestructor(const UScriptStruct& InType, void* InStorage)
				: Type(&InType)
				, Storage(InStorage)
			{
			}

			~FStructDestructor()
			{
				Type->DestroyStruct(Storage);
			}

			const UScriptStruct* Type;
			void* Storage;
		};
	} // namespace Private

	FScratchBuffer::FScratchBuffer()
		: CurrentAllocator(&Allocators[0])
		, PreviousAllocator(&Allocators[1])
		, LeastRecentAllocator(&Allocators[2])
	{
	}

	void* FScratchBuffer::AllocateUninitialized(SIZE_T Size, uint32 Alignment)
	{
		return CurrentAllocator.load()->Malloc(Size, Alignment);
	}

	void* FScratchBuffer::AllocateZeroInitialized(SIZE_T Size, uint32 Alignment)
	{
		return CurrentAllocator.load()->MallocAndMemset(Size, Alignment, 0);
	}

	void* FScratchBuffer::ReserveStruct(const UScriptStruct& Type)
	{
		MemoryAllocator* Allocator = CurrentAllocator.load();
		void* Storage = Allocator->Malloc(Type.GetStructureSize(), Type.GetMinAlignment());
		if ((Type.StructFlags & (STRUCT_IsPlainOldData | STRUCT_NoDestructor)) == 0)
		{
			// Registered after the storage so BulkDelete, which releases in reverse order of allocation,
			// runs the destructor before releasing the memory it operates on. Linked on commit because the allocator's
			// destructor list is atomic, so an aborted transaction leaves nothing registered.
			AutoRTFM::OnCommit([Allocator, &Type, Storage]()
			{
				Allocator->Create<Private::FStructDestructor>(Type, Storage);
			});
		}
		return Storage;
	}

	void* FScratchBuffer::EmplaceStructZeroed(const UScriptStruct& Type)
	{
		MemoryAllocator* Allocator = CurrentAllocator.load();
		void* Storage = Allocator->MallocAndMemset(Type.GetStructureSize(), Type.GetMinAlignment(), 0);
		if ((Type.StructFlags & (STRUCT_IsPlainOldData | STRUCT_NoDestructor)) == 0)
		{
			Allocator->Create<Private::FStructDestructor>(Type, Storage);
		}
		return Storage;
	}

	void* FScratchBuffer::EmplaceStruct(const UScriptStruct& Type)
	{
		MemoryAllocator* Allocator = CurrentAllocator.load();
		void* Storage = Allocator->Malloc(Type.GetStructureSize(), Type.GetMinAlignment());
		Type.InitializeStruct(Storage);
		if ((Type.StructFlags & (STRUCT_IsPlainOldData | STRUCT_NoDestructor)) == 0)
		{
			Allocator->Create<Private::FStructDestructor>(Type, Storage);
		}
		return Storage;
	}

	void FScratchBuffer::BatchDelete()
	{
		MemoryAllocator* Current = CurrentAllocator.exchange(LeastRecentAllocator);
		LeastRecentAllocator = PreviousAllocator;
		PreviousAllocator = Current;
		LeastRecentAllocator->BulkDelete();
	}
} // namespace UE::Editor::DataStorage
