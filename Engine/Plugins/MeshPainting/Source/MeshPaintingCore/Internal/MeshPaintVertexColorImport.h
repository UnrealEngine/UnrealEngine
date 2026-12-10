// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"

class UMeshComponent;
class USkeletalMesh;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture2D;

#define UE_API MESHPAINTINGCORE_API

/** Imports vertex colors from a texture, sampled at each vertex's UV (nearest texel). */
namespace UE::MeshPaintingCore
{
	struct FMeshPaintVertexColorImportParams
	{
		/** UV channel the texture is sampled with. */
		int32 UVIndex = 0;
		/** LOD whose vertex colors are written. */
		int32 LODIndex = 0;
		/** Texture channels to import, the others are written as 0. */
		bool bRed = true;
		bool bGreen = true;
		bool bBlue = true;
		bool bAlpha = true;

		FColor CreateColorMask() const
		{
			FColor Mask = FColor::Black;
			Mask.R = bRed ? 255 : 0;
			Mask.G = bGreen ? 255 : 0;
			Mask.B = bBlue ? 255 : 0;
			Mask.A = bAlpha ? 255 : 0;
			return Mask;
		}
	};

	/** Writes the texture into the vertex colors of a LOD of the mesh asset's render data. */
	UE_API void ImportVertexColorsToStaticMesh(UStaticMesh& InOutMesh, FMeshPaintVertexColorImportParams const& InParams, UTexture2D& InTexture);

	/** Writes the texture into the per instance vertex colors of a LOD of the component. */
	UE_API void ImportVertexColorsToStaticMeshComponent(UStaticMeshComponent& InOutComponent, FMeshPaintVertexColorImportParams const& InParams, UTexture2D& InTexture);

	/** Writes the texture into the vertex colors of a LOD of the skeletal mesh, and stops reimport from replacing them. */
	UE_API void ImportVertexColorsToSkeletalMesh(USkeletalMesh& InOutMesh, FMeshPaintVertexColorImportParams const& InParams, UTexture2D& InTexture);

	/**
	 * Writes the component's mesh paint texture into the per instance vertex colors of LOD 0, sampled at the mesh paint UV.
	 * Nearest texel, unlike PropagateMeshPaintTextureToVertexColors which samples bilinearly on every LOD.
	 */
	UE_API void ImportVertexColorsFromMeshPaintTexture(UMeshComponent& InOutComponent);

	/** The BGRA8 mip data texel at a UV in [0, 1), masked, made linear if the texture is sRGB. Black outside [0, 1). */
	UE_API FColor PickVertexColorFromTextureData(uint8 const* InMipData, FVector2D const& InUV, UTexture2D const& InTexture, const FColor InColorMask);
}

#undef UE_API
