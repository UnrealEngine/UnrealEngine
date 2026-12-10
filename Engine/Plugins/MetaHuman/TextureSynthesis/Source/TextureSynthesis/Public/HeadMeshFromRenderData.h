// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "TextureSynthesisTypes.h"
#include "UObject/NameTypes.h"

#define UE_API TEXTURESYNTHESIS_API

class USkeletalMesh;

namespace UE::TextureSynthesis
{
/** DefaultHeadMaterialSlotName (TextureSynthesisTypes.h) as a name. */
UE_API FName GetDefaultHeadMaterialSlotName();

/**
 * Copies the head sections (material slot InHeadMaterialSlotName, NAME_None for DefaultHeadMaterialSlotName) of one LOD
 * of a face mesh's render data into a triangle soup for FTextureModel::SetHeadMesh: three corners per triangle, in index
 * buffer order, with mesh-local reference-pose positions and UV channel 0. The slot name is compared with
 * MaterialSlotName and then, where editor data exists, with ImportedMaterialSlotName. Needs the LOD resident with its
 * CPU copies (Allow CPU Access on the LOD in cooked builds). The UVs equal those of MakeHeadMeshFromSkeletalMesh
 * (TextureSynthesisEditor) only when the LOD uses full precision UVs. Game thread only.
 *
 * Returns false and sets OutError on failure: no mesh, not the game thread, no render data for the LOD, the LOD is not
 * resident, the CPU copies were freed, no UV channel 0, no or an ambiguous slot of that name, no section with that slot,
 * no triangles, an index out of range, or a value that is not finite. OutHeadMesh and bOutFullPrecisionUVs are then
 * unchanged. On success bOutFullPrecisionUVs tells whether the LOD stores full precision UVs.
 */
UE_API bool MakeHeadMeshFromRenderData(
	const USkeletalMesh* InFaceMesh,
	FName InHeadMaterialSlotName,
	int32 InLODIndex,
	FHeadMesh& OutHeadMesh,
	bool& bOutFullPrecisionUVs,
	FString& OutError);

/**
 * MakeHeadMeshFromRenderData of LOD 0. Logs a warning the first time it reads a mesh whose LOD 0 stores 16-bit UVs,
 * once per mesh.
 */
UE_API bool MakeHeadMeshFromRenderData(
	const USkeletalMesh* InFaceMesh,
	FName InHeadMaterialSlotName,
	FHeadMesh& OutHeadMesh,
	FString& OutError);
}

#undef UE_API
