// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "ProceduralVegetationPreset.generated.h"

USTRUCT()
struct FPVPresetVariationInfo
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Variations")
	FName Name;

	UPROPERTY(VisibleAnywhere, Category = "Variations")
	TArray<TSoftObjectPtr<UObject>> FoliageMeshes;

	UPROPERTY(VisibleAnywhere, Category = "Variations")
	TArray<TSoftObjectPtr<UObject>> Materials;

	UPROPERTY(VisibleAnywhere, Category = "Variations")
	TArray<FString> PlantProfiles;

	void Fill(FName InName,FManagedArrayCollection Collection);
};

UCLASS(BlueprintType)
class PROCEDURALVEGETATION_API UProceduralVegetationPreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UProceduralVegetationPreset();

	virtual void PostLoad() override;
	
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
	
	UPROPERTY()
	TMap<FString, FManagedArrayCollection> Variants;

	UPROPERTY(VisibleAnywhere, Category = "Preset Data")
	TArray<FPVPresetVariationInfo> PresetVariations;

public:
	void LoadFromVariantFiles(const TMap<FString, FString>& InVariantFiles);

	UFUNCTION(CallInEditor, Category="Preset Data", meta = (DevelopmentOnly))
	void UpdateDataAsset();

	void FillVariationInfo();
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