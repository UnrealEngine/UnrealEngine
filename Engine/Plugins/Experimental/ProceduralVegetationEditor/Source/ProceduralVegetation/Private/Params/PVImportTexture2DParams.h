// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/EngineTypes.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Math/Matrix.h"
#include "Data/PCGTextureData.h"
#include "PVImportTexture2DParams.generated.h"

class UTexture2D;

namespace PVTexture2DImporterVisualization
{
	constexpr float Scale = 100.f;
	inline const FVector3f Offset = FVector3f(0, -Scale / 2.f, 25.f);

	inline FMatrix44f GetUVToWorldMatrix()
	{
		// Maps FVector3f(u, v, 0) → FVector3f(0, u*Scale+Offset.Y, (1-v)*Scale+Offset.Z)
		return FMatrix44f(
			FPlane4f(0.f, Scale,     0.f,              0.f),
			FPlane4f(0.f, 0.f,      -Scale,            0.f),
			FPlane4f(0.f, 0.f,       0.f,              0.f),
			FPlane4f(0.f, Offset.Y,  Scale + Offset.Z, 1.f)
		);
	}

	inline FMatrix44f GetWorldToUVMatrix()
	{
		// GetUVToWorldMatrix() maps to the YZ plane (X is always 0), making it singular and non-invertible.
		// Derive the inverse analytically: u = (Y - Offset.Y) / Scale, v = 1 - (Z - Offset.Z) / Scale
		const float InvScale = 1.f / Scale;
		return FMatrix44f(
			FPlane4f(0.f,                   0.f,                       0.f, 0.f),
			FPlane4f(InvScale,              0.f,                       0.f, 0.f),
			FPlane4f(0.f,                  -InvScale,                  0.f, 0.f),
			FPlane4f(-Offset.Y * InvScale,  1.f + Offset.Z * InvScale, 0.f, 1.f)
		);
	}
};

UENUM(BlueprintType)
enum class EPVImportTexture2DDebugState : uint8
{
	None,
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

	UPROPERTY(EditAnywhere, Category = "Plant Settings")
	float Scale = 100.f;
};

USTRUCT(BlueprintType)
struct FPVImportTexture2DParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Texture")
	TObjectPtr<UTexture2D> Texture2DAsset = nullptr;

	UPROPERTY(EditAnywhere, Category = "Texture", 
		meta = (EditCondition = "Texture2DAsset != nullptr", EditConditionHides))
	bool bInvertImage = false;

	UPROPERTY(EditAnywhere, Category = "Texture", 
		meta = (ClampMin = 0, ClampMax = 1, UIMin = 0, UIMax = 1, EditCondition = "Texture2DAsset != nullptr", EditConditionHides))
	float WhiteLevel = 0.01f;

	UPROPERTY(EditAnywhere, Category = "Texture",
		meta = (ClampMin = 0, UIMin = 0, EditCondition = "Texture2DAsset != nullptr", EditConditionHides))
	EPCGTextureColorChannel ColorChannel = EPCGTextureColorChannel::Red;

	UPROPERTY(EditAnywhere, Category = "Image Trace", 
		meta = (ClampMin = 0, UIMin = 0, EditCondition = "Texture2DAsset != nullptr", EditConditionHides))
	int32 SampleResolution = 1024;

    // Any plants with a bounds area lower than this value will be ignored.
    // Value is normalized meaning a value of 0.1 will filter out any plants whose bounds cover less than 10% of the image.
	UPROPERTY(EditAnywhere, Category = "Image Trace", 
		meta = (ClampMin = 0, UIMin = 0, UIMax = 0.2, EditCondition = "Texture2DAsset != nullptr", EditConditionHides))
	float MinBoundsArea = 0.05f;

	UPROPERTY(EditAnywhere, Category = "Image Trace", 
		meta = (ClampMin = 0, ClampMax = 100, UIMin = 0, UIMax = 10, EditCondition = "Texture2DAsset != nullptr", EditConditionHides))
	int32 SmoothingIterations = 2;

	UPROPERTY(EditAnywhere, Category = "Image Trace", 
		meta = (ClampMin = 0, ClampMax = 100, UIMin = 0, UIMax = 10.0, EditCondition = "Texture2DAsset != nullptr", EditConditionHides))
	float SimplificationAmount = 1.0;

	UPROPERTY(EditAnywhere, Category = "Tip detection", 
		meta = (ClampMin = 0.001, ClampMax = 180, UIMin = 0.01, UIMax = 180, EditCondition = "Texture2DAsset != nullptr", EditConditionHides))
	float TipAngleThresholdInDegrees = 100.0;

	UPROPERTY(EditAnywhere, Category = "Tip detection", 
		meta = (ClampMin = 0, ClampMax = 0.01, UIMin = 0, UIMax = 0.01, EditCondition = "Texture2DAsset != nullptr", EditConditionHides))
	float MaxTipAngleSearchDist = 0.005f;

	UPROPERTY(EditAnywhere, Category = "Plant Geneneration", 
		meta = (EditCondition = "Texture2DAsset != nullptr", EditConditionHides))
	TArray<FPVImportTexture2DPlantSettings> PlantSettings;
};

USTRUCT(BlueprintType)
struct FPVImportTexture2DDebugParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "DebugSettings")
	EPVImportTexture2DDebugState DebugState = EPVImportTexture2DDebugState::None;
};

struct FPVImportTexture2DOutput
{
	TOptional<FManagedArrayCollection> DebugCollection;
	TArray<FManagedArrayCollection> PlantCollections;
};