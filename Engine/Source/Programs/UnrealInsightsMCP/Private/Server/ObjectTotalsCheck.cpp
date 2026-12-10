// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ObjectTotalsCheck.h"

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Math/UnrealMathUtility.h"
#include "TraceServices/Model/ObjectProvider.h"

namespace UE::InsightsMCP
{

namespace ObjectTotalsCheckPrivate
{
	constexpr uint32 InvalidObjectId = uint32(-1);

	bool IsPackage(const TraceServices::FObjectInfo& Object)
	{
		return EnumHasAnyFlags(Object.FlagsEx, TraceServices::EObjectInfoFlags::IsPackage);
	}

	/** The outer an object's inclusive size adds to, as the analyzer rolls it up, or InvalidObjectId for a root. */
	uint32 GetInclusiveSizeParentId(const TraceServices::FObjectInfo& Object)
	{
		return EnumHasAnyFlags(Object.FlagsEx, TraceServices::EObjectInfoFlags::IsPackage | TraceServices::EObjectInfoFlags::IsOuterMissing) ? InvalidObjectId : Object.OuterId;
	}

	/** The traced total of ObjectId, or nullptr when it has none. Call with ascending ObjectIds; InOutIndex walks along TracedTotals. */
	const TraceServices::FObjectTracedTotal* FindNextTracedTotal(TConstArrayView<TraceServices::FObjectTracedTotal> TracedTotals, uint32 ObjectId, int32& InOutIndex)
	{
		while (InOutIndex < TracedTotals.Num() && TracedTotals[InOutIndex].ObjectId < ObjectId)
		{
			++InOutIndex;
		}
		return (InOutIndex < TracedTotals.Num() && TracedTotals[InOutIndex].ObjectId == ObjectId) ? &TracedTotals[InOutIndex] : nullptr;
	}

	int64 GetDifferenceMagnitude(const FObjectTotalsCheckObject& Difference)
	{
		return FMath::Abs(Difference.SystemMemoryBytes) + FMath::Abs(Difference.VideoMemoryBytes);
	}

	void AddToLargestDifferences(TArray<FObjectTotalsCheckObject>& Largest, const TCHAR* Name, int64 SystemDifference, int64 VideoDifference)
	{
		constexpr int32 MaxLargestDifferences = 5;
		if (Largest.Num() >= MaxLargestDifferences && FMath::Abs(SystemDifference) + FMath::Abs(VideoDifference) <= GetDifferenceMagnitude(Largest.Last()))
		{
			return;
		}
		Largest.Add(FObjectTotalsCheckObject{ Name, SystemDifference, VideoDifference });
		Largest.Sort([](const FObjectTotalsCheckObject& A, const FObjectTotalsCheckObject& B)
			{
				return GetDifferenceMagnitude(A) > GetDifferenceMagnitude(B);
			});
		if (Largest.Num() > MaxLargestDifferences)
		{
			Largest.SetNum(MaxLargestDifferences);
		}
	}

	FObjectTotalsCheckClass& FindOrAddClass(FObjectTotalsCheck& Check, TMap<uint32, int32>& ClassIndices, const TraceServices::IObjectSnapshot& Snapshot, uint32 ClassId)
	{
		int32& ClassIndex = ClassIndices.FindOrAdd(ClassId, INDEX_NONE);
		if (ClassIndex != INDEX_NONE)
		{
			return Check.Classes[ClassIndex];
		}
		ClassIndex = Check.Classes.Num();
		FObjectTotalsCheckClass& Class = Check.Classes.AddDefaulted_GetRef();
		const TraceServices::FObjectInfo* ClassObject = Snapshot.GetObject(ClassId);
		Class.ClassName = ClassObject ? ClassObject->Name : TEXT("<unknown>");
		return Class;
	}
}

FObjectTotalsCheck CheckObjectTotals(const TraceServices::IObjectSnapshot& Snapshot, int32 MaxClasses)
{
	using namespace ObjectTotalsCheckPrivate;

	FObjectTotalsCheck Check;
	Check.SnapshotId = Snapshot.GetId();

	const TConstArrayView<TraceServices::FObjectTracedTotal> TracedTotals = Snapshot.GetTracedTotalMemorySizes();
	if (TracedTotals.IsEmpty())
	{
		return Check;
	}

	const TConstArrayView<TraceServices::FObjectInfo> Objects = Snapshot.GetObjectsArray();

	// Without traced package totals, a package's difference would be its whole contents; its top-level objects act as roots instead.
	bool bArePackagesTraced = false;
	TArray<uint64> TracedChildrenSystemMemoryBytes;
	TArray<uint64> TracedChildrenVideoMemoryBytes;
	TracedChildrenSystemMemoryBytes.SetNumZeroed(Objects.Num());
	TracedChildrenVideoMemoryBytes.SetNumZeroed(Objects.Num());
	for (const TraceServices::FObjectTracedTotal& Traced : TracedTotals)
	{
		const TraceServices::FObjectInfo& Object = Objects[Traced.ObjectId];
		bArePackagesTraced |= IsPackage(Object);

		const uint32 ParentId = GetInclusiveSizeParentId(Object);
		if (ParentId != InvalidObjectId)
		{
			TracedChildrenSystemMemoryBytes[ParentId] += Traced.SystemMemoryBytes;
			TracedChildrenVideoMemoryBytes[ParentId] += Traced.VideoMemoryBytes;
		}
	}

	TMap<uint32, int32> ClassIndices;
	int32 TracedIndex = 0;
	for (const TraceServices::FObjectInfo& Object : Objects)
	{
		if (Object.Id == InvalidObjectId || (IsPackage(Object) && !bArePackagesTraced))
		{
			continue;
		}

		const TraceServices::FObjectTracedTotal* Traced = FindNextTracedTotal(TracedTotals, Object.Id, TracedIndex);
		const uint64 TracedChildrenSystem = TracedChildrenSystemMemoryBytes[Object.Id];
		const uint64 TracedChildrenVideo = TracedChildrenVideoMemoryBytes[Object.Id];
		if (!Traced && Object.SystemMemoryBytes == 0 && Object.VideoMemoryBytes == 0 && TracedChildrenSystem == 0 && TracedChildrenVideo == 0)
		{
			continue;
		}

		const int64 SystemDifference = int64(Traced ? Traced->SystemMemoryBytes : 0) - int64(TracedChildrenSystem) - int64(Object.SystemMemoryBytes);
		const int64 VideoDifference = int64(Traced ? Traced->VideoMemoryBytes : 0) - int64(TracedChildrenVideo) - int64(Object.VideoMemoryBytes);

		FObjectTotalsCheckClass& Class = FindOrAddClass(Check, ClassIndices, Snapshot, Object.ClassId);
		++Class.ComparedObjectCount;
		++Check.ComparedObjectCount;

		if (Traced && EnumHasAnyFlags(Object.FlagsEx, TraceServices::EObjectInfoFlags::IsOuterMissing))
		{
			Check.OuterMissingTracedBytes += Traced->SystemMemoryBytes + Traced->VideoMemoryBytes;
		}

		if (SystemDifference == 0 && VideoDifference == 0)
		{
			continue;
		}

		const uint64 TracedAboveBytes = uint64(FMath::Max<int64>(SystemDifference, 0)) + uint64(FMath::Max<int64>(VideoDifference, 0));
		const uint64 InclusiveAboveBytes = uint64(FMath::Max<int64>(-SystemDifference, 0)) + uint64(FMath::Max<int64>(-VideoDifference, 0));
		++Class.DifferentObjectCount;
		Class.TracedAboveBytes += TracedAboveBytes;
		Class.InclusiveAboveBytes += InclusiveAboveBytes;
		++Check.DifferentObjectCount;
		Check.TracedAboveBytes += TracedAboveBytes;
		Check.InclusiveAboveBytes += InclusiveAboveBytes;

		AddToLargestDifferences(Class.LargestDifferences, Object.Name, SystemDifference, VideoDifference);
	}

	Check.Classes.RemoveAll([](const FObjectTotalsCheckClass& Class)
		{
			return Class.DifferentObjectCount == 0;
		});
	Check.Classes.Sort([](const FObjectTotalsCheckClass& A, const FObjectTotalsCheckClass& B)
		{
			return A.TracedAboveBytes + A.InclusiveAboveBytes > B.TracedAboveBytes + B.InclusiveAboveBytes;
		});
	if (Check.Classes.Num() > MaxClasses)
	{
		Check.Classes.SetNum(MaxClasses);
	}
	return Check;
}

} // namespace UE::InsightsMCP
