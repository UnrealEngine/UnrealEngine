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
	ExtractContourLines,
	MAX UMETA(Hidden)
};

USTRUCT(BlueprintType)
struct FPVImportTexture2DParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Asset", meta=(ClampMin=0, UIMin=0))
	int32 SampleWidth = 128;
	
	UPROPERTY(EditAnywhere, Category = "Asset", meta=(ClampMin=0, UIMin=0))
    int32 SampleHeight = 128;

	UPROPERTY(EditAnywhere, Category = "Asset")
	TObjectPtr<UTexture2D> Texture2DAsset = nullptr;

	UPROPERTY(EditAnywhere, Category = "Asset")
	EPVImportTexture2DDebugState DebugState = EPVImportTexture2DDebugState::None;
};
