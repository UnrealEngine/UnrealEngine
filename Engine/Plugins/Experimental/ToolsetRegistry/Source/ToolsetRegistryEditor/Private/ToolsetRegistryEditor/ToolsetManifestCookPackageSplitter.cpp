// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "CookPackageSplitter.h"
#include "UObject/Package.h"

#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/PluginManifestBaker.h"
#include "ToolsetRegistry/ToolsetManifestPaths.h"
#include "ToolsetRegistry/ToolsetManifestSeed.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"

/**
 * Splits UToolsetManifestSeed assets to emit a UToolsetRegistryManifest at cook time.
 *
 * A plugin that ships toolsets to cooked runtime commits an (empty) UToolsetManifestSeed .uasset
 * to its Content dir. During cook, this splitter fires for that seed, walks the plugin's script
 * modules for UToolsetDefinition subclasses, and generates a manifest sibling package that the
 * cooked runtime loads via UToolsetRegistry::RegisterToolsetClass.
 *
 * Plugins that never need cooked-runtime support just don't ship a seed asset; the splitter
 * never fires for them.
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
		// Persist the (empty) seed alongside the generated manifest so downstream cook-output
		// consumers (validation/moderation containers, headless CLI tools) can resolve
		// /<PluginName>/ToolsetManifestSeed via FPackageName::DoesPackageExist without needing
		// source content mounted.
		Manifest.bCookSaveGeneratorPackage = true;

		const FName PluginName = UE::ToolsetRegistry::GetOwningPluginName(OwnerPackage);
		if (PluginName.IsNone())
		{
			UE_LOGF(LogToolsetRegistry, Warning,
				"ToolsetManifestSeed at %ls is not under a known plugin mount point; no manifest will be generated.",
				OwnerPackage ? *OwnerPackage->GetName() : TEXT("<null>"));
			return Manifest;
		}

		FGeneratedPackage GeneratedPackage;
		GeneratedPackage.RelativePath = UE::ToolsetRegistry::GeneratedManifestName;
		GeneratedPackage.SetCreateAsMap(false);
		Manifest.GeneratedPackages.Add(MoveTemp(GeneratedPackage));

		return Manifest;
	}

	virtual bool PopulateGeneratedPackage(FPopulateContext& PopulateContext) override
	{
		UPackage* TargetPackage = PopulateContext.GetTargetPackage();
		if (!TargetPackage)
		{
			return false;
		}

		const FName PluginName = UE::ToolsetRegistry::GetOwningPluginName(PopulateContext.GetOwnerPackage());
		if (PluginName.IsNone())
		{
			const UPackage* OwnerPackage = PopulateContext.GetOwnerPackage();
			UE_LOGF(LogToolsetRegistry, Error,
				"ToolsetManifestSeed at %ls is not under a known plugin mount point; "
				"cannot populate cooked toolset manifest.",
				OwnerPackage ? *OwnerPackage->GetName() : TEXT("<null>"));
			return false;
		}

		UToolsetRegistryManifest* Manifest = nullptr;
		if (UToolsetRegistryManifest* CachedManifest = UE::ToolsetRegistry::GetOrBakeManifestForPlugin(PluginName))
		{
			Manifest = DuplicateObject<UToolsetRegistryManifest>(CachedManifest, TargetPackage, UE::ToolsetRegistry::GeneratedManifestName);
		}
		else
		{
			// Plugin opted into cooked-runtime support and committed a seed, but registered no valid toolsets during this cook.
			// Emit an empty manifest so the cook succeeds cleanly
			UE_LOGF(LogToolsetRegistry, Warning,
				"Plugin '%ls' opted into cooked-runtime toolset support but registered no valid "
				"toolsets. Emitting an empty manifest. If this plugin no longer ships runtime "
				"toolsets, remove the EnableCookedRuntimeSupport call and delete the "
				"ToolsetManifestSeed asset from source control.",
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
