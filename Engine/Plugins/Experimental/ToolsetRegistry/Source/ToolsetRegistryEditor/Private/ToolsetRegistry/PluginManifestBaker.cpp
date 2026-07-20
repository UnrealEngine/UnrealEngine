// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/PluginManifestBaker.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/FieldIterator.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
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

UToolsetRegistryManifest* GetOrBakeManifestForPlugin(FName PluginName)
{
	// Per-plugin cache of unfiltered manifests. The cook splitter uses this to avoid
	// re-baking a manifest during cook.
	static TMap<FName, TStrongObjectPtr<UToolsetRegistryManifest>> Cache;

	if (const TStrongObjectPtr<UToolsetRegistryManifest>* Cached = Cache.Find(PluginName))
	{
		return Cached->Get();
	}
	UToolsetRegistryManifest* Manifest = BakeManifestForPlugin(PluginName, GetTransientPackage());
	if (Manifest)
	{
		Cache.Add(PluginName, TStrongObjectPtr<UToolsetRegistryManifest>(Manifest));
	}
	return Manifest;
}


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

	// Classes owned by the plugin live either in its /Script/<Module> packages (C++
	// UCLASS) or under its content mount /<PluginName>/... (Python-generated UClasses,
	// e.g. /EditorToolset/Python/editor_toolset/toolsets/actor_PY).
	TSet<FString> ScriptPackageNames;
	for (const FModuleDescriptor& Module : Plugin->GetDescriptor().Modules)
	{
		ScriptPackageNames.Add(FString::Printf(TEXT("/Script/%s"), *Module.Name.ToString()));
	}
	const FString PluginContentPrefix = FString::Printf(TEXT("/%s/"), *PluginName.ToString());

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
		const FString OuterName = Class->GetOutermost()->GetName();
		const bool bInScriptModule = ScriptPackageNames.Contains(OuterName);
		const bool bInContentMount = OuterName.StartsWith(PluginContentPrefix);
		if (!bInScriptModule && !bInContentMount)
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

} // namespace UE::ToolsetRegistry

#endif // WITH_EDITOR
