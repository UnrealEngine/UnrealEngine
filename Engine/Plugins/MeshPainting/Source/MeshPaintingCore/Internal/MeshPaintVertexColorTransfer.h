// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "ImageCore.h"
#include "MeshPaintVertexColorTypes.h"

class UStaticMesh;
class UStaticMeshComponent;
class UTexture;
struct FStaticMeshComponentLODInfo;

#define UE_API MESHPAINTINGCORE_API

/** Copy, paste and propagation of the vertex colors painted on static mesh components. */
namespace UE::MeshPaintingCore
{
	/** What the mesh paint mode copied, kept for the editor session so a paste works after the mode was closed and opened again. */
	struct FMeshPaintClipboard
	{
		/** Copied vertex colors. Meshes are held weakly. */
		TArray<FPerComponentVertexColorData> VertexColors;
		/** Copied mesh paint texture colors. */
		FImage Texture;
	};

	/** The one clipboard of the editor session. Game thread only. */
	UE_API FMeshPaintClipboard& GetMeshPaintClipboard();

	/** Copies mip 0 of InTexture's source into the clipboard texture. */
	UE_API void CopyTextureToClipboard(UTexture& InTexture);

	/**
	 * Writes the component's per instance colors of a LOD into the mesh description of the mesh, through the wedge map
	 * when it matches, else by vertex position.
	 * @return Whether colors were written.
	 */
	UE_API bool PropagateColorsToRawMesh(UStaticMesh& InOutStaticMesh, const int32 InLODIndex, FStaticMeshComponentLODInfo& InOutComponentLODInfo);

	/** Moves the per instance colors of every LOD of each component into its mesh asset and rebuilds the mesh. */
	UE_API void PropagateVertexColorsToAsset(TConstArrayView<UStaticMeshComponent*> InComponents);

	/** Whether PropagateVertexColorsToAsset can run: no two components share a mesh, no mesh is cooked, and some component has per instance colors on InPaintLODIndex. */
	UE_API bool CanPropagateVertexColorsToAsset(TConstArrayView<UStaticMeshComponent*> InComponents, const int32 InPaintLODIndex);

	/** Appends the colors of every LOD of each component, its own colors where it has them, else the mesh's. */
	UE_API void CopyVertexColors(TConstArrayView<UStaticMeshComponent*> InComponents, TArray<FPerComponentVertexColorData>& OutCopiedColors);

	/** Whether no two components share a mesh and some component has per instance colors on InPaintLODIndex. */
	UE_API bool CanCopyInstanceVertexColors(TConstArrayView<UStaticMeshComponent*> InComponents, const int32 InPaintLODIndex);

	/** Gives each component the copied colors of the same mesh and component index, matched by vertex position when the vertex counts differ. */
	UE_API void PasteVertexColors(TConstArrayView<UStaticMeshComponent*> InComponents, TConstArrayView<FPerComponentVertexColorData> InCopiedColors);

	/** Whether some component has copied colors for its mesh and component index. */
	UE_API bool CanPasteInstanceVertexColors(TConstArrayView<UStaticMeshComponent*> InComponents, TConstArrayView<FPerComponentVertexColorData> InCopiedColors);
}

#undef UE_API
