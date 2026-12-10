// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ChaosTestHarness.h"

#include "Misc/AssertionMacros.h"
#include "Tests/EnsureScope.h"

#include "ChaosSpatialPartitions/SpatialClassification.h"
#include "ChaosSpatialPartitions/SpatialHandle.h"
#include "ObjectData.h"
#include "SharedHelpers.h"

namespace Chaos::SpatialPartition
{
	template <typename CallbackType>
	void CheckBadHandleEnsure(CallbackType Callback)
	{
		// Runs Callback and checks that it reported the bad handle with an ensure.
		// It can be reported more than once (e.g. THandleArray also ensures on an out-of-range handle when Chaos checks are enabled).
		// Ensures only report once per call site per process, so the ensure state is reset first.
		ResetEnsureState();
		FEnsureScopeNoBreak EnsureScope;

		Callback();

#if DO_ENSURE
		CHECK(EnsureScope.GetCount() >= 1);
#endif
	}

	inline void BuildHandleTestObjects(TArray<FObjectData>& Objects)
	{
		// Builds a few objects with a category, which the collections require and the library structures ignore.
		BuildObjectList(Objects, 3);
		for (FObjectData& Object : Objects)
		{
			Object.Classification = FSpatialClassification(ESpatialCategory::Dynamic);
		}
	}

	template <typename SpatialPartitionType>
	void TestStaleHandleUpdate(SpatialPartitionType& SpatialPartition)
	{
		// Removes an object, then calls Update with its now stale handle: expects a bad handle ensure and the handle reset.
		TArray<FObjectData> Objects;
		BuildHandleTestObjects(Objects);
		BuildFromObjects(SpatialPartition, Objects);
		FObjectData StaleObject = Objects[0];
		RemoveObject(SpatialPartition, Objects[0]);

		CheckBadHandleEnsure([&SpatialPartition, &StaleObject]() { UpdateObject(SpatialPartition, StaleObject); });

		// The copy still holds the old handle, so only the rejected Update can have reset it.
		CHECK_FALSE(StaleObject.Handle.IsValid());
	}

	template <typename SpatialPartitionType>
	void TestStaleHandleRemove(SpatialPartitionType& SpatialPartition)
	{
		// Removes an object, then calls Remove again with its now stale handle: expects a bad handle ensure and the handle reset.
		TArray<FObjectData> Objects;
		BuildHandleTestObjects(Objects);
		BuildFromObjects(SpatialPartition, Objects);
		FObjectData StaleObject = Objects[0];
		RemoveObject(SpatialPartition, Objects[0]);

		CheckBadHandleEnsure([&SpatialPartition, &StaleObject]() { RemoveObject(SpatialPartition, StaleObject); });

		CHECK_FALSE(StaleObject.Handle.IsValid());
	}

	template <typename SpatialPartitionType>
	void TestInvalidHandle(SpatialPartitionType& SpatialPartition)
	{
		// Calls Update and Remove with a default (INDEX_NONE) handle: expects a bad handle ensure from each.
		FObjectData InvalidObject{ .Aabb = FAABB3(FVec3(0), FVec3(1)), .UserData = 0, .Classification = FSpatialClassification(ESpatialCategory::Dynamic) };

		CheckBadHandleEnsure([&SpatialPartition, &InvalidObject]() { UpdateObject(SpatialPartition, InvalidObject); });
		CheckBadHandleEnsure([&SpatialPartition, &InvalidObject]() { RemoveObject(SpatialPartition, InvalidObject); });
	}
} // namespace Chaos::SpatialPartition
