// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameFeaturesToolset.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "GameFeatureAction.h"
#include "GameFeatureData.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PluginDescriptor.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameFeaturesToolset)

namespace
{
	bool IsGameFeaturePlugin(const IPlugin& Plugin)
	{
		for (const FPluginReferenceDescriptor& Dep : Plugin.GetDescriptor().Plugins)
		{
			if (Dep.Name == TEXT("GameFeatures") && Dep.bEnabled)
			{
				return true;
			}
		}
		return false;
	}

	// Returns true if Name is a valid plugin identifier: non-empty, letters/digits/underscores only.
	bool IsValidPluginName(const FString& Name)
	{
		if (Name.IsEmpty())
		{
			return false;
		}
		for (TCHAR Ch : Name)
		{
			if (!FChar::IsAlnum(Ch) && Ch != TEXT('_'))
			{
				return false;
			}
		}
		return true;
	}
}

TArray<FString> UGameFeaturesToolset::ListGameFeatures()
{
	TArray<FString> Names;
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
	{
		if (IsGameFeaturePlugin(Plugin.Get()))
		{
			Names.Add(Plugin->GetName());
		}
	}
	Names.Sort();
	return Names;
}

UGameFeatureData* UGameFeaturesToolset::FindGameFeatureData(const FString& PluginName)
{
	if (PluginName.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("PluginName cannot be empty."));
		return nullptr;
	}

	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
	if (!Plugin.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Plugin '%s' was not found."), *PluginName));
		return nullptr;
	}

	if (!IsGameFeaturePlugin(*Plugin))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Plugin '%s' is not a Game Feature Plugin."), *PluginName));
		return nullptr;
	}

	const FString AssetPath = FString::Printf(TEXT("/%s/%s"), *PluginName, *PluginName);
	UGameFeatureData* Data = Cast<UGameFeatureData>(
		StaticLoadObject(UGameFeatureData::StaticClass(), nullptr, *AssetPath));

	if (!Data)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Could not load GameFeatureData at '%s'."), *AssetPath));
		return nullptr;
	}

	return Data;
}

FString UGameFeaturesToolset::GetPluginName(UGameFeatureData* Data)
{
	if (!Data)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Data is null."));
		return FString();
	}

	FString OutName;
	UGameFeatureData::GetPluginName(Data, OutName);
	return OutName;
}

TArray<UGameFeatureAction*> UGameFeaturesToolset::GetActions(UGameFeatureData* Data)
{
	if (!Data)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Data is null."));
		return {};
	}

	return Data->GetActions();
}

UGameFeatureData* UGameFeaturesToolset::CreateGameFeaturePlugin(
	const FString& PluginName, const FString& Description)
{
	// Step 1: Validate inputs.
	if (!IsValidPluginName(PluginName))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(
				TEXT("PluginName '%s' is invalid. Must be non-empty and contain only "
				     "letters, digits, and underscores."),
				*PluginName));
		return nullptr;
	}

	if (IPluginManager::Get().FindPlugin(PluginName).IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("A plugin named '%s' already exists."), *PluginName));
		return nullptr;
	}

	// Step 2: Create the directory tree.
	const FString PluginDir = FPaths::ProjectPluginsDir() / TEXT("GameFeatures") / PluginName;
	const FString ContentDir = PluginDir / TEXT("Content");
	const FString UpluginPath = PluginDir / (PluginName + TEXT(".uplugin"));

	// bCommitted makes all guards no-ops on success. Guards are registered incrementally
	// (each immediately after the operation it reverses), so only operations that succeeded
	// are unwound. LIFO teardown order: GC-data -> unmount -> remove-from-list -> delete-directory.
	bool bCommitted = false;

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (!PlatformFile.CreateDirectoryTree(*ContentDir))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Failed to create directory '%s'."), *ContentDir));
		return nullptr;
	}
	ON_SCOPE_EXIT
	{
		if (!bCommitted)
		{
			PlatformFile.DeleteDirectoryRecursively(*PluginDir);
		}
	};

	// Step 3: Write the .uplugin file.
	FPluginDescriptor Descriptor;
	Descriptor.FriendlyName = PluginName;
	Descriptor.Description = Description;
	Descriptor.Version = 1;
	Descriptor.VersionName = TEXT("1.0");
	Descriptor.Category = TEXT("GameFeatures");
	Descriptor.bExplicitlyLoaded = true;
	Descriptor.bCanContainContent = true;

	FPluginReferenceDescriptor GameFeaturesRef;
	GameFeaturesRef.Name = TEXT("GameFeatures");
	GameFeaturesRef.bEnabled = true;
	Descriptor.Plugins.Add(GameFeaturesRef);

	FText SaveFailReason;
	if (!Descriptor.Save(UpluginPath, SaveFailReason))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Failed to write .uplugin: %s"), *SaveFailReason.ToString()));
		return nullptr;
	}

	// Step 4: Mount the plugin.
	if (!IPluginManager::Get().AddToPluginsList(UpluginPath))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Failed to add '%s' to the plugin list."), *PluginName));
		return nullptr;
	}
	ON_SCOPE_EXIT
	{
		if (!bCommitted)
		{
			FText RemoveReason;
			IPluginManager::Get().RemoveFromPluginsList(UpluginPath, &RemoveReason);
		}
	};

	if (!IPluginManager::Get().MountExplicitlyLoadedPlugin(PluginName))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Failed to mount plugin '%s'."), *PluginName));
		return nullptr;
	}
	ON_SCOPE_EXIT
	{
		if (!bCommitted)
		{
			FText UnmountReason;
			IPluginManager::Get().UnmountExplicitlyLoadedPlugin(PluginName, &UnmountReason);
		}
	};

	// Step 5: Create the UGameFeatureData asset in-memory.
	const FString PackagePath = FString::Printf(TEXT("/%s/%s"), *PluginName, *PluginName);
	UPackage* NewPackage = CreatePackage(*PackagePath);
	if (!NewPackage)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Failed to create package at '%s'."), *PackagePath));
		return nullptr;
	}
	// Declared here (before the scope exit) so the lambda can reference it.
	// Initialized after NewObject below.
	UGameFeatureData* Data = nullptr;

	ON_SCOPE_EXIT
	{
		if (!bCommitted)
		{
			// RF_Standalone prevents GC even when a package is marked as garbage, so clear
			// it from Data explicitly before marking both for collection.
			if (Data)
			{
				Data->ClearFlags(RF_Standalone);
				Data->MarkAsGarbage();
			}
			NewPackage->MarkAsGarbage();
		}
	};

	Data = NewObject<UGameFeatureData>(
		NewPackage, FName(*PluginName), RF_Public | RF_Standalone);
	if (!Data)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(
				TEXT("Failed to create GameFeatureData object in package '%s'."), *PackagePath));
		return nullptr;
	}

	// Step 6: Save to disk.
	FString PackageFilename;
	if (!FPackageName::TryConvertLongPackageNameToFilename(
			PackagePath, PackageFilename, FPackageName::GetAssetPackageExtension()))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(
				TEXT("Failed to resolve file path for package '%s'."), *PackagePath));
		return nullptr;
	}

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Standalone;
	SaveArgs.Error = GLog;

	if (!UPackage::SavePackage(NewPackage, Data, *PackageFilename, SaveArgs))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Failed to save package to '%s'."), *PackageFilename));
		return nullptr;
	}

	// Step 7: Notify the asset registry now that the asset is durably saved.
	FAssetRegistryModule::AssetCreated(Data);

	bCommitted = true;
	return Data;
}
