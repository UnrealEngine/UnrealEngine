// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialValidationLibrary.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MaterialValidationConfig.h"
#include "MaterialValidationGroup.h"
#include "MaterialValidationModule.h"
#include "Misc/ScopedSlowTask.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialValidationLibrary)

#define LOCTEXT_NAMESPACE "MaterialValidation"

namespace MaterialValidationLibrary {

/** 
 * Build hash for material instance that should be shared by instances that generate the same shader permutations. 
 * todo: Add non-static switch contributors.
 */
static uint32 BuildHash(UMaterialInstanceConstant const& InMaterialInstance, UMaterial const& InBaseMaterial, TConstArrayView<FMaterialParameterInfo> InStaticSwitchParameterInfo)
{
	FString KeyString;
	for (int ParameterIndex = 0; ParameterIndex < InStaticSwitchParameterInfo.Num(); ++ParameterIndex)
	{
		FMaterialParameterMetadata InstanceMeta;
		const bool bInstanceValid = InMaterialInstance.GetParameterValue(EMaterialParameterType::StaticSwitch, InStaticSwitchParameterInfo[ParameterIndex], InstanceMeta);
		const bool Value = bInstanceValid && InstanceMeta.Value.AsStaticSwitch();
		
		FMaterialParameterMetadata BaseMeta;
		const bool bBaseValid = InBaseMaterial.GetParameterValue(EMaterialParameterType::StaticSwitch, InStaticSwitchParameterInfo[ParameterIndex], BaseMeta);
		const bool BaseValue = bBaseValid && BaseMeta.Value.AsStaticSwitch();

		if (Value != BaseValue)
		{
			InStaticSwitchParameterInfo[ParameterIndex].AppendString(KeyString);
		}
	}
	return GetTypeHash(KeyString);
}

/** Build hash for material instance that should be shared by instances that generate the same shader permutations. */
static uint32 BuildHash(UMaterialInstanceConstant const& InMaterialInstance, UMaterial const& InBaseMaterial)
{
	TArray<FMaterialParameterInfo> StaticSwitchParameterInfo;
	TArray<FGuid> StaticSwitchGuids;
	InBaseMaterial.GetAllStaticSwitchParameterInfo(StaticSwitchParameterInfo, StaticSwitchGuids);
	return BuildHash(InMaterialInstance, InBaseMaterial, StaticSwitchParameterInfo);
}

/** Gather all search and exclude directory paths for a group. */
static void GetSearchPaths(UMaterialValidationGroup const& InGroup, TArray<FString>& OutPaths, TArray<FString>& OutExcludePaths)
{
	for (FDirectoryPath Path : InGroup.MaterialPaths)
	{
		OutPaths.Add(Path.Path);
	}

	for (FDirectoryPath Path : InGroup.MaterialExcludePaths)
	{
		OutExcludePaths.Add(Path.Path);
	}

	if (InGroup.bAddProjectPath)
	{
		OutPaths.Add(TEXT("/Game/"));

		//todo: Expose UEditorValidatorSubsystem::ExcludedDirectories and skip them all.
		OutExcludePaths.Add(TEXT("/Game/Developers/"));
	}

	if (InGroup.bAddProjectPluginPaths)
	{
		IPluginManager& PluginManager = IPluginManager::Get();
		TArray<TSharedRef<IPlugin>> Plugins = PluginManager.GetDiscoveredPlugins();
		for (TSharedRef<IPlugin> const& Plugin : Plugins)
		{
			if (Plugin->CanContainContent())
			{
				if (FPaths::IsUnderDirectory(Plugin->GetContentDir(), FPaths::ProjectDir()))
				{
					OutPaths.Add(FString::Printf(TEXT("/%s/"), *Plugin->GetName()));
				}
			}
		}
	}
}

/** Returns true if the PackagePath is found under any of the paths in the InPaths array. */
static bool IsPackageInPaths(FString const& PackagePath, TConstArrayView<FString> InPaths)
{
	for (FString const& Path : InPaths)
	{
		if (PackagePath.StartsWith(Path))
		{
			return true;
		}
	}
	return false;
}

/** Gather all assets of a given class using the given search and exclued paths. */
static void GetAssetsFromSearchPaths(UClass* InClass, TConstArrayView<FString> InSearchPaths, TConstArrayView<FString> InExcludePaths, TArray<FAssetData>& OutAssetDatas)
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");

	for (FString const& SearchPath : InSearchPaths)
	{
		FARFilter Filter;
		Filter.PackagePaths.Add(*SearchPath);
		Filter.ClassPaths.Add(InClass->GetClassPathName());
		Filter.bRecursivePaths = true;

		const int32 BaseAddedIndex = OutAssetDatas.Num();
		AssetRegistryModule.Get().GetAssets(Filter, OutAssetDatas);

		// FARFilter doesn't support exclude paths. So we have to manually prune :(
		TArray<FString> RelevantExcludePaths;
		for (FString const& ExcludePath : InExcludePaths)
		{
			if (ExcludePath.StartsWith(SearchPath))
			{
				RelevantExcludePaths.Add(ExcludePath);
			}
		}
		if (RelevantExcludePaths.Num() > 0)
		{
			for (int32 Index = OutAssetDatas.Num() - 1; Index >= BaseAddedIndex; --Index)
			{
				FAssetData const& AssetData = OutAssetDatas[Index];
				FString PackagePath = AssetData.PackagePath.ToString();
				if (IsPackageInPaths(PackagePath, RelevantExcludePaths))
				{
					OutAssetDatas.RemoveAtSwap(Index, 1, EAllowShrinking::No);
				}
			}
		}
	}
}

/** Convert a string path to a FSoftObjectPath taking into account any asset redirectors. */
FSoftObjectPath ConvertStringPathToSoftObjectPath(FString const& InAssetPath)
{
	FSoftObjectPath CurrentPath(InAssetPath);

	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	const int32 MaxRedirects = 10;
	for (int32 RedirectDepth = 0; RedirectDepth < MaxRedirects; ++RedirectDepth)
	{
		FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(CurrentPath);
		if (!AssetData.IsValid())
		{
			break;
		}

		if (!AssetData.IsRedirector())
		{
			break;
		}

		FString RedirectedPath;
		if (!AssetData.GetTagValue("DestinationObject", RedirectedPath))
		{
			break;
		}

		CurrentPath = FSoftObjectPath(RedirectedPath);
	}

	return CurrentPath;
}

/** 
 * Load the instance hierarchy for a material and add all permutations to the FMaterialValidationDesc. 
 * This is potentially very slow for a material with many references that may also load/compile textures etc.
 */
static void LoadMaterialInstanceConstants(UMaterial const& InMaterial, TArray<UMaterialInstanceConstant*>& OutMaterialInstances)
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	const FAssetData MaterialAssetData = AssetRegistry.GetAssetByObjectPath(InMaterial.GetPathName());
	if (!MaterialAssetData.IsValid())
	{
		return;
	}

	TQueue<FName> ToVisit;
	ToVisit.Enqueue(MaterialAssetData.PackageName);
	TSet<FName> VisitedPackages;

	while (!ToVisit.IsEmpty())
	{
		FName CurrentPackageName;
		ToVisit.Dequeue(CurrentPackageName);

		TArray<FName> ReferencerPackageNames;
		AssetRegistry.GetReferencers(CurrentPackageName, ReferencerPackageNames);

		for (const FName& PackageName : ReferencerPackageNames)
		{
			TArray<FAssetData> AssetDatas;
			AssetRegistry.GetAssetsByPackageName(PackageName, AssetDatas, true);

			for (FAssetData const& AssetData : AssetDatas)
			{
				if (!AssetData.IsValid())
				{
					continue;
				}
				if (!AssetData.IsInstanceOf(UMaterialInstanceConstant::StaticClass()))
				{
					continue;
				}
				if (VisitedPackages.Contains(PackageName))
				{
					continue;
				}

				VisitedPackages.Add(PackageName);
				ToVisit.Enqueue(PackageName);
				break;
			}
		}
	}

	UE_LOG(LogMaterialValidation, Display, TEXT("Found %d material instances for %s."), VisitedPackages.Num(), *InMaterial.GetName());

	FScopedSlowTask SlowTask(static_cast<float>(VisitedPackages.Num()), LOCTEXT("LoadingMaterialInstances", "Loading Material Instances..."));

	for (FName PackageName : VisitedPackages)
	{
		SlowTask.EnterProgressFrame();

		TArray<FAssetData> AssetDatas;
		AssetRegistry.GetAssetsByPackageName(PackageName, AssetDatas, true);
		for (FAssetData const& AssetData : AssetDatas)
		{
			if (!AssetData.IsValid())
			{
				continue;
			}
			if (!AssetData.IsInstanceOf(UMaterialInstanceConstant::StaticClass()))
			{
				continue;
			}
			if (UMaterialInstanceConstant* MaterialInstance = Cast<UMaterialInstanceConstant>(AssetData.GetAsset()))
			{
				if (MaterialInstance->GetMaterial() == &InMaterial)
				{
					OutMaterialInstances.Add(MaterialInstance);
				}
			}
		}
	}
}

/** Load the instance hierarchy for a material and add all permutations to the FMaterialValidationDesc. */
static void UpdateValidMaterialInstances(UMaterial const& InMaterial, FMaterialValidationDesc& OutDesc)
{
	TArray<UMaterialInstanceConstant*> MaterialInstances;
	LoadMaterialInstanceConstants(InMaterial, MaterialInstances);

	TArray<FMaterialParameterInfo> StaticSwitchParameterInfo;
	TArray<FGuid> StaticSwitchGuids;
	InMaterial.GetAllStaticSwitchParameterInfo(StaticSwitchParameterInfo, StaticSwitchGuids);

	OutDesc.ApprovedPermutationHashes.Reset();
	for (UMaterialInstanceConstant* MaterialInstance : MaterialInstances)
 	{
 		const uint32 Hash = BuildHash(*MaterialInstance, InMaterial, StaticSwitchParameterInfo);
		if (Hash != 0 && !OutDesc.ApprovedPermutationHashes.Contains(Hash))
		{
			UE_LOG(LogMaterialValidation, Log, TEXT("Add material instance '%s' to approved list."), *MaterialInstance->GetName());
			OutDesc.ApprovedPermutationHashes.Add(Hash);
		}
 	}
}

/** Load the instance hierarchy for a material and find permutations that are not in the FMaterialValidationDesc. */
static void GetNonValidMaterialInstances(UMaterial const& InMaterial, FMaterialValidationDesc const& InDesc, TArray<UMaterialInstance*>& OutMaterialInstances)
{
	TArray<UMaterialInstanceConstant*> MaterialInstances;
	LoadMaterialInstanceConstants(InMaterial, MaterialInstances);

	TArray<FMaterialParameterInfo> StaticSwitchParameterInfo;
	TArray<FGuid> StaticSwitchGuids;
	InMaterial.GetAllStaticSwitchParameterInfo(StaticSwitchParameterInfo, StaticSwitchGuids);

	for (UMaterialInstanceConstant* MaterialInstance : MaterialInstances)
	{
		const uint32 Hash = BuildHash(*MaterialInstance, InMaterial, StaticSwitchParameterInfo);
		if (Hash != 0 && !InDesc.ApprovedPermutationHashes.Contains(Hash))
		{
			OutMaterialInstances.Add(MaterialInstance);
		}
	}
}

/** Returns false if the material instance's parent material is in the validation group, but the material instance isn't in the approved list. */
static bool IsValidationSuccess(UMaterialValidationGroup const& InGroup, UMaterialInstanceConstant const& InMaterialInstance)
{
	UMaterial const* Material = InMaterialInstance.GetMaterial();
	const FSoftObjectPath SoftPackagePath(Material);
	const FString PackagePath = SoftPackagePath.ToString();

	FMaterialValidationDesc const* Settings = InGroup.Materials.Find(PackagePath);
	if (Settings == nullptr)
	{
		return true;
	}

	uint32 Hash = BuildHash(InMaterialInstance, *Material);
	return Hash == 0 || Settings->ApprovedPermutationHashes.Contains(Hash);
}

} //namespace MaterialValidationLibrary


UMaterialValidationLibrary::UMaterialValidationLibrary(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UMaterialValidationLibrary::GetAllGroups(TArray<UMaterialValidationGroup*>& OutGroups, bool bInSyncLoad)
{
	UMaterialValidationConfig const* Config = GetDefault<UMaterialValidationConfig>();
	if (!Config->bEnable)
	{
		return;
	}

	for (TSoftObjectPtr<UMaterialValidationGroup> GroupSoftPtr : Config->Groups)
	{
		if (bInSyncLoad)
		{
			if (UMaterialValidationGroup* Group = GroupSoftPtr.LoadSynchronous())
			{
				OutGroups.Add(Group);
			}
		}
		else
		{
			if (GroupSoftPtr.IsValid())
			{
				if (UMaterialValidationGroup* Group = GroupSoftPtr.Get())
				{
					OutGroups.Add(Group);
				}
			}
			else if (!GroupSoftPtr.IsNull())
			{
				// Trigger async load in anticipation of being called again.
				GroupSoftPtr.LoadAsync({});
			}
		}
	}
}

void UMaterialValidationLibrary::ResetGroup(UMaterialValidationGroup* InGroup)
{
	if (InGroup != nullptr)
	{
		InGroup->Materials.Reset();
		InGroup->Approvers.Reset();
	}
}

void UMaterialValidationLibrary::AddMaterialsToGroup(UMaterialValidationGroup* InGroup, TArray<UMaterial*> const& InMaterials, bool bInUpdatePermutations)
{
	if (InGroup == nullptr)
	{
		return;
	}
	
	UE_LOG(LogMaterialValidation, Display, TEXT("Adding %d materials."), InMaterials.Num());

	FScopedSlowTask SlowTask(static_cast<float>(InMaterials.Num()), LOCTEXT("AddingMaterials", "Adding Materials..."), bInUpdatePermutations);

	for (UMaterial* Material : InMaterials)
	{
		SlowTask.EnterProgressFrame();

		if (Material != nullptr)
		{
			const FSoftObjectPath SoftPackagePath(Material);
			const FString PackagePath = SoftPackagePath.ToString();

			FMaterialValidationDesc& Desc = InGroup->Materials.FindOrAdd(PackagePath);
			if (bInUpdatePermutations)
			{
				MaterialValidationLibrary::UpdateValidMaterialInstances(*Material, Desc);
			}
		}
	}

	InGroup->Modify();
}

void UMaterialValidationLibrary::AddMaterialsFromGroupDirectoryPaths(UMaterialValidationGroup* InGroup)
{
	if (InGroup == nullptr)
	{
		return;
	}

	// Iterate over search paths and gather all UMaterials found in the asset registry.
	TArray<FString> SearchPaths;
	TArray<FString> ExcludePaths;
	MaterialValidationLibrary::GetSearchPaths(*InGroup, SearchPaths, ExcludePaths);

	TArray<FAssetData> AssetDatas;
	MaterialValidationLibrary::GetAssetsFromSearchPaths(UMaterial::StaticClass(), SearchPaths, ExcludePaths, AssetDatas);
		
	UE_LOG(LogMaterialValidation, Display, TEXT("Found %d materials in %d directories."), AssetDatas.Num(), SearchPaths.Num());

	// Iterate over UMaterial assets and add them if not found.
	int32 bNumAdded = 0;
	for (FAssetData const& AssetData : AssetDatas)
	{
		FString MaterialPath = AssetData.ToSoftObjectPath().ToString();

		if (!InGroup->Materials.Contains(MaterialPath))
		{
			UE_LOG(LogMaterialValidation, Log, TEXT("Adding material '%s' to '%s'."), *AssetData.AssetName.ToString(), *InGroup->GetName());
			InGroup->Materials.Add(MaterialPath);
			bNumAdded++;
		}
	}

	if (bNumAdded)
	{
		InGroup->Modify();
	}
}

void UMaterialValidationLibrary::RemoveMissingMaterialsFromGroup(UMaterialValidationGroup* InGroup)
{
	if (InGroup == nullptr)
	{
		return;
	}

	TArray<FString> SearchPaths;
	TArray<FString> ExcludePaths;
	MaterialValidationLibrary::GetSearchPaths(*InGroup, SearchPaths, ExcludePaths);

	TArray<FString> ToRemove;
	for (TPair<FString, FMaterialValidationDesc>& It : InGroup->Materials)
	{
		const FSoftObjectPath SoftPackagePath = MaterialValidationLibrary::ConvertStringPathToSoftObjectPath(It.Key);
		const FString PackagePath = SoftPackagePath.ToString();

		if (!FPackageName::DoesPackageExist(SoftPackagePath.GetLongPackageName()))
		{
			ToRemove.Add(It.Key);
			continue;
		}

		if (MaterialValidationLibrary::IsPackageInPaths(PackagePath, ExcludePaths))
		{
			ToRemove.Add(It.Key);
			continue;
		}

		if (!MaterialValidationLibrary::IsPackageInPaths(PackagePath, SearchPaths))
		{
			ToRemove.Add(It.Key);
		}
	}

	UE_LOG(LogMaterialValidation, Display, TEXT("Removing %d materials."), ToRemove.Num());

	for (FString const& Material : ToRemove)
	{
		UE_LOG(LogMaterialValidation, Log, TEXT("Removing material '%s' from '%s'."), *Material, *InGroup->GetName());
		InGroup->Materials.Remove(Material);
	}

	if (ToRemove.Num() > 0)
	{
		InGroup->Modify();
	}
}

void UMaterialValidationLibrary::UpdateAllMaterialsInGroup(UMaterialValidationGroup* InGroup)
{
	if (InGroup == nullptr)
	{
		return;
	}
	
	UE_LOG(LogMaterialValidation, Display, TEXT("Updating %d materials."), InGroup->Materials.Num());

	FScopedSlowTask SlowTask(static_cast<float>(InGroup->Materials.Num()), LOCTEXT("UpdatingMaterials", "Updating Materials..."));
	
	for (TPair<FString, FMaterialValidationDesc>& It : InGroup->Materials)
	{
		SlowTask.EnterProgressFrame();

		TSoftObjectPtr<UMaterial> MaterialSoftPtr(MaterialValidationLibrary::ConvertStringPathToSoftObjectPath(It.Key));
		if (UMaterial const* Material = MaterialSoftPtr.LoadSynchronous())
		{
			MaterialValidationLibrary::UpdateValidMaterialInstances(*Material, It.Value);
		}
	}

	InGroup->Modify();
}

void UMaterialValidationLibrary::ValidateAllMaterialsInGroup(UMaterialValidationGroup* InGroup, TArray<UMaterialInstance*>& OutMaterialInstances)
{
	if (InGroup == nullptr)
	{
		return;
	}

	UE_LOG(LogMaterialValidation, Display, TEXT("Validating %d materials."), InGroup->Materials.Num());

	FScopedSlowTask SlowTask(static_cast<float>(InGroup->Materials.Num()), LOCTEXT("ValidatingMaterials", "Validating Materials..."));
	
	for (TPair<FString, FMaterialValidationDesc>& It : InGroup->Materials)
	{
		SlowTask.EnterProgressFrame();

		TSoftObjectPtr<UMaterial> MaterialSoftPtr(MaterialValidationLibrary::ConvertStringPathToSoftObjectPath(It.Key));
		if (UMaterial const* Material = MaterialSoftPtr.LoadSynchronous())
		{
			MaterialValidationLibrary::GetNonValidMaterialInstances(*Material, It.Value, OutMaterialInstances);
		}
	}
}

void UMaterialValidationLibrary::AddMaterialInstanceToGroup(UMaterialValidationGroup* InGroup, UMaterialInstance* InMaterialInstance)
{
	if (InGroup != nullptr)
	{
		if (UMaterialInstanceConstant* MaterialInstance = Cast<UMaterialInstanceConstant>(InMaterialInstance))
		{
			UMaterial const* BaseMaterial = MaterialInstance->GetMaterial();
			const FSoftObjectPath SoftPackagePath(BaseMaterial);
			const FString PackagePath = SoftPackagePath.ToString();

			if (FMaterialValidationDesc* Settings = InGroup->Materials.Find(PackagePath))
			{
				const uint32 Hash = MaterialValidationLibrary::BuildHash(*MaterialInstance, *BaseMaterial);
				if (Hash != 0 && !Settings->ApprovedPermutationHashes.Contains(Hash))
				{
					UE_LOG(LogMaterialValidation, Log, TEXT("Add material instance '%s' to approved list."), *MaterialInstance->GetName());

					Settings->ApprovedPermutationHashes.Add(Hash);
					InGroup->Modify();
				}
			}
		}
	}
}

bool UMaterialValidationLibrary::ValidateMaterialInstanceInGroup(UMaterialValidationGroup const* InGroup, UMaterialInstance* InMaterialInstance)
{
	if (InGroup != nullptr)
	{
		if (UMaterialInstanceConstant* MaterialInstance = Cast<UMaterialInstanceConstant>(InMaterialInstance))
		{
			return MaterialValidationLibrary::IsValidationSuccess(*InGroup, *MaterialInstance);
		}
	}
	
	return true;
}

bool UMaterialValidationLibrary::ValidateMaterialInGroup(UMaterialValidationGroup const* InGroup, UMaterial* InMaterial)
{
	if (InGroup == nullptr || InMaterial == nullptr)
	{
		return true;
	}

	const FSoftObjectPath SoftPackagePath(InMaterial);
	const FString PackagePath = SoftPackagePath.ToString();

	if (InGroup->Materials.Contains(PackagePath))
	{
		return true;
	}

	TArray<FString> SearchPaths;
	TArray<FString> ExcludePaths;
	MaterialValidationLibrary::GetSearchPaths(*InGroup, SearchPaths, ExcludePaths);

	if (MaterialValidationLibrary::IsPackageInPaths(PackagePath, ExcludePaths))
	{
		return true;
	}

	if (MaterialValidationLibrary::IsPackageInPaths(PackagePath, SearchPaths))
	{
		return false;
	}

	return true;
}

int32 UMaterialValidationLibrary::GetApprovedPermutationCount(TSoftObjectPtr<UMaterial> InMaterial)
{
	TArray<UMaterialValidationGroup*> Groups;
	GetAllGroups(Groups, true);

	for (UMaterialValidationGroup* Group : Groups)
	{
		if (FMaterialValidationDesc* Settings = Group->Materials.Find(InMaterial.ToSoftObjectPath().ToString()))
		{
			return Settings->ApprovedPermutationHashes.Num();
		}
	}

	// The Material was not found.
	return 0;
}

#undef LOCTEXT_NAMESPACE
