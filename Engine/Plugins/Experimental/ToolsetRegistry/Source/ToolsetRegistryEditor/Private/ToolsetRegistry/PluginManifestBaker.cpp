// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/PluginManifestBaker.h"

#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/ManifestBaker.h"
#include "ToolsetRegistry/Module.h"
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
	const TArray<UClass*> ToolsetClasses = CollectToolsetClassesForPlugin(PluginName);
	if (ToolsetClasses.IsEmpty())
	{
		return nullptr;
	}

	UToolsetRegistryManifest* Manifest =
		NewObject<UToolsetRegistryManifest>(Outer, NAME_None, RF_Public | RF_Standalone);
	Manifest->PluginName = PluginName;

	for (UClass* ToolsetClass : ToolsetClasses)
	{
		FToolsetManifestEntry Entry = BakeEntryForToolsetClass(ToolsetClass);
		if (Entry.Tools.IsEmpty())
		{
			continue;
		}

		Manifest->Toolsets.Add(FName(*FFunctionLibraryToolset::GetToolsetClassName(ToolsetClass)), MoveTemp(Entry));
	}

	if (Manifest->Toolsets.IsEmpty())
	{
		// Created with RF_Standalone above, so it would survive GC unless we drop the flags.
		Manifest->ClearFlags(RF_Standalone | RF_Public);
		return nullptr;
	}

	return Manifest;
}

} // namespace UE::ToolsetRegistry

#endif // WITH_EDITOR
