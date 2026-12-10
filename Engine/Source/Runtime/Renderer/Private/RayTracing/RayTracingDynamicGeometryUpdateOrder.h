// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SceneRenderingAllocator.h"

namespace UE::RayTracing::DynamicGeometry
{
	/** Refit ranking keys. */
	struct FUpdateRank
	{
		uint64 LastUpdatedFrame = 0;
		uint32 NumUpdatesSinceLastBuild = 0;
		float Priority = 0.0f;
	};

	struct FMergedUpdate
	{
		int32 Index = INDEX_NONE;
		bool bExternal = false;

		bool operator==(const FMergedUpdate& Other) const
		{
			return Index == Other.Index && bExternal == Other.bExternal;
		}
	};

	/** Priority based: lower Priority first. Otherwise older LastUpdatedFrame first, then more updates since the last build. */
	bool IsUpdatedBefore(const FUpdateRank& A, const FUpdateRank& B, bool bPriorityBased);

	/** Merges external refits, stably sorted by IsUpdatedBefore, into the manager's sorted refits; internal first on ties. */
	void MergeRefitOrder(TConstArrayView<FUpdateRank> Internal, TConstArrayView<FUpdateRank> External, bool bPriorityBased, TArray<FMergedUpdate, SceneRenderingAllocator>& OutOrder);
}
