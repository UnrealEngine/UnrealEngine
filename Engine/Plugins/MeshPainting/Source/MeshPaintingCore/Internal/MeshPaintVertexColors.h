// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Color.h"

class IMeshPaintComponentAdapter;
class UMeshComponent;
class USkeletalMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;

#define UE_API MESHPAINTINGCORE_API

/** Stateless operations on the vertex colors owned by mesh components and their meshes. They need no tool, mode or selection. */
namespace UE::MeshPaintingCore
{
	/** Removes the per instance vertex colors of every LOD of the component. */
	UE_API void RemoveComponentInstanceVertexColors(UStaticMeshComponent& InOutComponent);

	/** The vertex colors of a LOD of the mesh asset. Empty if the LOD doesn't exist. */
	UE_API TArray<FColor> GetColorDataForLOD(UStaticMesh const& InStaticMesh, const int32 InLODIndex);

	/** The per instance vertex colors of a LOD of the component. Empty if it has none. */
	UE_API TArray<FColor> GetInstanceColorDataForLOD(UStaticMeshComponent const& InComponent, const int32 InLODIndex);

	/** Replaces the per instance vertex colors of a LOD of the component. */
	UE_API void SetInstanceColorDataForLOD(UStaticMeshComponent& InOutComponent, const int32 InLODIndex, TConstArrayView<FColor> InColors);

	/** Fills the per instance vertex colors of a LOD of the component with InFillColor, in the channels InMaskColor sets. */
	UE_API void FillInstanceColorDataForLOD(UStaticMeshComponent& InOutComponent, const int32 InLODIndex, const FColor InFillColor, const FColor InMaskColor);

	/** Writes InFillColor into the bits of InOutColor that InMaskColor sets. */
	UE_API void ApplyFillWithMask(FColor& InOutColor, FColor const& InMaskColor, FColor const& InFillColor);

	/** Size in bytes of the vertex color buffer of a LOD, the component's own colors if bInInstance, else the mesh asset's. */
	UE_API uint32 GetVertexColorBufferSize(UMeshComponent const& InComponent, const int32 InLODIndex, const bool bInInstance);

	/** Size in bytes of the per instance vertex colors of a LOD of the component. */
	UE_API int32 GetInstanceColorDataBytes(UStaticMeshComponent const& InComponent, const int32 InLODIndex);

	/** Whether LODs above 0 have their own painted colors instead of colors propagated from LOD 0. */
	UE_API bool DoesMeshComponentContainPerLODColors(UMeshComponent const& InComponent);

	/** Removes the per instance colors of every LOD above 0 from the static mesh components among InComponents. */
	UE_API void RemovePerLODColors(TConstArrayView<UMeshComponent*> InComponents);

	/**
	 * Remaps the vertex colors painted on LOD 0 onto every other LOD, replacing custom per LOD colors, through the
	 * adapter of the component (IMeshPaintComponentAdapter::ApplyVertexColorsToAllLODs).
	 * @param InAdapter	LOD 0 adapter of the component.
	 */
	UE_API void ApplyVertexColorsToAllLODs(IMeshPaintComponentAdapter& InAdapter, UMeshComponent* InMeshComponent);

	namespace Private
	{
		/** The propagation of the static and skeletal mesh adapters. */
		void ApplyVertexColorsToAllStaticMeshLODs(UStaticMeshComponent* StaticMeshComponent);
		/** @param GeometryInfo	LOD 0 adapter of the component, to release and restore the render data. */
		void ApplyVertexColorsToAllSkeletalMeshLODs(IMeshPaintComponentAdapter& GeometryInfo, USkeletalMeshComponent* SkeletalMeshComponent);
	}
}

#undef UE_API
