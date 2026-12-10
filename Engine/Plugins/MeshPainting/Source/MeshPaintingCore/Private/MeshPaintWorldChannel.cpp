// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintWorldChannel.h"

#include "Math/UnrealMathUtility.h"

namespace UE::MeshPaintingCore
{
	FVector2D FMeshPaintWorldChannelMapping::WorldToUV(FVector const& InWorldPosition) const
	{
		return FVector2D(InWorldPosition.X / UVToWorldScale.X, InWorldPosition.Y / UVToWorldScale.Y) + WorldToUVBias;
	}

	FVector2D FMeshPaintWorldChannelMapping::TexelCentreToWorldXY(FIntPoint const& InTexel, FIntPoint const& InTextureSize) const
	{
		const FVector2D UV((InTexel.X + 0.5) / InTextureSize.X, (InTexel.Y + 0.5) / InTextureSize.Y);
		return (UV - WorldToUVBias) * UVToWorldScale;
	}

	FIntRect FMeshPaintWorldChannelMapping::GetClampTexelRect(FIntPoint const& InTextureSize) const
	{
		// Texel T has its centre at (T + 0.5) / Size, so it is inside when Min * Size - 0.5 <= T < Max * Size - 0.5.
		const auto ToFirstTexel = [](const double InUV, const int32 InSize)
		{
			return FMath::Clamp(FMath::CeilToInt32(InUV * InSize - 0.5), 0, InSize);
		};
		const FIntPoint Min(ToFirstTexel(ClampUVMin.X, InTextureSize.X), ToFirstTexel(ClampUVMin.Y, InTextureSize.Y));
		const FIntPoint Max(ToFirstTexel(ClampUVMax.X, InTextureSize.X), ToFirstTexel(ClampUVMax.Y, InTextureSize.Y));
		return FIntRect(Min, FIntPoint(FMath::Max(Min.X, Max.X), FMath::Max(Min.Y, Max.Y)));
	}

	FIntRect FMeshPaintWorldChannelMapping::GetDabTexelRect(FVector const& InCentre, const double InRadius, FIntPoint const& InTextureSize) const
	{
		const FIntRect ClampTexels = GetClampTexelRect(InTextureSize);
		const FVector2D CentreTexel = WorldToUV(InCentre) * FVector2D(InTextureSize);
		const FVector2D RadiusTexels = FVector2D(InRadius / FMath::Abs(UVToWorldScale.X), InRadius / FMath::Abs(UVToWorldScale.Y)) * FVector2D(InTextureSize);

		// Texels whose centre is within the ellipse bounds.
		FIntRect Rect(
			FMath::CeilToInt32(CentreTexel.X - RadiusTexels.X - 0.5),
			FMath::CeilToInt32(CentreTexel.Y - RadiusTexels.Y - 0.5),
			FMath::FloorToInt32(CentreTexel.X + RadiusTexels.X - 0.5) + 1,
			FMath::FloorToInt32(CentreTexel.Y + RadiusTexels.Y - 0.5) + 1);

		const FIntPoint UnderCentre(FMath::FloorToInt32(CentreTexel.X), FMath::FloorToInt32(CentreTexel.Y));
		if (ClampTexels.Contains(UnderCentre))
		{
			Rect.Union(FIntRect(UnderCentre, UnderCentre + FIntPoint(1, 1)));
		}

		Rect.Clip(ClampTexels);
		if (Rect.Width() <= 0 || Rect.Height() <= 0)
		{
			return FIntRect();
		}
		return Rect;
	}

	FBox2D FMeshPaintWorldChannelMapping::GetClampWorldRect() const
	{
		const FVector2D A = (ClampUVMin - WorldToUVBias) * UVToWorldScale;
		const FVector2D B = (ClampUVMax - WorldToUVBias) * UVToWorldScale;
		return FBox2D(FVector2D(FMath::Min(A.X, B.X), FMath::Min(A.Y, B.Y)), FVector2D(FMath::Max(A.X, B.X), FMath::Max(A.Y, B.Y)));
	}

	FLinearColor FMeshPaintWorldChannelMapping::GetWriteMask() const
	{
		return FLinearColor(bWriteRed ? 1.0f : 0.0f, bWriteGreen ? 1.0f : 0.0f, bWriteBlue ? 1.0f : 0.0f, bWriteAlpha ? 1.0f : 0.0f);
	}
}
