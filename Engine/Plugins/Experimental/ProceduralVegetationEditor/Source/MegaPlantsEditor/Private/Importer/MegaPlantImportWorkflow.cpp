// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantImportWorkflow.h"
#include "FabDownloader.h"
#include "MegaPlantImporter.h"
#include "MegaPlantRecipeDataAsset.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Facades/MegaPlantBranchFacade.h"
#include "Facades/MegaPlantFoliageFacade.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "MegaPlant.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Utilities/AssetUtils.h"
#include "Utilities/FabAssetsCache.h"

FMegaPlantImportWorkflow::FMegaPlantImportWorkflow(const FString& InAssetId, const FString& InAssetName, const FString& InDownloadUrl)
	: IFabWorkflow(InAssetId, InAssetName, InDownloadUrl)
{}

void FMegaPlantImportWorkflow::Execute()
{
	DownloadContent();
}

void FMegaPlantImportWorkflow::DownloadContent()
{
	const FString DownloadLocation = FFabAssetsCache::GetCacheLocation() / AssetId;

	DownloadRequest = MakeShared<FFabDownloadRequest>(AssetId, DownloadUrl, DownloadLocation, EFabDownloadType::HTTP);
	DownloadRequest->OnDownloadProgress().AddRaw(this, &FMegaPlantImportWorkflow::OnContentDownloadProgress);
	DownloadRequest->OnDownloadComplete().AddRaw(this, &FMegaPlantImportWorkflow::OnContentDownloadComplete);
	DownloadRequest->ExecuteRequest();

	CreateDownloadNotification();
}

void FMegaPlantImportWorkflow::ImportContent(const TArray<FString>& SourceFiles)
{
	CreateImportNotification();

	FString AssetImportFolder = AssetName.IsEmpty() ? AssetId : AssetName;
	FAssetUtils::SanitizeFolderName(AssetImportFolder);
	ImportLocation = "/Game/Fab/MegaPlants" / AssetImportFolder;

	const FString RecipeFilePath = SourceFiles[0];
	const FString RecipeDownloadFolder = FPaths::GetPath(RecipeFilePath);
	TSharedPtr<FJsonObject> RecipeData = nullptr;

	bool bSuccess = false;

	FString RecipeFile;
	bSuccess = FFileHelper::LoadFileToString(RecipeFile, *RecipeFilePath);
	if (!bSuccess)
	{
		ExpireImportNotification(false);
		CancelWorkflow();
	}

	RecipeData = MakeShareable(new FJsonObject);
	bSuccess = FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(RecipeFile), RecipeData);
	if (!bSuccess)
	{
		ExpireImportNotification(false);
		CancelWorkflow();
	}

	const TSharedPtr<FJsonObject>& RecipeResources = RecipeData->GetObjectField(TEXT("resources"));

	const TArray<TSharedPtr<FJsonValue>>& RecipeVariations = RecipeResources->GetArrayField(TEXT("variations"));
	const TArray<TSharedPtr<FJsonValue>>& PreBakedMeshes = RecipeResources->GetArrayField(TEXT("prebaked_meshes"));

	TArray<FString> PreBakedMeshesPaths;
	for (const TSharedPtr<FJsonValue>& PreBakedMeshData : PreBakedMeshes)
	{
		const TSharedPtr<FJsonObject>& PreBakedMesh = PreBakedMeshData->AsObject();
		const FString MeshUri = RecipeDownloadFolder / PreBakedMesh->GetStringField(TEXT("uri"));
		PreBakedMeshesPaths.Add(MeshUri);
	}

	const FString RecipeName = AssetImportFolder + "_Recipe";
	const FString RecipePackageName = ImportLocation / RecipeName;

	UPackage* RecipePackage = CreatePackage(*RecipePackageName);
	UMegaPlantRecipeDataAsset* RecipeAsset = NewObject<UMegaPlantRecipeDataAsset>(RecipePackage, *RecipeName, RF_Public | RF_Standalone);

	TMap<FString, FString> VariantFiles;
	for (const auto& Variation : RecipeVariations)
	{
		const TSharedPtr<FJsonObject>& VariationObject = Variation->AsObject();
		const FString& VariationUri = VariationObject->GetStringField(TEXT("uri"));
		const FString& VariationName = VariationObject->GetStringField(TEXT("name"));
		const FString VariationPath = RecipeDownloadFolder / VariationUri;
		VariantFiles.Add(VariationName, VariationPath);
	}
	RecipeAsset->LoadFromVariantFiles(VariantFiles);

	IAssetRegistry::Get()->AssetCreated(RecipeAsset);
	RecipePackage->SetDirtyFlag(true);

	const FString MegaPlantName = AssetImportFolder + "_Graph";
	const FString MegaPlantPackageName = ImportLocation / MegaPlantName;
	UPackage* MegaPlantPackage = CreatePackage(*MegaPlantPackageName);
	UMegaPlant* MegaPlant = NewObject<UMegaPlant>(MegaPlantPackage, *MegaPlantName, RF_Public | RF_Standalone);

	IAssetRegistry::Get()->AssetCreated(MegaPlant);

	const TArray<TSharedPtr<FJsonValue>>& RecipeTrunkMaterials = RecipeResources->GetArrayField(TEXT("trunkMaterials"));
	// TODO: Add option to have materials per generation
	const FString& TrunkMaterialName = RecipeTrunkMaterials[0]->AsObject()->GetStringField(TEXT("name"));

	const TArray<TSharedPtr<FJsonValue>>& RecipeFoliage = RecipeResources->GetArrayField(TEXT("foliage"));
	for (const TSharedPtr<FJsonValue>& Foliage : RecipeFoliage)
	{
		const TSharedPtr<FJsonObject>& FoliageObject = Foliage->AsObject();
		const FString& FoliageUri = FoliageObject->GetStringField(TEXT("uri"));
		const FString FoliagePath = RecipeDownloadFolder / FoliageUri;

		const FString FoliageImportLocation = ImportLocation / "Foliage";
		for (auto& [VariantName, VariantCollection] : RecipeAsset->Variants)
		{
			MegaPlants::Facades::FFoliageFacade FoliageFacade(VariantCollection);
			FoliageFacade.SetFoliagePath(FoliageImportLocation);

			MegaPlants::Facades::FBranchFacade BranchFacade(VariantCollection);
			BranchFacade.SetTrunkMaterialPath(FoliageImportLocation / TrunkMaterialName + '.' + TrunkMaterialName);
		}

		FMegaPlantImporter::ImportFoliage(
			FoliagePath,
			FoliageImportLocation,
			[this, MegaPlant, RecipeAsset, PreBakedMeshesPaths](const TArray<UObject*>& InImportedObjects)
				{
					AsyncTask(
						ENamedThreads::GameThread,
						[this, MegaPlant, RecipeAsset]()
							{
#if WITH_EDITOR
								MegaPlant->CreateGraphFromRecipe(RecipeAsset);
								MegaPlant->MarkPackageDirty();
#endif
								ExpireImportNotification(true);
								CompleteWorkflow();
							}
					);
					for (auto& [VariantName, VariantCollection] : RecipeAsset->Variants)
					{
						MegaPlants::Facades::FFoliageFacade FoliageFacade(VariantCollection);
						for (int32 FoliageIndex = 0; FoliageIndex < FoliageFacade.NumFoliageNames(); FoliageIndex++)
						{
							UObject* const* FoundFoliageMesh = InImportedObjects.FindByPredicate([&](const UObject* ImportedObject)
								{
									return ImportedObject->GetName().Contains(FoliageFacade.GetFoliageName(FoliageIndex));
								});
							if (FoundFoliageMesh)
							{
								FoliageFacade.SetFoliageName(FoliageIndex, (*FoundFoliageMesh)->GetPathName());
							}
						}
					}

					TArray<FString> ScanFiles;
					for (const FString& MeshUri : PreBakedMeshesPaths)
					{
						const FString DestPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()) / ImportLocation.RightChop(6) /
							FPaths::GetCleanFilename(MeshUri);
						IFileManager::Get().Copy(*DestPath, *MeshUri);
						ScanFiles.Add(DestPath);
					}

					IAssetRegistry::Get()->ScanFilesSynchronous(ScanFiles, true);
				}
		);
	}
}

void FMegaPlantImportWorkflow::OnContentDownloadProgress(const FFabDownloadRequest* Request, const FFabDownloadStats& DownloadStats)
{
	SetDownloadNotificationProgress(DownloadStats.PercentComplete);
}

void FMegaPlantImportWorkflow::OnContentDownloadComplete(const FFabDownloadRequest* Request, const FFabDownloadStats& DownloadStats)
{
	if (!DownloadStats.bIsSuccess)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to download FAB Asset %s"), *AssetName);
		ExpireDownloadNotification(false);
		CancelWorkflow();
		return;
	}

	const FString& ZipArchive = DownloadStats.DownloadedFiles[0];
	const FString ExtractLocation = FPaths::GetBaseFilename(ZipArchive, false) + "_extracted";
	if (!FAssetUtils::Unzip(ZipArchive, ExtractLocation))
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to unzip MegaPlant Asset %s"), *AssetId);
		ExpireDownloadNotification(false);
		CancelWorkflow();
		return;
	}

	IPlatformFile& FileManager = FPlatformFileManager::Get().GetPlatformFile();

	TArray<FString> ImportFiles;
	FileManager.FindFiles(ImportFiles, *ExtractLocation, TEXT(".json"));
	ImportFiles = ImportFiles.FilterByPredicate([](const FString& File) { return File.EndsWith("_recipe.json"); });

	ExpireDownloadNotification(true);
	ImportContent(ImportFiles);
}
