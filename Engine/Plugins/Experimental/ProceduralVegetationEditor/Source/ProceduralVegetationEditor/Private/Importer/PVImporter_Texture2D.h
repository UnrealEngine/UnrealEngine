// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "PVImportTexture2DParams.h"
#include "GeometryCollection/ManagedArrayCollection.h"

class UTexture2D;

namespace PV::Texture2DImport
{
	enum class EImportResult
	{
		Success,
		InvalidSourceTexture,
		InvalidSampleSize,
		InvalidTextureSize,
		FailedToGenerateGrowthData
	};

	EImportResult ImportGrowthDataFromTexture2D(const FPVImportTexture2DParams& InParams, FManagedArrayCollection& OutCollection);
};
