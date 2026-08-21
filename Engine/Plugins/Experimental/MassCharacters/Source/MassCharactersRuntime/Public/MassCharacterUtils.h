// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "UObject/ObjectPtr.h"

#define UE_API MASSCHARACTERSRUNTIME_API

class USkeletalMesh;

namespace UE::MassCharacters
{
	/** Utilities to help use SkeletalMeshes with MassCharacter */
	struct SkeletalMeshUtils
	{
		/**
		 * Generates a unified bone map and converts skin weight indices at runtime for a set of SkeletalMeshes.
		 * Meshes may be skipped if render data is missing or does not have CPU access.
		 * NOTE: This only modifies runtime data. To persist the unified bone map, enable "Optimize For Instancing" in the mesh's build settings.
		 */
		UE_API static void ConvertToUnifiedBoneMap(TArrayView<TObjectPtr<USkeletalMesh>> Meshes);
	};
}

#undef UE_API