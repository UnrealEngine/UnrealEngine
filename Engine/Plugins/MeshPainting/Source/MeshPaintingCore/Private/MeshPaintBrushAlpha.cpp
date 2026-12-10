// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintBrushAlpha.h"

#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "Math/UnrealMathUtility.h"
#include "MeshPaintStrokeUtils.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::MeshPaintingCore
{
	namespace Private
	{
		/** Largest side of mip 0. A larger source starts from its first box filtered mip that fits. */
		constexpr int32 GMaxBrushAlphaSize = 1024;

		/**
		 * Box filters a mip to half its size, rounded down and at least 1, as the mips of a GPU texture are sized.
		 * A texel averages the source texels it covers, so for an odd size the last source texel goes into the last texel.
		 */
		static void DownsampleMip(FIntPoint const& InSize, TConstArrayView<float> InTexels, FIntPoint& OutSize, TArray<float>& OutTexels)
		{
			OutSize = FIntPoint(FMath::Max(InSize.X / 2, 1), FMath::Max(InSize.Y / 2, 1));
			OutTexels.SetNumUninitialized(OutSize.X * OutSize.Y);
			for (int32 Y = 0; Y < OutSize.Y; ++Y)
			{
				const int32 MinY = (int32)((int64)Y * InSize.Y / OutSize.Y);
				const int32 MaxY = (int32)(((int64)Y + 1) * InSize.Y / OutSize.Y);
				for (int32 X = 0; X < OutSize.X; ++X)
				{
					const int32 MinX = (int32)((int64)X * InSize.X / OutSize.X);
					const int32 MaxX = (int32)(((int64)X + 1) * InSize.X / OutSize.X);
					double Sum = 0.0;
					for (int32 SourceY = MinY; SourceY < MaxY; ++SourceY)
					{
						for (int32 SourceX = MinX; SourceX < MaxX; ++SourceX)
						{
							Sum += InTexels[SourceY * InSize.X + SourceX];
						}
					}
					OutTexels[Y * OutSize.X + X] = (float)(Sum / (double)((MaxX - MinX) * (MaxY - MinY)));
				}
			}
		}
	}

	TSharedPtr<const FMeshPaintBrushAlpha> FMeshPaintBrushAlpha::Create(UTexture2D const* InTexture)
	{
		// Reading the source locks its bulk data, which the texture API doesn't do through a const texture. The texture is left as it was.
		FImage Image;
		ERawImageFormat::Type SourceFormat = ERawImageFormat::BGRA8;
		EGammaSpace SourceGammaSpace = EGammaSpace::Linear;
		if (!Private::DecodeTextureSource(const_cast<UTexture2D*>(InTexture), Image, SourceFormat, SourceGammaSpace) || Image.SizeX <= 0 || Image.SizeY <= 0)
		{
			return nullptr;
		}

		FIntPoint Size(Image.SizeX, Image.SizeY);
		TArray<float> Texels;
		Texels.Reserve(Size.X * Size.Y);
		for (FLinearColor const& Color : Image.AsRGBA32F())
		{
			Texels.Add(Color.R);
		}
		Image = FImage();

		while (Size.X > Private::GMaxBrushAlphaSize || Size.Y > Private::GMaxBrushAlphaSize)
		{
			FIntPoint SmallerSize;
			TArray<float> SmallerTexels;
			Private::DownsampleMip(Size, Texels, SmallerSize, SmallerTexels);
			Size = SmallerSize;
			Texels = MoveTemp(SmallerTexels);
		}

		TSharedPtr<FMeshPaintBrushAlpha> Alpha = MakeShareable(new FMeshPaintBrushAlpha());
		Alpha->MipSizes.Add(Size);
		Alpha->Mips.Add(MoveTemp(Texels));
		while (Size != FIntPoint(1, 1))
		{
			FIntPoint SmallerSize;
			TArray<float> SmallerTexels;
			Private::DownsampleMip(Size, Alpha->Mips.Last(), SmallerSize, SmallerTexels);
			Size = SmallerSize;
			Alpha->MipSizes.Add(SmallerSize);
			Alpha->Mips.Add(MoveTemp(SmallerTexels));
		}
		return Alpha;
	}

	float FMeshPaintBrushAlpha::Sample(FVector2f const& InUV, const float InMip) const
	{
		const int32 LastMip = Mips.Num() - 1;
		// Written so that a NaN mip samples mip 0.
		const float Mip = (InMip > 0.0f) ? FMath::Min(InMip, (float)LastMip) : 0.0f;
		const int32 LowerMip = FMath::FloorToInt32(Mip);
		const float Fraction = Mip - (float)LowerMip;
		const float Lower = SampleBilinear(LowerMip, InUV);
		if (Fraction <= 0.0f || LowerMip >= LastMip)
		{
			return Lower;
		}
		return FMath::Lerp(Lower, SampleBilinear(LowerMip + 1, InUV), Fraction);
	}

	float FMeshPaintBrushAlpha::SampleBilinear(const int32 InMip, FVector2f const& InUV) const
	{
		FIntPoint const& Size = MipSizes[InMip];
		TArray<float> const& Texels = Mips[InMip];

		// A texture width past the edge every texel is an edge texel already. The clamp keeps the conversion to int in range.
		const float X = FMath::Clamp(InUV.X, -1.0f, 2.0f) * (float)Size.X - 0.5f;
		const float Y = FMath::Clamp(InUV.Y, -1.0f, 2.0f) * (float)Size.Y - 0.5f;
		const float FloorX = FMath::FloorToFloat(X);
		const float FloorY = FMath::FloorToFloat(Y);
		const float FractionX = X - FloorX;
		const float FractionY = Y - FloorY;
		const int32 X0 = FMath::Clamp((int32)FloorX, 0, Size.X - 1);
		const int32 X1 = FMath::Clamp((int32)FloorX + 1, 0, Size.X - 1);
		const int32 Y0 = FMath::Clamp((int32)FloorY, 0, Size.Y - 1);
		const int32 Y1 = FMath::Clamp((int32)FloorY + 1, 0, Size.Y - 1);

		const float Top = FMath::Lerp(Texels[Y0 * Size.X + X0], Texels[Y0 * Size.X + X1], FractionX);
		const float Bottom = FMath::Lerp(Texels[Y1 * Size.X + X0], Texels[Y1 * Size.X + X1], FractionX);
		return FMath::Lerp(Top, Bottom, FractionY);
	}
}

namespace UE::MeshPaintingCore::Private
{
	TSharedPtr<const FMeshPaintBrushAlpha> FBrushAlphaCache::FindOrAdd(UTexture2D const* InTexture)
	{
		if (InTexture == nullptr)
		{
			return nullptr;
		}

		const TObjectKey<UTexture2D> Key(InTexture);
		const FGuid SourceId = InTexture->GetPartial<FTextureBuildData>().Source.GetId();
		const bool bSRGB = InTexture->SRGB;
		if (FEntry const* Entry = Entries.Find(Key))
		{
			if (Entry->SourceId == SourceId && Entry->bSRGB == bSRGB)
			{
				return Entry->Alpha;
			}
		}

		// Entries of textures that are gone are dropped here, so the cache only grows with the textures that are alive.
		for (TMap<TObjectKey<UTexture2D>, FEntry>::TIterator It = Entries.CreateIterator(); It; ++It)
		{
			if (It->Key.ResolveObjectPtr() == nullptr)
			{
				It.RemoveCurrent();
			}
		}

		TSharedPtr<const FMeshPaintBrushAlpha> Alpha = FMeshPaintBrushAlpha::Create(InTexture);
		if (!Alpha.IsValid())
		{
			Entries.Remove(Key);
			return nullptr;
		}
		Entries.Add(Key, FEntry{ SourceId, bSRGB, Alpha });
		return Alpha;
	}
}
