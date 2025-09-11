// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProceduralVegetationPreset.h"
#include "ProceduralVegetationModule.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Facades/PVBranchFacade.h"
#include "Helpers/PVJSONHelper.h"

UProceduralVegetationPreset::UProceduralVegetationPreset()
{
	FString AssetPath = FPackageName::GetLongPackagePath(GetPackage()->GetName());
	FoliageFolder.Path = FPaths::Combine(AssetPath, TEXT("Instances"));
	MaterialsFolder.Path = FPaths::Combine(AssetPath, TEXT("Materials"));
}

void UProceduralVegetationPreset::LoadFromVariantFiles(const TMap<FString, FString>& InVariantFiles)
{
	for (const auto& [VariantName, VariantFile] : InVariantFiles)
	{
		FManagedArrayCollection Collection;
		if (FString OutError; PV::LoadMegaPlantsJsonToCollection(Collection, VariantFile, OutError))
		{
			Variants.Add(VariantName, Collection);
		}
	}
}

void UProceduralVegetationPreset::UpdateDataAsset()
{
	if (JsonDirectoryPath.Path.IsEmpty())
	{
		UE_LOG(LogProceduralVegetation, Warning, TEXT("Please specify a JSON path"));
		return;
	}
	
	IFileManager& FileManager = IFileManager::Get();
	
	TArray<FString> FileNames;
	FileManager.FindFiles(FileNames, *JsonDirectoryPath.Path, TEXT("*.json"));

	Variants.Empty();
	
	TArray<TSharedPtr<FJsonObject>> MetaFiles;
	for (const auto& FileName : FileNames)
	{
		FString FullPath = JsonDirectoryPath.Path / FileName;
		FManagedArrayCollection Collection;
		FString OutError;
		if ( PV::LoadMegaPlantsJsonToCollection(Collection, FullPath, OutError))
		{
			Variants.Add(FPaths::GetBaseFilename(FullPath), Collection);
		}
		else if (TSharedPtr<FJsonObject> MetaJson = PV::LoadMetaFileIntoJsonObject(FullPath, OutError))
		{
			MetaFiles.Add(MetaJson);
		}
		if (!OutError.IsEmpty())
		{
			UE_LOG(LogProceduralVegetation, Warning, TEXT("%s"), *OutError);
		}
	}
	
	int VariantIndex = 0;
	for (auto& Pair : Variants)
	{
		if (MetaFiles.IsValidIndex(VariantIndex))
		{
			PV::LoadMetaJsonToCollection(Pair.Value, MetaFiles[VariantIndex]);
		}
		else if (MetaFiles.Num() > 0 && VariantIndex > MetaFiles.Num() - 1)
		{
			PV::LoadMetaJsonToCollection(Pair.Value, MetaFiles[0]);
		}
		
		VariantIndex++;
	}
	
	if (bCreateProfileDataAsset)
	{
		CreateProfileDataAsset();
	}
	
	UpdateFoliageAndMaterialPath();
	GetPackage()->SetDirtyFlag(true);
}

void UProceduralVegetationPreset::CreateProfileDataAsset()
{
	FString ProfilePackageName(PlantProfileName);
	FString PackagePath = FPaths::Combine(FPackageName::GetLongPackagePath(GetPackage()->GetName()), ProfilePackageName);
	UPackage* PlantProfilePackage = CreatePackage(*PackagePath);
	
	UPlantProfileAsset* NewPlantProfileAsset = NewObject<UPlantProfileAsset>(PlantProfilePackage, *ProfilePackageName, RF_Public | RF_Standalone);

	for (auto& Pair : Variants)
	{
		PV::Facades::FPlantProfileFacade Facade = PV::Facades::FPlantProfileFacade(Pair.Value);
		for (int32 Index = 0; Index < Facade.NumProfileEntries(); Index++)
		{
			FPlantProfile Profile;
			Profile.ProfileName = FString::Format(TEXT("Profile_{0}"), {Index});
			auto Points = Facade.GetProfilePoints(Index);
			Profile.ProfilePoints = Points;
			NewPlantProfileAsset->Profiles.Add(Profile);
		}
	}
	
	IAssetRegistry::Get()->AssetCreated(NewPlantProfileAsset);
	PlantProfilePackage->SetDirtyFlag(true);
}

void UProceduralVegetationPreset::UpdateFoliageAndMaterialPath()
{
	for (auto& Pair : Variants)
	{
		PV::Facades::FFoliageFacade FoliageFacade(Pair.Value);
		PV::Facades::FBranchFacade BranchFacade(Pair.Value);
			
		for (int32 FoliageIndex = 0; FoliageIndex < FoliageFacade.NumFoliageNames(); FoliageIndex++)
		{
			FString ShortName = FoliageFacade.GetFoliageName(FoliageIndex);
			//FString ObjectName = FString::Format(TEXT("{0}.{1}"),{ ShortName, ShortName});
			FString FullObjectName = FPaths::Combine(*FoliageFolder.Path, *ShortName);
			FoliageFacade.SetFoliageName(FoliageIndex, FullObjectName);

			if (!TrunkMaterialName.IsEmpty())
			{
				FString FullMaterialName = FPaths::Combine(*MaterialsFolder.Path, TrunkMaterialName + '.' + TrunkMaterialName);
				BranchFacade.SetTrunkMaterialPath( FullMaterialName );
			}
			else
			{
				UE_LOG(LogProceduralVegetation, Warning, TEXT("Material name is empty"));
			}
		}
	}
}
