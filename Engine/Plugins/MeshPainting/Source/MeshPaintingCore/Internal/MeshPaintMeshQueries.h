// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/Vector.h"

class UMeshComponent;
class UStaticMesh;

#define UE_API MESHPAINTINGCORE_API

/** Read only queries on the meshes of mesh components, from their render data. */
namespace UE::MeshPaintingCore
{
	/** The LOD count of the component's static or skeletal mesh. False, and OutNumLODs unchanged, without one. */
	UE_API bool TryGetNumberOfLODs(UMeshComponent const& InComponent, int32& OutNumLODs);

	/** The LOD count of the component's static or skeletal mesh, 1 without one. */
	UE_API int32 GetNumberOfLODs(UMeshComponent const& InComponent);

	/** The UV channel count of a LOD of the component's static or skeletal mesh, 0 if the LOD doesn't exist. */
	UE_API int32 GetNumberOfUVs(UMeshComponent const& InComponent, const int32 InLODIndex);

	/** The vertex positions of a LOD of the mesh. Empty if the LOD doesn't exist. */
	UE_API TArray<FVector> GetVerticesForLOD(UStaticMesh const& InStaticMesh, const int32 InLODIndex);
}

#undef UE_API
