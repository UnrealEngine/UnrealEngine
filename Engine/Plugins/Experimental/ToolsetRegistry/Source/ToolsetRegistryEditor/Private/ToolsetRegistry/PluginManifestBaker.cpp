// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/PluginManifestBaker.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/FieldIterator.h"
#include "UObject/ICookInfo.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectIterator.h"

#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/ManifestBaker.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"

#if WITH_EDITOR

namespace UE::ToolsetRegistry
{


UToolsetRegistryManifest* BakeManifestForPlugin(FName PluginName, UObject* Outer)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName.ToString());
	if (!Plugin)
	{
		return nullptr;
	}

	if (!UToolsetRegistry::IsAvailable())
	{
		return nullptr;
	}

	TSet<FString> ScriptPackageNames;
	for (const FModuleDescriptor& Module : Plugin->GetDescriptor().Modules)
	{
		ScriptPackageNames.Add(FString::Printf(TEXT("/Script/%s"), *Module.Name.ToString()));
	}

	UToolsetRegistryManifest* Manifest =
		NewObject<UToolsetRegistryManifest>(Outer, NAME_None, RF_Public | RF_Standalone);
	Manifest->PluginName = PluginName;

	for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
	{
		UClass* Class = *ClassIt;
		if (!Class->IsChildOf(UToolsetDefinition::StaticClass()))
		{
			continue;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract))
		{
			continue;
		}
		if (!ScriptPackageNames.Contains(Class->GetOutermost()->GetName()))
		{
			continue;
		}
		if (!UToolsetRegistry::IsToolsetClassRegistered(Class))
		{
			continue;
		}
		
		FToolsetManifestEntry Entry = BakeEntryForToolsetClass(Class);
		if (Entry.Tools.IsEmpty())
		{
			continue;
		}
		
		Manifest->Toolsets.Add(
			FName(*FFunctionLibraryToolset::GetToolsetClassName(Class)),
			MoveTemp(Entry));
	}

	if (Manifest->Toolsets.IsEmpty())
	{
		// Created with RF_Standalone above, so it would survive GC unless we drop the flags.
		Manifest->ClearFlags(RF_Standalone | RF_Public);
		return nullptr;
	}

	return Manifest;
}

void FilterEntryToRuntimeCallable(FToolsetManifestEntry& Entry, const FString& ToolsetName)
{
	TSet<FString> SurvivingFullNames;
	for (auto It = Entry.Tools.CreateIterator(); It; ++It)
	{
		if (!It->Value.bRuntimeCallable)
		{
			It.RemoveCurrent();
			continue;
		}
		SurvivingFullNames.Add(
			FString::Printf(TEXT("%s.%s"), *ToolsetName, *It->Key.ToString()));
	}

	if (!ensureMsgf(!Entry.JsonSchema.IsEmpty(),
		TEXT("Entry for toolset '%s' has empty JsonSchema; skipping schema rewrite"),
		*ToolsetName))
	{
		return;
	}

	const TSharedPtr<FJsonObject> SchemaObject = Internal::JsonStringToJsonObject(Entry.JsonSchema);
	const TArray<TSharedPtr<FJsonValue>>* CatalogTools = nullptr;
	if (!ensureMsgf(SchemaObject.IsValid() &&
			SchemaObject->TryGetArrayField(TEXT("tools"), CatalogTools),
		TEXT("Entry for toolset '%s' has malformed JsonSchema (missing 'tools' array); skipping schema rewrite"),
		*ToolsetName))
	{
		return;
	}

	TArray<TSharedPtr<FJsonValue>> Filtered;
	Filtered.Reserve(SurvivingFullNames.Num());
	for (const TSharedPtr<FJsonValue>& ToolValue : *CatalogTools)
	{
		const TSharedPtr<FJsonObject>* ToolObject = nullptr;
		FString CatalogName;
		if (ToolValue.IsValid() &&
			ToolValue->TryGetObject(ToolObject) &&
			(*ToolObject)->TryGetStringField(TEXT("name"), CatalogName) &&
			SurvivingFullNames.Contains(CatalogName))
		{
			Filtered.Add(ToolValue);
		}
	}
	SchemaObject->SetArrayField(TEXT("tools"), Filtered);
	Entry.JsonSchema = Internal::JsonToString(SchemaObject.ToSharedRef());
}

void FilterManifestToRuntimeCallable(TNotNull<UToolsetRegistryManifest*> Manifest)
{
	for (auto It = Manifest->Toolsets.CreateIterator(); It; ++It)
	{
		FilterEntryToRuntimeCallable(It->Value, It->Key.ToString());
		if (It->Value.Tools.IsEmpty())
		{
			It.RemoveCurrent();
		}
	}
}

UToolsetRegistryManifest* SaveManifestForPlugin(FName PluginName)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName.ToString());
	if (!Plugin)
	{
		UE_LOGF(LogToolsetRegistry, Error,
			"Plugin %ls not found", *PluginName.ToString());
		return nullptr;
	}

	if (!Plugin->CanContainContent())
	{
		UE_LOGF(LogToolsetRegistry, Error,
			"Plugin %ls has CanContainContent=false; cannot save manifest under its content path",
			*PluginName.ToString());
		return nullptr;
	}

	const FString PackageName = FString::Printf(
		TEXT("/%s/Generated/ToolsetManifest"), *PluginName.ToString());

	UPackage* Package = CreatePackage(*PackageName);
	if (!Package)
	{
		UE_LOGF(LogToolsetRegistry, Error,
			"Failed to create package %ls", *PackageName);
		return nullptr;
	}

	// SavePackage rejects packages that aren't fully loaded so it can't clobber unread on-disk
	// content. We always overwrite from a freshly-baked manifest, so flag the package ready.
	Package->MarkAsFullyLoaded();

	// On repeat invocations the previous manifest is still attached to the package and would
	// collide with our rename. Move it out so the name is free.
	if (UToolsetRegistryManifest* Existing =
			FindObject<UToolsetRegistryManifest>(Package, TEXT("ToolsetManifest")))
	{
		Existing->ClearFlags(RF_Standalone | RF_Public);
		Existing->Rename(nullptr, GetTransientPackage(),
			REN_NonTransactional | REN_DoNotDirty | REN_AllowPackageLinkerMismatch);
	}

	UToolsetRegistryManifest* Manifest = BakeManifestForPlugin(PluginName, Package);
	if (!Manifest)
	{
		return nullptr;
	}

	// Strip editor-only tools from the manifest before it goes to disk so the runtime
	// loader can register everything it finds without a per-tool filter.
	FilterManifestToRuntimeCallable(Manifest);
	if (Manifest->Toolsets.IsEmpty())
	{
		UE_LOGF(LogToolsetRegistry, Display,
			"Plugin %ls has no AIRuntimeCallable tools after filtering; no manifest will be saved.",
			*PluginName.ToString());
		// BakeManifestForPlugin created it with RF_Standalone, which would otherwise
		// keep this discarded manifest alive across GC.
		Manifest->ClearFlags(RF_Standalone | RF_Public);
		return nullptr;
	}

	Manifest->Rename(TEXT("ToolsetManifest"), Package,
		REN_NonTransactional | REN_DoNotDirty);

	FAssetRegistryModule::AssetCreated(Manifest);
	Package->MarkPackageDirty();

	const FString FilePath = FPackageName::LongPackageNameToFilename(
		PackageName, FPackageName::GetAssetPackageExtension());

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;

	if (!UPackage::SavePackage(Package, Manifest, *FilePath, SaveArgs))
	{
		UE_LOGF(LogToolsetRegistry, Error,
			"Failed to save manifest package to %ls (see preceding LogSavePackage / LogPackageName entries for details)",
			*FilePath);
		return nullptr;
	}

	UE_LOGF(LogToolsetRegistry, Display,
		"Saved toolset manifest for plugin %ls to %ls",
		*PluginName.ToString(), *FilePath);
	return Manifest;
}

namespace
{
	// Module-static map of plugins we've subscribed for to the delegate handle returned by
	// AddLambda. Lets UnsubscribePluginFromCookBake remove the exact handle and lets repeat
	// Subscribe calls (hot reload, redundant registration) collapse into a single entry.
	TMap<FName, FDelegateHandle>& GetSubscribedPlugins()
	{
		static TMap<FName, FDelegateHandle> SubscribedPlugins;
		return SubscribedPlugins;
	}
}

void SubscribePluginToCookBake(FName PluginName)
{
	TMap<FName, FDelegateHandle>& Subscribed = GetSubscribedPlugins();
	if (!ensureMsgf(!Subscribed.Contains(PluginName),
		TEXT("SubscribePluginToCookBake('%s') called while a subscription is already live; "
		     "did you forget a matching UnsubscribePluginFromCookBake at module shutdown?"),
		*PluginName.ToString()))
	{
		return;
	}

	const FDelegateHandle Handle = UE::Cook::FDelegates::ConfigureCookSession.AddLambda(
		[PluginName](UE::Cook::ICookInfo&)
		{
			SaveManifestForPlugin(PluginName);
		});
	Subscribed.Add(PluginName, Handle);
}

void UnsubscribePluginFromCookBake(FName PluginName)
{
	TMap<FName, FDelegateHandle>& Subscribed = GetSubscribedPlugins();
	FDelegateHandle Handle;
	if (Subscribed.RemoveAndCopyValue(PluginName, Handle))
	{
		UE::Cook::FDelegates::ConfigureCookSession.Remove(Handle);
	}
}

namespace
{
	FAutoConsoleCommand CommandBakeManifest(
		TEXT("ToolsetRegistry.BakeManifest"),
		TEXT("Bakes and saves a toolset manifest for the named plugin. "
		     "Usage: ToolsetRegistry.BakeManifest <PluginName>"),
		FConsoleCommandWithArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args)
			{
				if (Args.IsEmpty())
				{
					UE_LOGF(LogToolsetRegistry, Warning,
						"Usage: ToolsetRegistry.BakeManifest <PluginName>");
					return;
				}
				SaveManifestForPlugin(FName(*Args[0]));
			}),
		ECVF_Default);
}

} // namespace UE::ToolsetRegistry

#endif // WITH_EDITOR
