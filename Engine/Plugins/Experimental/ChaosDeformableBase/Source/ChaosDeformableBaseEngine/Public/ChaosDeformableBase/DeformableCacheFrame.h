// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ClothingSimulationCacheData.h"
#include "Containers/ArrayView.h"
#include "Math/Transform.h"
#include "Templates/Function.h"

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

namespace UE::Chaos::Deformable
{
	/** One cached simulation frame handed by a cache adapter to its proxy: solver space particle states and the recorded reference transform per simulation group. */
	using FDeformableCacheFrame = FClothingSimulationCacheData;

	/** Contiguous span of global (cached) particle indices owned by one simulation group. */
	struct FDeformableCacheParticleRange
	{
		int32 Offset = 0;
		int32 Num = 0;
		int32 GroupId = INDEX_NONE;
	};

	/**
	 * Rotate cached particle states by the reference rotation change since recording, so that the cached simulation follows the current facing.
	 * Only the rotation is rebased: positions are relative to the solver origin, which already follows the component's translation.
	 * Exact while the reference bone keeps the recorded pose relative to the component. Consumes the frame's recorded reference transforms.
	 * @param ParticleRanges The global particle ranges of the simulation groups, sorted by offset.
	 * @param GetCurrentReferenceTransform Return the current reference transform of a simulation group, or null.
	 */
	UE_API void RebaseCacheFrame(
		FDeformableCacheFrame& CacheFrame,
		TConstArrayView<FDeformableCacheParticleRange> ParticleRanges,
		TFunctionRef<const FTransform*(int32 SimulationGroupId)> GetCurrentReferenceTransform);

	/** Return the index of the range containing a global particle index, or INDEX_NONE. The ranges must be sorted by offset. */
	UE_API int32 FindCacheParticleRange(TConstArrayView<FDeformableCacheParticleRange> ParticleRanges, int32 ParticleIndex);
}

#undef UE_API
