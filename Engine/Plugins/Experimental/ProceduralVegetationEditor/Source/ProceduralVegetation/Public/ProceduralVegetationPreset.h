// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "ProceduralVegetationPreset.generated.h"

UCLASS(BlueprintType)
class PROCEDURALVEGETATION_API UProceduralVegetationPreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UProceduralVegetationPreset();
	
	UPROPERTY(EditAnywhere, Category="Preset Data", meta = (DevelopmentOnly))
	FDirectoryPath JsonDirectoryPath;
	
	UPROPERTY(EditAnywhere, Category = "Preset Data", Meta = (ContentDir, DevelopmentOnly))
	bool bOverrideFolderPaths = false;
	
	UPROPERTY(EditAnywhere, Category = "Preset Data", Meta = (ContentDir, DevelopmentOnly , EditCondition = "bOverrideFolderPaths"))
	FDirectoryPath FoliageFolder;
	
	UPROPERTY(EditAnywhere, Category = "Preset Data", Meta = (ContentDir, DevelopmentOnly , EditCondition = "bOverrideFolderPaths"))
	FDirectoryPath MaterialsFolder;
	
	UPROPERTY(EditAnywhere, Category = "Preset Data", meta = (DevelopmentOnly))
	FString TrunkMaterialName;
	
	UPROPERTY(EditAnywhere, Category = "Preset Data", meta = (DevelopmentOnly))
	bool bCreateProfileDataAsset = false;
	
	UPROPERTY(EditAnywhere, Category = "Preset Data", meta = (DevelopmentOnly, EditCondition = "bCreateProfileDataAsset"))
	FString PlantProfileName;
	
	UPROPERTY(EditAnywhere, Category="Preset Data")
	TMap<FString, FManagedArrayCollection> Variants;

public:
	void LoadFromVariantFiles(const TMap<FString, FString>& InVariantFiles);

	UFUNCTION(CallInEditor, Category="Preset Data", meta = (DevelopmentOnly))
	void UpdateDataAsset();
	
private:
	void CreateProfileDataAsset();
	
	void UpdateFoliageAndMaterialPath();
};

USTRUCT(BlueprintType)
struct PROCEDURALVEGETATION_API FPlantProfile
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, Category="PlantProfile")
	FString ProfileName;
	UPROPERTY(VisibleAnywhere, Category="PlantProfile")
	TArray<float> ProfilePoints;
};

UCLASS(BlueprintType)
class PROCEDURALVEGETATION_API UPlantProfileAsset : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, Category="PlantProfile")
	TArray<FPlantProfile> Profiles;
};