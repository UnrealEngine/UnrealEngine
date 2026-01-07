// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/EngineTypes.h"

#include "PVImportTexture2DParams.generated.h"

class UTexture2D;

UENUM(BlueprintType)
enum class EPVImportTexture2DDebugState : uint8
{
	None,
	Texture,
	SampleImage,
	TraceImage,
	RemoveSmallCurves,
	SmoothCurves,
	SimplifyCurves,
	MAX UMETA(Hidden)
};

USTRUCT(BlueprintType)
struct FPVImportTexture2DParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Image Trace", meta=(ClampMin=0, UIMin=0))
	int32 SampleWidth = 128;
	
	UPROPERTY(EditAnywhere, Category = "Image Trace", meta=(ClampMin=0, UIMin=0))
    int32 SampleHeight = 128;
    
    // Any branches with a bounds area lower than this value will be ignored.
    // Value is normalized meaning a value of 0.1 will filter out any branch whose bounds cover less than 10% of the image. 
	UPROPERTY(EditAnywhere, Category = "Image Trace", meta=(ClampMin=0, UIMin=0))
	float MinBoundsArea = 0.05f;
	
	UPROPERTY(EditAnywhere, Category = "Image Trace", meta=(ClampMin=0, UIMin=0, UIMax=10, ClampMax=100))
	int32 SmoothingIterations = 1;
	
	UPROPERTY(EditAnywhere, Category = "Image Trace", meta=(ClampMin=0, UIMin=0, UIMax=0.01, ClampMax=1))
	float SimplificationEpsilon = 0.001;

	UPROPERTY(EditAnywhere, Category = "Texture")
	TObjectPtr<UTexture2D> Texture2DAsset = nullptr;
	
	UPROPERTY(EditAnywhere, Category = "Texture")
	bool bInvertImage = false;
	
	UPROPERTY(EditAnywhere, Category = "Texture", meta=(ClampMin=0, UIMin=0, UIMax=1, ClampMax=1))
	float WhiteLevel = 0.01;

	UPROPERTY(EditAnywhere, Category = "Inspect")
	EPVImportTexture2DDebugState DebugState = EPVImportTexture2DDebugState::None;
};
