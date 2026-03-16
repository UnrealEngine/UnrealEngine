// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Params/PVImportTexture2DParams.h"

class UMaterialInterface;
class UTexture2D;

namespace PV::Texture2DImport
{
	enum class EImportResult
	{
		Success,
		InvalidScale,
		InvalidSourceTexture,
		InvalidSampleSize,
		InvalidTextureSize,
		FailedToGenerateGrowthData
	};

	EImportResult ImportGrowthDataFromTexture2D(const FPVImportTexture2DParams& InParams, const FPVImportTexture2DDebugParams& InDebugParams, const UMaterialInterface* TextureVisualizationMaterial, FPVImportTexture2DOutput& Output);
};
