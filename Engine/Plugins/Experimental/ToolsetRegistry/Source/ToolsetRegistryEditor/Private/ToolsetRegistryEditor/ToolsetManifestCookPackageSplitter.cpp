// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Containers/Array.h"
#include "CookPackageSplitter.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"

#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/PluginManifestBaker.h"
#include "ToolsetRegistry/ToolsetManifestPaths.h"
#include "ToolsetRegistry/ToolsetManifestSeed.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"
#include "ToolsetRegistryEditor/Module.h"

/**
 * Splits the shared UToolsetManifestSeed to emit a UToolsetRegistryManifest per plugin at cook time.
 *
 * ToolsetRegistry commits the only seed. During cook, this splitter fires for it and generates one
 * manifest package per plugin that registered a toolset with AIRuntimeCallable tools, which the
 * cooked runtime loads via UToolsetRegistry::RegisterToolsetClass.
 */
class FToolsetManifestCookPackageSplitter : public ICookPackageSplitter
{
public:
	static bool ShouldSplit(UObject* SplitData)
	{
		return SplitData && SplitData->IsA<UToolsetManifestSeed>();
	}

	static FString GetSplitterDebugName()
	{
		return TEXT("FToolsetManifestCookPackageSplitter");
	}

	virtual FGenerationManifest ReportGenerationManifest(const UPackage* OwnerPackage, const UObject* OwnerObject) override
	{
		FGenerationManifest Manifest;

		for (const FName PluginName : UE::ToolsetRegistry::Private::SnapshotRuntimeEnabledPluginsForCook())
		{
			FGeneratedPackage GeneratedPackage;
			GeneratedPackage.RelativePath = PluginName.ToString();
			GeneratedPackage.SetCreateAsMap(false);
			Manifest.GeneratedPackages.Add(MoveTemp(GeneratedPackage));
		}

		return Manifest;
	}

	virtual bool PopulateGeneratedPackage(FPopulateContext& PopulateContext) override
	{
		UPackage* TargetPackage = PopulateContext.GetTargetPackage();
		if (!TargetPackage)
		{
			return false;
		}

		const FName PluginName(PopulateContext.GetTargetGeneratedPackage()->RelativePath);

		UToolsetRegistryManifest* Manifest = nullptr;
		if (UToolsetRegistryManifest* CachedManifest = UE::ToolsetRegistry::GetOrBakeManifestForPlugin(PluginName))
		{
			Manifest = DuplicateObject<UToolsetRegistryManifest>(CachedManifest, TargetPackage, UE::ToolsetRegistry::GeneratedManifestName);
		}
		else
		{
			// The plugin's runtime toolsets were unregistered before the manifest was baked.
			// Emit an empty manifest so the cook succeeds cleanly
			UE_LOGF(LogToolsetRegistry, Warning,
				"Plugin '%ls' registered a toolset with AIRuntimeCallable tools but has no registered "
				"toolsets left to bake. Emitting an empty manifest.",
				*PluginName.ToString());

			Manifest = NewObject<UToolsetRegistryManifest>(
				TargetPackage, UE::ToolsetRegistry::GeneratedManifestName);
			Manifest->PluginName = PluginName;
		}

		// Cooked runtime resolves this by external path (UToolsetRegistry::RegisterToolsetClass
		// calls LoadObject with GetCookedManifestObjectPath), so the saved object needs RF_Public
		// to be resolvable across packages and RF_Standalone to survive GC in the cook process.
		Manifest->SetFlags(RF_Public | RF_Standalone);

		PopulateContext.ReportObjectToMove(Manifest);
		return true;
	}
};

REGISTER_COOKPACKAGE_SPLITTER(FToolsetManifestCookPackageSplitter, UToolsetManifestSeed);

#endif // WITH_EDITOR
