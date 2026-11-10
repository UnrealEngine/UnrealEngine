// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"

class UGroomAsset;
class UGroomBindingAsset;

namespace UE::Groom::Test
{
	/** Value written to every component of the current deformed positions before the pass. */
	inline constexpr float RBFTestSeedValue = 7.0f;

	/** Runs the meshes/cards RBF pass once on group 0, hair LOD 0, and reads back the deformed positions. False if a resource is missing. Needs a GPU RHI. */
	HAIRSTRANDSCORE_API bool RunMeshesRBFPass(UGroomAsset* Groom, UGroomBindingAsset* Binding, int32 MeshLODIndex, TArray<uint8>& OutPrevious, TArray<uint8>& OutCurrent);
	HAIRSTRANDSCORE_API bool RunCardsRBFPass(UGroomAsset* Groom, UGroomBindingAsset* Binding, int32 MeshLODIndex, TArray<uint8>& OutPrevious, TArray<uint8>& OutCurrent);
}

#endif // WITH_DEV_AUTOMATION_TESTS
