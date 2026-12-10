// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosSpatialPartitions/Common.h"

UE_EXPERIMENTAL(5.8, "The new spatial partition module is experimental")
namespace Chaos::SpatialPartition
{
	struct FAabbTreeLeafElement
	{
		CHAOSSPATIALPARTITIONS_API FVec3 GetCenter() const;
		CHAOSSPATIALPARTITIONS_API const FAABB3& GetAabb() const;

		FAABB3 Aabb = FAABB3::EmptyAABB();
		int32 Index = INDEX_NONE;
	};

	struct FAabbTreeLeaf
	{
		CHAOSSPATIALPARTITIONS_API void Build(const TArrayView<const FAabbTreeLeafElement>& InElements, const int32 InNodeIndex);
		CHAOSSPATIALPARTITIONS_API void RecomputeAabb();
		// Updates the given element's aabb, returning false if the element doesn't exist. Doesn't recompute the leaf's aabb.
		CHAOSSPATIALPARTITIONS_API bool UpdateElementAabb(const int32 ElementIndex, const FAABB3& InAabb);

		FAABB3 Aabb = FAABB3::EmptyAABB();
		TArray<FAabbTreeLeafElement> Elements;
		int32 NodeIndex = INDEX_NONE;
	};
} // namespace Chaos::SpatialPartition
