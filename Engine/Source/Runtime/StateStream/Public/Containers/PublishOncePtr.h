// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UniquePtr.h"
#include <atomic>

namespace UE::StateStream::Private
{
	/** Owning pointer filled once and read without a lock. Publish's release store pairs with Get's acquire
	 *  load, so a reader never sees the pointer before the pointee is constructed. */
	template<typename T>
	class TPublishOncePtr
	{
	public:
		TPublishOncePtr() = default;
		TPublishOncePtr(const TPublishOncePtr&) = delete;
		TPublishOncePtr& operator=(const TPublishOncePtr&) = delete;

		~TPublishOncePtr()
		{
			delete Pointer.load(std::memory_order_relaxed);
		}

		T* Get() const
		{
			return Pointer.load(std::memory_order_acquire);
		}

		bool IsValid() const
		{
			return Get() != nullptr;
		}

		explicit operator bool() const
		{
			return IsValid();
		}

		T* operator->() const
		{
			return Get();
		}

		/** Take ownership of Value. Writers must serialize, and the slot must still be empty. */
		void Publish(TUniquePtr<T>&& Value)
		{
			check(Pointer.load(std::memory_order_relaxed) == nullptr);
			Pointer.store(Value.Release(), std::memory_order_release);
		}

		/** Lock-free Publish for racing writers: the first one wins and the others' Value is deleted. Returns the
		 *  published pointer either way. */
		T* PublishOrGet(TUniquePtr<T>&& Value)
		{
			T* Published = nullptr;
			if (Pointer.compare_exchange_strong(Published, Value.Get(), std::memory_order_acq_rel, std::memory_order_acquire))
			{
				return Value.Release();
			}
			return Published;
		}

	private:
		std::atomic<T*> Pointer = nullptr;
	};

	/** NumSlots TPublishOncePtr slots, read without a lock: each slot goes from null to its pointee once, and the slots, in groups
	 *  of GroupSlots, are made by the first publish of their group and never move. Holds no memory until then: an entity stream
	 *  with no component has no table, one with a few (type ids are given from 0 per entity type) its first group, found
	 *  directly; the later groups through a table. */
	template<typename T, int32 NumSlots>
	class TPublishOnceTable
	{
	public:
		/** The slot's pointee, null before its publish. Index below NumSlots. */
		FORCEINLINE T* Find(const int32 Index) const
		{
			const FSlotGroup* const Group = Index < GroupSlots ? FirstGroup.Get() : FindLaterGroup(Index);
			return Group ? Group->Slots[Index % GroupSlots].Get() : nullptr;
		}

		/** Lock-free publish for racing writers (see TPublishOncePtr::PublishOrGet), the table and the slot's group made first if
		 *  needed. Returns the slot's pointee either way. */
		T* PublishOrGet(const int32 Index, TUniquePtr<T>&& Value)
		{
			TPublishOncePtr<FSlotGroup>* GroupPtr = &FirstGroup;
			if (Index >= GroupSlots)
			{
				FTableGroups* Groups = GroupTable.Get();
				if (!Groups)
				{
					Groups = GroupTable.PublishOrGet(MakeUnique<FTableGroups>());
				}
				GroupPtr = &Groups->Groups[Index / GroupSlots - 1];
			}
			TPublishOncePtr<FSlotGroup>& GroupSlot = *GroupPtr;
			FSlotGroup* Group = GroupSlot.Get();
			if (!Group)
			{
				Group = GroupSlot.PublishOrGet(MakeUnique<FSlotGroup>());
			}
			return Group->Slots[Index % GroupSlots].PublishOrGet(MoveTemp(Value));
		}

		/** The slots a walk visits: NumSlots once the table is made, else none */
		FORCEINLINE int32 Num() const
		{
			return FirstGroup.IsValid() || GroupTable.IsValid() ? NumSlots : 0;
		}

		FORCEINLINE bool IsValidIndex(const int32 Index) const
		{
			return Index >= 0 && Index < NumSlots;
		}

		uint64 GetAllocatedSize() const
		{
			const FTableGroups* const Groups = GroupTable.Get();
			uint64 AllocatedSize = (FirstGroup.IsValid() ? sizeof(FSlotGroup) : 0) + (Groups ? sizeof(FTableGroups) : 0);
			for (int32 GroupIndex = 0; Groups && GroupIndex < NumGroups - 1; ++GroupIndex)
			{
				AllocatedSize += Groups->Groups[GroupIndex].IsValid() ? sizeof(FSlotGroup) : 0;
			}
			return AllocatedSize;
		}

	private:
		/** Slots a group holds, and the groups */
		static constexpr int32 GroupSlots = 16;
		static constexpr int32 NumGroups = (NumSlots + GroupSlots - 1) / GroupSlots;

		struct FSlotGroup
		{
			TPublishOncePtr<T> Slots[GroupSlots];
		};

		struct FTableGroups
		{
			TPublishOncePtr<FSlotGroup> Groups[NumGroups > 1 ? NumGroups - 1 : 1];
		};

		/** The group of a slot past the first group, null before its publish */
		const FSlotGroup* FindLaterGroup(const int32 Index) const
		{
			const FTableGroups* const Groups = GroupTable.Get();
			return Groups ? Groups->Groups[Index / GroupSlots - 1].Get() : nullptr;
		}

		/** The first GroupSlots slots */
		TPublishOncePtr<FSlotGroup> FirstGroup;

		/** The later groups */
		TPublishOncePtr<FTableGroups> GroupTable;
	};
}
