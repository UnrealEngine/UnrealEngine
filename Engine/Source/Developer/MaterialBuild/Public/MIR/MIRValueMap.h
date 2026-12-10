// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "MIR/MIRModule.h"

#if WITH_EDITOR

namespace MIR
{

// Maps the values of one module to items of type T, in an array indexed by FValue::ModuleIndex. Unlike a map keyed by
// value pointers it hashes nothing, and it takes one slot per value of the module, up to the highest one added.
template <typename T>
class TValueMap
{
public:
	// Reserves room for the values of Module.
	void Reserve(const FModule& Module)
	{
		Slots.Reserve(Module.GetValues().Num());
	}

	// Removes every item, keeping the memory.
	void Reset()
	{
		Slots.Reset();
	}

	// Maps Value to Item, replacing the item it mapped to before if any.
	T& Add(const FValue* Value, T Item)
	{
		FSlot& Slot = GetOrAddSlot(Value);
		Slot.Item = MoveTemp(Item);
		Slot.bSet = true;
		return Slot.Item;
	}

	// Returns the item Value maps to, null if none.
	T* Find(const FValue* Value)
	{
		return Value->ModuleIndex < (uint32)Slots.Num() && Slots[Value->ModuleIndex].bSet ? &Slots[Value->ModuleIndex].Item : nullptr;
	}

	const T* Find(const FValue* Value) const
	{
		return const_cast<TValueMap*>(this)->Find(Value);
	}

	bool Contains(const FValue* Value) const
	{
		return Find(Value) != nullptr;
	}

	// Returns the item Value maps to, which must exist.
	T& operator[](const FValue* Value)
	{
		T* Item = Find(Value);
		check(Item);
		return *Item;
	}

	const T& operator[](const FValue* Value) const
	{
		return const_cast<TValueMap&>(*this)[Value];
	}

private:
	struct FSlot
	{
		T Item{};
		bool bSet = false;
	};

	FSlot& GetOrAddSlot(const FValue* Value)
	{
		if (Value->ModuleIndex >= (uint32)Slots.Num())
		{
			Slots.SetNum(Value->ModuleIndex + 1);
		}
		return Slots[Value->ModuleIndex];
	}

	TArray<FSlot> Slots;
};

// A set of the values of one module, as a flag per value indexed by FValue::ModuleIndex, see TValueMap.
class FValueSet
{
public:
	// Reserves room for the values of Module.
	void Reserve(const FModule& Module)
	{
		Flags.Reserve(Module.GetValues().Num());
	}

	// Adds Value, returns whether it was in the set already.
	bool Add(const FValue* Value)
	{
		if (Value->ModuleIndex >= (uint32)Flags.Num())
		{
			Flags.SetNumZeroed(Value->ModuleIndex + 1);
		}
		const bool bWasInSet = Flags[Value->ModuleIndex];
		Flags[Value->ModuleIndex] = true;
		return bWasInSet;
	}

	bool Contains(const FValue* Value) const
	{
		return Value->ModuleIndex < (uint32)Flags.Num() && Flags[Value->ModuleIndex];
	}

private:
	TArray<bool> Flags;
};

} // namespace MIR

#endif // WITH_EDITOR
