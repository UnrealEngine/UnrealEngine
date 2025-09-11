// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Facades/PVPointFacade.h"
#include "Materials/MaterialInterface.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "PVMaterialSettings.generated.h"

UENUM()
enum class EGenerationOffsetMethod : uint8
{
	Clamped,
	Refit,
};

UENUM()
enum class EMaterialDistributionMethod : uint8
{
	Repeat,
	Fit,
};

UENUM()
enum class EYTextureMode : uint8
{
	Default,
	Fit0_1,
	//Fit0_1_Adjusted,
};

UENUM()
enum class EUVMaterialMode : uint8
{
	Generation,
	Age,
	Radius,
};

USTRUCT()
struct FTrunkGenerationMaterialSetup
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Materials")
	TObjectPtr<UMaterialInterface> Material;

	UPROPERTY(EditAnywhere, Category="Materials" , meta=(DisplayName = "Y Texture Mode"))
	EYTextureMode YTextureMode = EYTextureMode::Default;

	UPROPERTY(EditAnywhere, Category="Materials", meta=(DisplayName = "Y Scale", EditCondition = "YTextureMode == EYTextureMode::Default"))
	float YScale = 1.0f;

	UPROPERTY(EditAnywhere, Category="Materials", meta=(DisplayName = "Y Offset", EditCondition = "YTextureMode == EYTextureMode::Default"))
	float YOffset = 0.0f;

	UPROPERTY(EditAnywhere, Category="Materials", meta=(DisplayName = "Y Offset Random", EditCondition = "YTextureMode == EYTextureMode::Default"))
	float YOffsetRandom = 0.0f;

	UPROPERTY(EditAnywhere, Category="Materials")
	float XOffset = 0.0f;

	UPROPERTY(EditAnywhere, Category="Materials" , meta=(DisplayName = "X Offset Random"))
	float XOffsetRandom = 0.0f;

	UPROPERTY(EditAnywhere, Category="Materials", meta=(DisplayName = "X Range"))
	FFloatRange URange = FFloatRange(0,1);
	
};

struct FBranchUVData;
struct FPointUVData;

USTRUCT()
struct FPVMaterialSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Materials")
	int32 GenerationOffset = 0;

	UPROPERTY(EditAnywhere, Category="Materials")
	EGenerationOffsetMethod OffsetMethod = EGenerationOffsetMethod::Clamped;

	UPROPERTY(EditAnywhere, Category="Materials")
	EMaterialDistributionMethod DistributionMethod = EMaterialDistributionMethod::Repeat;

	UPROPERTY(EditAnywhere, Category="Materials" , DisplayName="Generation Materials")
	TArray<FTrunkGenerationMaterialSetup> MaterialSetups;

	UPROPERTY(EditAnywhere, Category="Materials")
	EUVMaterialMode MaterialMode = EUVMaterialMode::Generation;

	/*
	 Function takes the Collection as input and sets the branchUVMaterial for Branch,
	 calculates the V value of the UV according to the settings and write into Point Group
	 calculates the U offset and write to the Point Group in collection
	 */
	void ApplyMaterialSettings(FManagedArrayCollection& Collection) const;

	void SetMaterial(FString TrunkMaterial, FVector2f UMinMax, int32 Index);

private:

	void SetBranchUVMaterial(FManagedArrayCollection& Collection, TArray<int32>& UsedMaterials, TArray<FBranchUVData>& BranchUVData) const;

	float GetMaterialValue(float Value, float MinValue, float MaxValue, float MinGeneration, float MaxGeneration) const;

	void SetUVOffsetAndScale(FManagedArrayCollection& Collection, TArray<FBranchUVData>& BranchUVData) const;
	
	void SetBaseUVs(FManagedArrayCollection& Collection, TArray<FPointUVData>& PointUVData) const;

	TArray<float> MakeSegmentArray(const PV::Facades::FPointFacade& PointFacade,const TArray<int32>& Points, const float MaxPointScale, const int Mode) const;

	void FitUVs01(FManagedArrayCollection& Collection, TArray<FPointUVData>& PointUVData, const TArray<int32>& UsedMaterials, TArray<FBranchUVData>& BranchUVData) const;

	void SetOutputUVs(FManagedArrayCollection& Collection, TArray<FPointUVData>& PointUVData, TArray<FBranchUVData>& BranchUVData) const;
};
