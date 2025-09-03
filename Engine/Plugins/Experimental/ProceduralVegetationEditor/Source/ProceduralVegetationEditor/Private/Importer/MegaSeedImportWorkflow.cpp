// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaSeedImportWorkflow.h"
#include "FabDownloader.h"
#include "MegaSeedImporter.h"
#include "MegaSeedDataAsset.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVFoliageFacade.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "ProceduralVegetation.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Utilities/AssetUtils.h"
#include "Utilities/FabAssetsCache.h"

FMegaSeedImportWorkflow::FMegaSeedImportWorkflow(const FString& InAssetId, const FString& InAssetName, const FString& InDownloadUrl)
	: IFabWorkflow(InAssetId, InAssetName, InDownloadUrl)
{}

void FMegaSeedImportWorkflow::Execute()
{
	DownloadContent();
}

void FMegaSeedImportWorkflow::DownloadContent()
{
	const FString DownloadLocation = FFabAssetsCache::GetCacheLocation() / AssetId;

	DownloadRequest = MakeShared<FFabDownloadRequest>(AssetId, DownloadUrl, DownloadLocation, EFabDownloadType::HTTP);
	DownloadRequest->OnDownloadProgress().AddRaw(this, &FMegaSeedImportWorkflow::OnContentDownloadProgress);
	DownloadRequest->OnDownloadComplete().AddRaw(this, &FMegaSeedImportWorkflow::OnContentDownloadComplete);
	DownloadRequest->ExecuteRequest();

	CreateDownloadNotification();
}

void FMegaSeedImportWorkflow::ImportContent(const TArray<FString>& SourceFiles)
{
	CreateImportNotification();

	FString AssetImportFolder = AssetName.IsEmpty() ? AssetId : AssetName;
	FAssetUtils::SanitizeFolderName(AssetImportFolder);
	ImportLocation = "/Game/Fab/MegaSeed" / AssetImportFolder;

	const FString MegaSeedFilePath = SourceFiles[0];
	const FString MegaSeedDownloadFolder = FPaths::GetPath(MegaSeedFilePath);
	TSharedPtr<FJsonObject> MegaSeedData = nullptr;

	bool bSuccess = false;

	FString MegaSeedFile;
	bSuccess = FFileHelper::LoadFileToString(MegaSeedFile, *MegaSeedFilePath);
	if (!bSuccess)
	{
		ExpireImportNotification(false);
		CancelWorkflow();
	}

	MegaSeedData = MakeShareable(new FJsonObject);
	bSuccess = FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(MegaSeedFile), MegaSeedData);
	if (!bSuccess)
	{
		ExpireImportNotification(false);
		CancelWorkflow();
	}

	const TSharedPtr<FJsonObject>& MegaSeedResources = MegaSeedData->GetObjectField(TEXT("resources"));

	const TArray<TSharedPtr<FJsonValue>>& MegaSeedVariations = MegaSeedResources->GetArrayField(TEXT("variations"));
	const TArray<TSharedPtr<FJsonValue>>& PreBakedMeshes = MegaSeedResources->GetArrayField(TEXT("prebaked_meshes"));

	TArray<FString> PreBakedMeshesPaths;
	for (const TSharedPtr<FJsonValue>& PreBakedMeshData : PreBakedMeshes)
	{
		const TSharedPtr<FJsonObject>& PreBakedMesh = PreBakedMeshData->AsObject();
		const FString MeshUri = MegaSeedDownloadFolder / PreBakedMesh->GetStringField(TEXT("uri"));
		PreBakedMeshesPaths.Add(MeshUri);
	}

	const FString MegaSeedName = AssetImportFolder + "_MegaSeed";
	const FString MegaSeedPackageName = ImportLocation / MegaSeedName;

	UPackage* MegaSeedPackage = CreatePackage(*MegaSeedPackageName);
	UMegaSeedDataAsset* MegaSeedAsset = NewObject<UMegaSeedDataAsset>(MegaSeedPackage, *MegaSeedName, RF_Public | RF_Standalone);

	TMap<FString, FString> VariantFiles;
	for (const auto& Variation : MegaSeedVariations)
	{
		const TSharedPtr<FJsonObject>& VariationObject = Variation->AsObject();
		const FString& VariationUri = VariationObject->GetStringField(TEXT("uri"));
		const FString& VariationName = VariationObject->GetStringField(TEXT("name"));
		const FString VariationPath = MegaSeedDownloadFolder / VariationUri;
		VariantFiles.Add(VariationName, VariationPath);
	}
	MegaSeedAsset->LoadFromVariantFiles(VariantFiles);

	IAssetRegistry::Get()->AssetCreated(MegaSeedAsset);
	MegaSeedPackage->SetDirtyFlag(true);

	const FString ProceduralVegetationName = AssetImportFolder + "_Graph";
	const FString ProceduralVegetationPackageName = ImportLocation / ProceduralVegetationName;
	UPackage* ProceduralVegetationPackage = CreatePackage(*ProceduralVegetationPackageName);
	UProceduralVegetation* ProceduralVegetation = NewObject<UProceduralVegetation>(ProceduralVegetationPackage, *ProceduralVegetationName, RF_Public | RF_Standalone);

	IAssetRegistry::Get()->AssetCreated(ProceduralVegetation);

	const TArray<TSharedPtr<FJsonValue>>& MegaSeedTrunkMaterials = MegaSeedResources->GetArrayField(TEXT("trunkMaterials"));
	// TODO: Add option to have materials per generation
	const FString& TrunkMaterialName = MegaSeedTrunkMaterials[0]->AsObject()->GetStringField(TEXT("name"));

	const TArray<TSharedPtr<FJsonValue>>& MegaSeedFoliage = MegaSeedResources->GetArrayField(TEXT("foliage"));
	for (const TSharedPtr<FJsonValue>& Foliage : MegaSeedFoliage)
	{
		const TSharedPtr<FJsonObject>& FoliageObject = Foliage->AsObject();
		const FString& FoliageUri = FoliageObject->GetStringField(TEXT("uri"));
		const FString FoliagePath = MegaSeedDownloadFolder / FoliageUri;

		const FString FoliageImportLocation = ImportLocation / "Foliage";
		for (auto& [VariantName, VariantCollection] : MegaSeedAsset->Variants)
		{
			PV::Facades::FFoliageFacade FoliageFacade(VariantCollection);
			FoliageFacade.SetFoliagePath(FoliageImportLocation);

			PV::Facades::FBranchFacade BranchFacade(VariantCollection);
			BranchFacade.SetTrunkMaterialPath(FoliageImportLocation / TrunkMaterialName + '.' + TrunkMaterialName);
		}

		FMegaSeedImporter::ImportFoliage(
			FoliagePath,
			FoliageImportLocation,
			[this, ProceduralVegetation, MegaSeedAsset, PreBakedMeshesPaths](const TArray<UObject*>& InImportedObjects)
				{
					AsyncTask(
						ENamedThreads::GameThread,
						[this, ProceduralVegetation, MegaSeedAsset]()
							{
#if WITH_EDITOR
								ProceduralVegetation->CreateGraphFromMegaSeed(MegaSeedAsset);
								ProceduralVegetation->MarkPackageDirty();
#endif
								ExpireImportNotification(true);
								CompleteWorkflow();
							}
					);
					for (auto& [VariantName, VariantCollection] : MegaSeedAsset->Variants)
					{
						PV::Facades::FFoliageFacade FoliageFacade(VariantCollection);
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

void FMegaSeedImportWorkflow::OnContentDownloadProgress(const FFabDownloadRequest* Request, const FFabDownloadStats& DownloadStats)
{
	SetDownloadNotificationProgress(DownloadStats.PercentComplete);
}

void FMegaSeedImportWorkflow::OnContentDownloadComplete(const FFabDownloadRequest* Request, const FFabDownloadStats& DownloadStats)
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
		UE_LOG(LogTemp, Error, TEXT("Failed to unzip MegaSeed Asset %s"), *AssetId);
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
