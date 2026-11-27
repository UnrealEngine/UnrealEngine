// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class IMeshPaintComponentAdapter;
class UMeshComponent;
class UStaticMeshComponent;

/** Stateless operations on the paint data owned by mesh components. They need no tool, mode or selection. */
namespace UE::MeshPaintingCore
{
	/**
	 * Remaps the vertex colors painted on LOD 0 onto every other LOD, replacing custom per LOD colors.
	 * Does nothing for components that are neither static nor skeletal mesh components.
	 * @param InAdapter	LOD 0 adapter of the component. Only used by skeletal meshes, to release and restore the render data.
	 */
	MESHPAINTINGCORE_API void ApplyVertexColorsToAllLODs(IMeshPaintComponentAdapter& InAdapter, UMeshComponent* InMeshComponent);

	/**
	 * Gives the component its own empty mesh paint texture, at the resolution the component asks for.
	 * @return False, and nothing changes, if the component already has a texture or doesn't support texture color painting.
	 */
	MESHPAINTINGCORE_API bool CreateComponentMeshPaintTexture(UStaticMeshComponent* InStaticMeshComponent);
}
