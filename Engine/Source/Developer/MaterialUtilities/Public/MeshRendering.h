// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MeshRendering.h: Simple mesh rendering implementation.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "SceneTypes.h"

class FMaterialRenderProxy;
class UTextureRenderTarget2D;
struct FMaterialMergeData;

/** Class used as an interface for baking materials to textures using mesh/vertex-data */
class FMeshRenderer
{
public:
	/** Renders out textures for each material property for the given material, using the given mesh data or by using a simple tile rendering approach */
	MATERIALUTILITIES_API static bool RenderMaterial(
		FMaterialMergeData& InMaterialData, 
		FMaterialRenderProxy* InMaterialProxy,
		EMaterialProperty InMaterialProperty, 
		UTextureRenderTarget2D* InRenderTarget, 
		TArray<FColor>& OutBMP
		);	

	/** Renders out texcoord scales, a InSize image of FFloat16Color. See the Material.TexCoordScales render endpoint. */
	MATERIALUTILITIES_API static bool RenderMaterialTexCoordScales(
		FMaterialMergeData& InMaterialData, 
		FMaterialRenderProxy* InMaterialProxy,
		FIntPoint InSize, 
		TArray<FFloat16Color>& OutScales
		);	

private:
	/** This class never needs to be instantiated. */
	FMeshRenderer() {}
};
