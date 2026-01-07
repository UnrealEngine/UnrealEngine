// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

#include "GeometryCollection/ManagedArrayCollection.h"

class UTexture2D;

namespace PV::Texture2DImport
{
	enum class EImportResult
	{
		Success,
		InvalidSourceTexture,
		InvalidSampleSize,
		InvalidTextureSize
	};

	struct FImportOptions
	{
		int32 SampleWidth = 128;
		int32 SampleHeight = 128;
		float MinBoundsArea = 0;
		int32 SmoothingIterations = 1;
		float SimplificationEpsilon = 0.001;
		bool bInvertImage = false;
		float WhiteLevel = 0.01;
		
		enum class EDebugState : uint8
		{
			None,
			Texture,
			SampleImage,
			TraceImage,
			RemoveSmallCurves,
			SmoothCurves,
			SimplifyCurves,
			MAX
		};
		EDebugState DebugState = EDebugState::None;
	};

	EImportResult ImportGrowthDataFromTexture2D(const TObjectPtr<UTexture2D>& InSourceTexture2D, FManagedArrayCollection& OutCollection, const FImportOptions& InOptions);
};
