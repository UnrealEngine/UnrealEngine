// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Params/PVImportTexture2DParams.h"

class UMaterialInterface;
class UTexture2D;

namespace PV::Texture2DImport
{
	constexpr float VisualizationScale = 100.f;
	inline const FVector VisualizationOffset = FVector(0, -VisualizationScale / 2, 25.f);

	template<typename Vector3dType = float, typename Vector2dType = float>
	inline UE::Math::TVector<Vector3dType> UVToWorld(const UE::Math::TVector2<Vector2dType>& Vec2D, float Scale = 1.f)
	{
		return UE::Math::TVector<Vector3dType>(0, Vec2D.X * Scale, (1.0 - Vec2D.Y) * Scale);
	}

	template<typename Vector2dType = float, typename Vector3dType = float>
	inline UE::Math::TVector2<Vector2dType> WorldToUV(const UE::Math::TVector<Vector3dType>& Vec3D, float Scale = 1.f)
	{
		if (FMath::IsNearlyZero(Scale))
		{
			return UE::Math::TVector2<Vector2dType>::ZeroVector;
		}
		return UE::Math::TVector2<Vector2dType>(Vec3D.Y / Scale, 1.0 - Vec3D.Z / Scale);
	}

	enum class EImportResult
	{
		Success,
		InvalidSourceTexture,
		InvalidSampleSize,
		InvalidTextureSize,
		FailedToGenerateGrowthData
	};

	EImportResult ImportGrowthDataFromTexture2D(const FPVImportTexture2DParams& InParams, const FPVImportTexture2DDebugParams& InDebugParams, const UMaterialInterface* TextureVisualizationMaterial, FPVImportTexture2DOutput& Output);
};
