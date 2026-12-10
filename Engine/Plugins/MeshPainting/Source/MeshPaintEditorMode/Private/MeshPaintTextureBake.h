// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class UMeshComponent;

namespace UE::MeshPaintEditorMode
{
	/** Bakes LOD 0 vertex colors into the static mesh component's mesh paint texture, or into its shared texture asset if it uses one. */
	void BakeVertexColorsToMeshPaintTexture(UMeshComponent* MeshComponent);
}
