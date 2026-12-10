// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessBindContainerHelper.h"
#include "Containers/PagedArray.h"
#include "Templates/UniquePtr.h"

// Per-binding-kind factory classes, each declared alongside its .cpp. They depend only on
// NessBindContainerHelper.h (never on this file), which is what lets FPropertyBindingFactories
// aggregate them below regardless of which of these headers a translation unit includes first.
#include "NessBindArray.h"
#include "NessDrainBinding.h"
#include "NessBindOverridableContainer.h"
#include "NessBindSet.h"
#include "NessBindMap.h"
#include "NessBindOptional.h"
#include "NessBindInterface.h"
#include "NessBindDelegate.h"
#include "NessBindString.h"

class FField;
class FProperty;

namespace Ness::UE
{

struct FInnerPropertyId;

////////////////////////////////////////////////////////////////////////////////////////////////

struct FFieldBindings
{
	FFieldBindings();
	~FFieldBindings() = default;

	FDualStructId Bind(const FField* Property);
	FDualStructId BindFromSchema(FDualStructId Id);
	FDualStructId Get(const FField* Property) const;

private:
	FDualStructId GetPropertyClassBindId(const FField* Property) const;
	FDualStructId BindEnum(FInnerPropertyId Underlying);
	FDualStructId BindArray(FInnerPropertyId Inner);
	FDualStructId BindSet(FInnerPropertyId Element);
	FDualStructId BindMap(FInnerPropertyId Key, FInnerPropertyId Value);
	FDualStructId BindOptional(FInnerPropertyId Value);

	TMap<FDualStructId, FDualStructId> EnumBindings;
	TMap<FDualStructId, FDualStructId> ArrayBindings;
	TMap<FDualStructId, FDualStructId> SetBindings;
	TMap<uint64, FDualStructId> MapBindings;
	TMap<FDualStructId, FDualStructId> OptionalBindings;
	TArray<TUniquePtr<FProperty>> DefaultProperties;

	const TMap<FName, FDualStructId> NamedPropertyIds; // Named property classes that don't have a cast flag bit
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Persists cloned FRangeBinding arrays for cached member bindings
class FRangeBindingAllocator
{
public:
	TConstArrayView<FRangeBinding> Clone(FRangeBinding Head, TConstArrayView<FRangeBinding> Tail)
	{
		if (Tail.Num() == 0)
		{
			return MakeArrayView(&Ranges.Add_GetRef(Head), 1);
		}

		// Ensure contiguous out range by padding up with dummy tail slice
		static constexpr uint32 PageMax = decltype(Ranges)::MaxPerPage();
		const int32 OutNum = 1 + Tail.Num();
		check(OutNum <= PageMax);
		const int32 NewPages = Align(Ranges.Num() + OutNum, PageMax) / PageMax;
		if (NewPages > Ranges.NumPages() && !Ranges.IsEmpty())
		{
			int32 NumPad = Align(Ranges.Num(), PageMax) - Ranges.Num();
			Ranges.Append(Tail.Slice(0, NumPad));
			check(Ranges.Num() % PageMax == 0);
		}

		const FRangeBinding* OutData = &Ranges.Add_GetRef(Head);
		Ranges.Append(Tail);
		return MakeArrayView(OutData, OutNum);
	}

	TConstArrayView<FRangeBinding> Clone(TConstArrayView<FRangeBinding> Src)
	{
		if (Src.Num())
		{
			return Clone(Src[0], Src.RightChop(1));
		}
		return {};
	}

	void Reset()
	{
		Ranges.Reset();
	}

	void Empty()
	{
		Ranges.Empty();
	}

private:
	TPagedArray<FRangeBinding, 1024> Ranges;
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Factory caches for reflection-driven property bindings
struct FPropertyBindingFactories
{
	// Declared first so it outlives the factories below, whose cached member bindings
	// reference cloned range arrays in this arena
	FRangeBindingAllocator				PersistentRanges;
	// Scratch for range arrays that only live for one bind batch, reset by the batch drivers
	FRangeBindingAllocator				BindScratch;
	// Declared before the factories so it is destroyed after them, their dtors may still park bindings
	FBindingDrainQueue					ExpiredBindings;

	FArrayPropertyBindings				Arrays;
	FOverridableArrayBindings			OverridableArrays;
	FSetBindings						Sets;
	FMapBindings						Maps;
	FOverridableMapBindings				OverridableMaps;
	FPairBindings						Pairs;
	FOptionalBindings					Optionals;
	FInterfaceBindings					Interfaces;
	FSparseDelegateBindings				SparseDelegates;
	FStringBindings						Strings;
	FFieldBindings						Fields;
};

} // namespace Ness::UE
