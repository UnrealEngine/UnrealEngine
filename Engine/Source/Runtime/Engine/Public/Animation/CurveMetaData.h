// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"
#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/ContainersFwd.h"
#include "HAL/Platform.h"
#include "CurveMetaData.generated.h"

class FArchive;
struct FBoneReference;

/** in the future if we need more bools, please convert to bitfield 
 * These are not saved in asset but per skeleton. 
 */
USTRUCT()
struct FAnimCurveType
{
	GENERATED_BODY()

	UPROPERTY()
	bool bMaterial;

	UPROPERTY()
	bool bMorphtarget;

	FAnimCurveType(bool bInMorphtarget = false, bool bInMaterial = false)
		: bMaterial(bInMaterial)
		, bMorphtarget(bInMorphtarget)
	{
	}
};

/** Curve Meta Data for each name
 * Unfortunately this should be linked to FName, but no GUID because we don't have GUID in run-time
 * We only add this if anything changed, by default, it is attribute curve
 */
USTRUCT()
struct FCurveMetaData
{
	GENERATED_BODY()

	/** connected bones to this meta data */
	UPROPERTY()
	TArray<FBoneReference> LinkedBones;
	
	/* max LOD (lowest LOD) to evaluate this. -1 means it will evaluate all the time. */
	UPROPERTY()
	uint8 MaxLOD;

	/** Curve type flags */
	UPROPERTY()
	FAnimCurveType Type;

	friend FArchive& operator<<(FArchive& Ar, FCurveMetaData& B);

	ENGINE_API bool Serialize(FArchive& Ar);

	ENGINE_API FCurveMetaData();
};
