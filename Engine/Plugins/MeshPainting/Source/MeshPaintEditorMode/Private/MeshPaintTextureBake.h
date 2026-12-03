// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UMeshComponent;

namespace UE::MeshPaintEditorMode
{
	/** Bakes LOD 0 vertex colors into the static mesh component's mesh paint texture, or into its shared texture asset if it uses one. */
	void BakeVertexColorsToMeshPaintTexture(UMeshComponent* MeshComponent);
}
