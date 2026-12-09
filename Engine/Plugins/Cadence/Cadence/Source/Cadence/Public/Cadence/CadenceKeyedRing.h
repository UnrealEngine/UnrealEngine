// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// A ring of slots keyed by a growing frame number, the shape of every Cadence history: state slots, frame metas, input entries and records.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"

namespace UE::Cadence
{
	/** Capacity slots where slot Key % Capacity holds Key once claimed; KeyMember is the element's own key, stamped NoKey by the ring until the slot is claimed. */
	template <typename ElementType, uint64 ElementType::*KeyMember>
	class TCadenceKeyedRing
	{
	public:
		static constexpr uint64 NoKey = TNumericLimits<uint64>::Max();

		/** Sizes the ring, one slot at least; a change of capacity empties it, since the slot a key maps to moves with it. */
		void SetCapacity(int32 InCapacity)
		{
			const int32 Capacity = FMath::Max(1, InCapacity);
			if (Slots.Num() != Capacity)
			{
				Slots.SetNum(Capacity);
				Reset();
			}
		}

		int32 Capacity() const
		{
			return Slots.Num();
		}

		bool IsAllocated() const
		{
			return !Slots.IsEmpty();
		}

		/** The newest key ever claimed, NoKey before the first. */
		uint64 Newest() const
		{
			return NewestKey;
		}

		bool HasAny() const
		{
			return NewestKey != NoKey;
		}

		/** The oldest key a slot can still hold next to the newest: Newest - Capacity + 1, no less than 0; NoKey while nothing was claimed. */
		uint64 OldestHeld() const
		{
			if (NewestKey == NoKey)
			{
				return NoKey;
			}
			const uint64 Depth = static_cast<uint64>(Slots.Num());
			return (NewestKey + 1 > Depth) ? (NewestKey + 1 - Depth) : 0;
		}

		/** The slot holding Key, or null when none does; NoKey is held by no slot. */
		ElementType* Find(uint64 Key)
		{
			if (Slots.IsEmpty() || Key == NoKey)
			{
				return nullptr;
			}
			ElementType& Slot = Slots[Key % static_cast<uint64>(Slots.Num())];
			return (Slot.*KeyMember == Key) ? &Slot : nullptr;
		}

		const ElementType* Find(uint64 Key) const
		{
			return const_cast<TCadenceKeyedRing*>(this)->Find(Key);
		}

		/** The slot Key maps to, keyed to it from now on and counted as the newest when it is; what a previous key left in it is the caller's to reset. */
		ElementType& Claim(uint64 Key)
		{
			EnsureAllocated();
			ElementType& Slot = Slots[Key % static_cast<uint64>(Slots.Num())];
			/** An unclaimed slot holds NoKey, so a claim of it is handed the slot unkeyed. */
			if (!ensureMsgf(Key != NoKey, TEXT("TCadenceKeyedRing claimed with NoKey")))
			{
				return Slot;
			}
			Slot.*KeyMember = Key;
			if (NewestKey == NoKey || Key > NewestKey)
			{
				NewestKey = Key;
			}
			return Slot;
		}

		/** The slot Key maps to as it is, whatever key it holds. */
		ElementType& SlotFor(uint64 Key)
		{
			EnsureAllocated();
			return Slots[Key % static_cast<uint64>(Slots.Num())];
		}

		/** Every slot back to default with its key NoKey and the newest key forgotten; the capacity stays. */
		void Reset()
		{
			for (ElementType& Slot : Slots)
			{
				Slot = ElementType();
				Slot.*KeyMember = NoKey;
			}
			NewestKey = NoKey;
		}

		/** Frees the slots; SetCapacity allocates them again. */
		void Empty()
		{
			Slots.Empty();
			NewestKey = NoKey;
		}

		TArray<ElementType>& GetSlots()
		{
			return Slots;
		}

		const TArray<ElementType>& GetSlots() const
		{
			return Slots;
		}

		SIZE_T GetAllocatedSize() const
		{
			return Slots.GetAllocatedSize();
		}

	private:
		/** A ring written before SetCapacity gets one slot: an assertion alone compiles out of shipping builds, where a modulo by zero would follow. */
		void EnsureAllocated()
		{
			if (!ensureMsgf(!Slots.IsEmpty(), TEXT("TCadenceKeyedRing written before SetCapacity")))
			{
				SetCapacity(1);
			}
		}

		TArray<ElementType> Slots;
		uint64 NewestKey = NoKey;
	};
}
