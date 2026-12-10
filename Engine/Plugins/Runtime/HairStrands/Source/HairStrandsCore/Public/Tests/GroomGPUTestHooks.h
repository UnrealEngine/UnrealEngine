// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "Templates/RefCounting.h"

class FRDGPooledBuffer;
class UGroomAsset;
class UGroomBindingAsset;

namespace UE::Groom::Test
{
	/** Value written to every component of the current deformed positions before the pass. */
	inline constexpr float RBFTestSeedValue = 7.0f;

	/** Runs the meshes/cards RBF pass once on group 0, hair LOD 0, and reads back the deformed positions. False if a resource is missing. Needs a GPU RHI. */
	HAIRSTRANDSCORE_API bool RunMeshesRBFPass(UGroomAsset* Groom, UGroomBindingAsset* Binding, int32 MeshLODIndex, TArray<uint8>& OutPrevious, TArray<uint8>& OutCurrent);
	HAIRSTRANDSCORE_API bool RunCardsRBFPass(UGroomAsset* Groom, UGroomBindingAsset* Binding, int32 MeshLODIndex, TArray<uint8>& OutPrevious, TArray<uint8>& OutCurrent);

	/** Reads back the first NumBytes of Buffer and releases it on the render thread. False if Buffer is null. Needs a GPU RHI. */
	HAIRSTRANDSCORE_API bool ReadBackBuffer(TRefCountPtr<FRDGPooledBuffer>&& Buffer, uint32 NumBytes, TArray<uint8>& Out);

	/** Guides -> strands interpolation of group 0, hair LOD 0, no mesh. */
	struct FStrandsInterpolationRun
	{
		/** Deformed guide points, one per rest guide point; packed against DeformedGuidesOffset. */
		TArray<FVector3f> DeformedGuides;
		FVector3f DeformedGuidesOffset = FVector3f::ZeroVector;

		/** Offset the deformed strands are written against. */
		FVector3f StrandsPositionOffset = FVector3f::ZeroVector;

		/** Output: deformed strands points (NaN where unwritten). */
		TArray<FVector3f> Strands;
	};

	/**
	 * Runs the strands interpolation passes GroomManager issues (GroomInstanceDeformationState.h) on an instance owned here, with the guides deformed
	 * as given. The groom must build interpolation data (simulation or global interpolation enabled). False if a resource is missing. Needs a GPU RHI.
	 */
	HAIRSTRANDSCORE_API bool RunStrandsInterpolation(UGroomAsset* Groom, FStrandsInterpolationRun& InOut);
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
