// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/SecureHash.h"
#include "SkeletalMeshTypes.h"
#include "UObject/Class.h"
#include "DeformableLodTransitionDataCache.generated.h"

class FArchive;

/** Cached LOD transition skinning data for one LOD of a simulation model, shared by the cloth and deformable asset builds. */
USTRUCT()
struct FChaosDeformableLodTransitionDataCache
{
	GENERATED_BODY()

	/** Hash of this model. Require valid hash of Up and Down models to be able to re-use the transition data. */
	FMD5Hash ModelHash;

	/** LOD Transition mesh to mesh skinning weights. */
	TArray<FMeshToMeshVertData> LODTransitionUpData;
	TArray<FMeshToMeshVertData> LODTransitionDownData;

	// Custom serialize for MD5Hash
	CHAOSDEFORMABLEBASEENGINE_API bool Serialize(FArchive& Ar);
};

template<>
struct TStructOpsTypeTraits<FChaosDeformableLodTransitionDataCache> : public TStructOpsTypeTraitsBase2<FChaosDeformableLodTransitionDataCache>
{
	enum
	{
		WithSerializer = true,
	};
};
