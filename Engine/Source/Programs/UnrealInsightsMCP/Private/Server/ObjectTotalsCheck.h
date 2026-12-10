// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

namespace TraceServices
{
	class IObjectSnapshot;
}

/**
 * An object's own difference between the traced totals and the inclusive sizes: its traced total, minus the traced totals
 * of the objects outered to it, minus its exclusive size. Positive when the traced total holds memory the inclusive sizes
 * leave out (e.g. a sub-object the walk skipped), negative when it leaves out memory the inclusive sizes count.
 */
struct FObjectTotalsCheckObject
{
	FString Name;
	int64 SystemMemoryBytes = 0;
	int64 VideoMemoryBytes = 0;
};

struct FObjectTotalsCheckClass
{
	FString ClassName;
	uint32 ComparedObjectCount = 0;
	uint32 DifferentObjectCount = 0;
	uint64 TracedAboveBytes = 0;
	uint64 InclusiveAboveBytes = 0;
	/** The largest differences, by system plus video magnitude, largest first. */
	TArray<FObjectTotalsCheckObject> LargestDifferences;
};

/** A snapshot's traced totals compared with its inclusive sizes, each byte counted once, at the object whose own difference holds it. */
struct FObjectTotalsCheck
{
	uint32 SnapshotId = 0;
	uint32 ComparedObjectCount = 0;
	uint32 DifferentObjectCount = 0;
	uint64 TracedAboveBytes = 0;
	uint64 InclusiveAboveBytes = 0;
	/**
	 * The traced totals of the objects whose outer is missing. Through their untraced outer, these bytes can also be in an
	 * ancestor's traced total, and so in TracedAboveBytes, although the inclusive sizes show them as their own roots.
	 */
	uint64 OuterMissingTracedBytes = 0;
	/** The classes with the largest differences, largest first. */
	TArray<FObjectTotalsCheckClass> Classes;
};

namespace UE::InsightsMCP
{

/**
 * Compares a snapshot's traced totals (the IncludeTotalResourceSizes option) with the inclusive sizes the analyzer computes,
 * to validate the inclusive sizes. Packages take part only when the runtime traced package totals too. Keeps the MaxClasses
 * classes with the largest differences. Call with the object provider's read lock held.
 */
[[nodiscard]] FObjectTotalsCheck CheckObjectTotals(const TraceServices::IObjectSnapshot& Snapshot, int32 MaxClasses);

} // namespace UE::InsightsMCP
