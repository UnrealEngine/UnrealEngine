// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialValidationCommandlet.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Materials/MaterialInstance.h"
#include "MaterialValidationGroup.h"
#include "MaterialValidationLibrary.h"
#include "MaterialValidationModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialValidationCommandlet)

UMaterialValidationCommandlet::UMaterialValidationCommandlet(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UMaterialValidationCommandlet::InitializePackageNames(const TArray<FString>& Tokens, TArray<FString>& MapPathNames, bool& bExplicitPackages)
{
	// Extract command line switches.
	for (FString const& Switch : Switches)
	{
		int32 Value;
		if (FParse::Value(*Switch, TEXT("RemoveMissing="), Value))
		{
			bRemoveMissingMaterials = Value != 0;
			UE_LOG(LogMaterialValidation, Log, TEXT("RemoveMissing: %d."), Value);
		}
		if (FParse::Value(*Switch, TEXT("AddFromDirectories="), Value))
		{
			bAddMaterialsFromDirectories = Value != 0;
			UE_LOG(LogMaterialValidation, Log, TEXT("AddFromDirectories: %d."), Value);
		}
		else if (FParse::Value(*Switch, TEXT("DumpNonApproved="), Value))
		{
			bDumpNonApprovedMaterialInstances = Value != 0;
			UE_LOG(LogMaterialValidation, Log, TEXT("DumpNonApproved: %d."), Value);
		}
		else if (FParse::Value(*Switch, TEXT("UpdateApproved="), Value))
		{
			bUpdateApprovedMaterialsInstances = Value != 0;
			UE_LOG(LogMaterialValidation, Log, TEXT("UpdateApproved: %d."), Value);
		}
	}

	// When packages are not explicitly specified, default to the packages that contain the UMaterialValidationGroup objects in the project config.
	if (!bExplicitPackages)
	{
		TArray<UMaterialValidationGroup*> Groups;
		UMaterialValidationLibrary::GetAllGroups(Groups, /*bInSyncLoad*/true);

		for (UMaterialValidationGroup* Group : Groups)
		{
			if (UPackage* Package = Group->GetPackage())
			{
				MapPathNames.Add(Package->GetLoadedPath().GetLocalFullPath());
			
				UE_LOG(LogMaterialValidation, Log, TEXT("Commandlet Adding Default Package: %s."), *MapPathNames.Last());
			}
		}

		bExplicitPackages = true;
	}
}

bool UMaterialValidationCommandlet::ShouldSkipPackage(const FString& Filename)
{
	if (Super::ShouldSkipPackage(Filename))
	{
		return true;
	}

	// Skip package if we don't find any UMaterialValidationGroup objects in it.
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	FPackagePath PackagePath = FPackagePath::FromLocalPath(Filename);
	FName PackageName = PackagePath.GetPackageFName();

	TArray<FAssetData> PackageAssetDatas;
	if (!AssetRegistry.GetAssetsByPackageName(PackageName, PackageAssetDatas, /*bIncludeOnlyOnDiskAssets*/true))
	{
		return true;
	}

	bool bHasValidationGroupAsset = false;
	for (const FAssetData& AssetData : PackageAssetDatas)
	{
		if (AssetData.IsValid() && AssetData.IsInstanceOf(UMaterialValidationGroup::StaticClass()))
		{
			bHasValidationGroupAsset = true;
			break;
		}
	}

	return !bHasValidationGroupAsset;
}

void UMaterialValidationCommandlet::PerformAdditionalOperations(UObject* Object, bool& bSavePackage)
{
	UMaterialValidationGroup* Group = Cast<UMaterialValidationGroup>(Object);
	if (Group == nullptr)
	{
		return;
	}

	UE_LOG(LogMaterialValidation, Display, TEXT("Commandlet Begin '%s'"), *Group->GetName());

	if (bRemoveMissingMaterials)
	{
		UE_LOG(LogMaterialValidation, Display, TEXT("Removing Materials."));

		UMaterialValidationLibrary::RemoveMissingMaterialsFromGroup(Group);
	}

	if (bAddMaterialsFromDirectories)
	{
		UE_LOG(LogMaterialValidation, Display, TEXT("Adding Materials."));

		UMaterialValidationLibrary::AddMaterialsFromGroupDirectoryPaths(Group);
	}

	if (bDumpNonApprovedMaterialInstances)
	{
		UE_LOG(LogMaterialValidation, Display, TEXT("Finding Non Approved Material Instances."));

		TArray<UMaterialInstance*> MaterialInstances;
		UMaterialValidationLibrary::ValidateAllMaterialsInGroup(Group, MaterialInstances);

		for (UMaterialInstance* MaterialInstance : MaterialInstances)
		{
			UE_LOG(LogMaterialValidation, Display, TEXT("Found new material instance '%s' in group '%s'"), *MaterialInstance->GetName(), *Group->GetName());
		}
	}

	if (bUpdateApprovedMaterialsInstances)
	{
		UE_LOG(LogMaterialValidation, Display, TEXT("Updating Approved Material Instances."));

		UMaterialValidationLibrary::UpdateAllMaterialsInGroup(Group);
	}

	bSavePackage = bSavePackage || bRemoveMissingMaterials || bAddMaterialsFromDirectories || bUpdateApprovedMaterialsInstances;

	UE_LOG(LogMaterialValidation, Display, TEXT("Commandlet End '%s'"), *Group->GetName());
}
