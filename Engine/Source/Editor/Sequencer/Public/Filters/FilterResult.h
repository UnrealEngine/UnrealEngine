// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Misc/AssertionMacros.h"
#include "Misc/EnumClassFlags.h"

namespace UE::Sequencer
{
/** Describes what a filter wants to happen to an item. */
enum class EItemFilterState : uint8
{
	/** The item should be displayed to the user. */
	Include,
	/** The item should not be displayed to the user. */
	Exclude,
	/** The filter does not care. Let other filters decide. */
	DoNotCare
};

/** @return Include if either is set to Include and the other to Include or DoNotCare, Exclude if either is set to exclude, and DoNotCare otherwise. */
EItemFilterState Combine(EItemFilterState InLeft, EItemFilterState InRight);

/** Additional info filters may want to return after having evaluated an item. */
enum class EFilterResultFlags : uint8
{
	None,
	
	/** 
	 * Apply EItemFilterState to all children. 
	 * Example: 
	 * - Suppose EItemFilterState::Include is returned on "Cube.Transform" 
	 * - Also assume EItemFilterState::Include for "Cube.Transform.Location", "Cube.Transform.Location.X", etc. 
	 * This allows filter optimization to optimize needless evaluation.
	 */
	ApplyResultToChildren = 1 << 0
};
ENUM_CLASS_FLAGS(EFilterResultFlags);

/** The result of evaluating a filter. */
struct FFilterResult
{
	/** What should happen to the item state */
	EItemFilterState ItemState;
	
	/** Additional information the filtered returned, e.g. that the filter need not be invoked for children. */
	EFilterResultFlags Flags;

	explicit FFilterResult(EItemFilterState ItemState, EFilterResultFlags Flags = EFilterResultFlags::None)
		: ItemState(ItemState)
		, Flags(Flags)
	{}
};
}

namespace UE::Sequencer
{
inline EItemFilterState Combine(EItemFilterState InLeft, EItemFilterState InRight)
{
	switch (InLeft)
	{
	case EItemFilterState::Include: return InRight == EItemFilterState::Exclude ? EItemFilterState::Exclude : InLeft;
	case EItemFilterState::Exclude: return EItemFilterState::Exclude;
	case EItemFilterState::DoNotCare: return InRight;
	default: checkNoEntry(); return EItemFilterState::DoNotCare;
	}
}
}