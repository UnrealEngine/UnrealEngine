// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectKey.h"

#define UE_API MESHPAINTINGCORE_API

class UTexture2D;

namespace UE::MeshPaintingCore
{
	/** Red channel of a texture source as float mips, shared by the CPU and GPU backends. */
	class FMeshPaintBrushAlpha
	{
	public:
		/** Null when the texture has no readable source. */
		UE_API static TSharedPtr<const FMeshPaintBrushAlpha> Create(UTexture2D const* InTexture);

		int32 GetNumMips() const
		{
			return MipSizes.Num();
		}

		FIntPoint GetMipSize(const int32 InMip) const
		{
			return MipSizes[InMip];
		}

		/** Texels of a mip, row by row, V 0 first. */
		TConstArrayView<float> GetMip(const int32 InMip) const
		{
			return Mips[InMip];
		}

		/** Trilinear, clamped addressing, V 0 at the top. */
		UE_API float Sample(FVector2f const& InUV, const float InMip) const;

	private:
		FMeshPaintBrushAlpha() = default;

		float SampleBilinear(const int32 InMip, FVector2f const& InUV) const;

		TArray<FIntPoint> MipSizes;
		TArray<TArray<float>> Mips;
	};
}

namespace UE::MeshPaintingCore::Private
{
	/** Decoded brush alphas by texture. An entry is decoded again when the texture source or its sRGB flag changes. */
	class FBrushAlphaCache
	{
	public:
		/** Null when the texture is null or has no readable source. */
		TSharedPtr<const FMeshPaintBrushAlpha> FindOrAdd(UTexture2D const* InTexture);

	private:
		struct FEntry
		{
			FGuid SourceId;
			/** The decode converts an sRGB source to linear, so the flag is part of the key. */
			bool bSRGB = false;
			TSharedPtr<const FMeshPaintBrushAlpha> Alpha;
		};

		TMap<TObjectKey<UTexture2D>, FEntry> Entries;
	};
}

#undef UE_API
