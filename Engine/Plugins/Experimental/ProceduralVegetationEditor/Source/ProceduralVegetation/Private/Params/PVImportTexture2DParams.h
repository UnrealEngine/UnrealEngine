// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/EngineTypes.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "PVImportTexture2DParams.generated.h"

class UTexture2D;

UENUM(BlueprintType)
enum class EPVImportTexture2DDebugState : uint8
{
	None,
	SampleImage,
	TriangulateCurves,
	ComputeVertexScale,
	ComputeBranchHierarchies,
	MAX UMETA(Hidden)
};

USTRUCT(BlueprintType)
struct FPVImportTexture2DPlantSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Plant Settings")
	FVector2f RootPosition = FVector2f::ZeroVector;

	UPROPERTY(EditAnywhere, Category = "Plant Settings")
	float Rotation = 0;
};

USTRUCT(BlueprintType)
struct FPVImportTexture2DParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Image Trace", meta=(ClampMin=0, UIMin=0))
	int32 SampleWidth = 512;
	
	UPROPERTY(EditAnywhere, Category = "Image Trace", meta=(ClampMin=0, UIMin=0))
    int32 SampleHeight = 512;
    
    // Any plants with a bounds area lower than this value will be ignored.
    // Value is normalized meaning a value of 0.1 will filter out any plants whose bounds cover less than 10% of the image. 
	UPROPERTY(EditAnywhere, Category = "Image Trace", meta=(ClampMin=0, UIMin=0, UIMax=0.2))
	float MinBoundsArea = 0.05f;
	
	UPROPERTY(EditAnywhere, Category = "Image Trace", meta=(ClampMin=0, ClampMax=100, UIMin=0, UIMax=10))
	int32 SmoothingIterations = 2;
	
	UPROPERTY(EditAnywhere, Category = "Image Trace", meta=(ClampMin=0, ClampMax=100, UIMin=0, UIMax=10.0))
	float SimplificationAmount = 1.0;

	UPROPERTY(EditAnywhere, Category = "Texture")
	TObjectPtr<UTexture2D> Texture2DAsset = nullptr;
	
	UPROPERTY(EditAnywhere, Category = "Texture")
	bool bInvertImage = false;
	
	UPROPERTY(EditAnywhere, Category = "Texture", meta=(ClampMin=0, ClampMax=1, UIMin=0, UIMax=1))
	float WhiteLevel = 0.01;

	UPROPERTY(EditAnywhere, Category = "Plant Geneneration")
	float Scale = 100.f;

	UPROPERTY(EditAnywhere, Category = "Plant Geneneration")
	TArray<FPVImportTexture2DPlantSettings> PlantSettings;

	UPROPERTY(EditAnywhere, Category = "Plant Geneneration|Tip detection", meta = (ClampMin=0.001, ClampMax=180, UIMin=0.01, UIMax=180))
	float TipAngleThresholdInDegrees = 100.0;

	UPROPERTY(EditAnywhere, Category = "Plant Geneneration|Tip detection", meta = (ClampMin=0, ClampMax=0.01, UIMin=0, UIMax=0.01))
	float MaxTipAngleSearchDist = 0.005;
};

USTRUCT(BlueprintType)
struct FPVImportTexture2DDebugParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "DebugSettings")
	bool bUseSplitPoints = false;

	UPROPERTY(EditAnywhere, Category = "DebugSettings")
	EPVImportTexture2DDebugState DebugState = EPVImportTexture2DDebugState::None;
};

struct FPVImportTexture2DOutput
{
	TOptional<FManagedArrayCollection> DebugCollection;
	FManagedArrayCollection VisualizationCollection;

	FManagedArrayCollection CombinedPlantCollection;
	TArray<FManagedArrayCollection> PlantCollections;
};