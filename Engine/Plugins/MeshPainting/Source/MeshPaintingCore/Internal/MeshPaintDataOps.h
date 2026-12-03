// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class IMeshPaintComponentAdapter;
class UMeshComponent;
class USkeletalMeshComponent;
class UStaticMeshComponent;

/** Stateless operations on the paint data owned by mesh components. They need no tool, mode or selection. */
namespace UE::MeshPaintingCore
{
	/**
	 * Remaps the vertex colors painted on LOD 0 onto every other LOD, replacing custom per LOD colors, through the
	 * adapter of the component (IMeshPaintComponentAdapter::ApplyVertexColorsToAllLODs).
	 * @param InAdapter	LOD 0 adapter of the component.
	 */
	MESHPAINTINGCORE_API void ApplyVertexColorsToAllLODs(IMeshPaintComponentAdapter& InAdapter, UMeshComponent* InMeshComponent);

	/**
	 * Gives the component its own empty mesh paint texture, at the resolution the component asks for.
	 * @return False, and nothing changes, if the component already has a texture or doesn't support texture color painting.
	 */
	MESHPAINTINGCORE_API bool CreateComponentMeshPaintTexture(UStaticMeshComponent* InStaticMeshComponent);

	namespace Private
	{
		/** The propagation of the static and skeletal mesh adapters. */
		void ApplyVertexColorsToAllStaticMeshLODs(UStaticMeshComponent* StaticMeshComponent);
		/** @param GeometryInfo	LOD 0 adapter of the component, to release and restore the render data. */
		void ApplyVertexColorsToAllSkeletalMeshLODs(IMeshPaintComponentAdapter& GeometryInfo, USkeletalMeshComponent* SkeletalMeshComponent);
	}
}
