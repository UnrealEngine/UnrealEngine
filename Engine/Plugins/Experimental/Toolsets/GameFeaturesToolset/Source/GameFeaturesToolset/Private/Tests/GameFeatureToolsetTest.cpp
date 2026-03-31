// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetRegistry/AssetRegistryModule.h"
#include "GameFeatureAction.h"
#include "GameFeatureData.h"
#include "GameFeaturesToolset.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	const EAutomationTestFlags TestFlags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter |
		EAutomationTestFlags::CriticalPriority;

	// Returns the name of the first GFP that has a registered GameFeatureData asset in the
	// asset registry, or an empty string if none is found in this build configuration.
	// Used to guard happy-path tests that require a live GFP without triggering
	// RaiseScriptError on a miss.
	FString FindAnyRegisteredGFPName()
	{
		const TSet<FString> GFPNames(UGameFeaturesToolset::ListGameFeatures());

		IAssetRegistry& AssetRegistry =
			FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

		TArray<FAssetData> Assets;
		AssetRegistry.GetAssetsByClass(
			UGameFeatureData::StaticClass()->GetClassPathName(), Assets, /*bSearchSubClasses=*/true);

		for (const FAssetData& Asset : Assets)
		{
			TArray<FString> Parts;
			Asset.PackageName.ToString().ParseIntoArray(Parts, TEXT("/"), /*InCullEmpty=*/true);
			if (Parts.Num() > 0 && GFPNames.Contains(Parts[0]))
			{
				return Parts[0];
			}
		}
		return FString();
	}
}

BEGIN_DEFINE_SPEC(FListGameFeaturesSpec, "AI.Toolsets.GameFeatureToolset.ListGameFeatures",
	TestFlags)
END_DEFINE_SPEC(FListGameFeaturesSpec)

void FListGameFeaturesSpec::Define()
{
	It(TEXT("returns a sorted list"), [this]()
	{
		const TArray<FString> Names = UGameFeaturesToolset::ListGameFeatures();
		// Guard against a vacuous pass: this project always has at least one Game Feature Plugin.
		TestTrue(TEXT("At least one Game Feature Plugin exists"), Names.Num() > 0);
		for (int32 i = 1; i < Names.Num(); ++i)
		{
			TestTrue(TEXT("Sorted"), Names[i - 1] <= Names[i]);
		}
	});

	It(TEXT("does not include plugins without a GameFeatures dependency"), [this]()
	{
		const TArray<FString> Names = UGameFeaturesToolset::ListGameFeatures();
		// ToolsetRegistry declares no GameFeatures dependency, so must not appear.
		TestFalse(TEXT("ToolsetRegistry excluded"), Names.Contains(TEXT("ToolsetRegistry")));
		// The GameFeatures plugin itself does not declare GameFeatures as a dependency.
		TestFalse(TEXT("GameFeatures excluded"), Names.Contains(TEXT("GameFeatures")));
	});

	It(TEXT("only includes plugins that are discovered by the plugin manager"), [this]()
	{
		const TArray<FString> Names = UGameFeaturesToolset::ListGameFeatures();

		TSet<FString> DiscoveredNames;
		for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
		{
			DiscoveredNames.Add(Plugin->GetName());
		}

		for (const FString& Name : Names)
		{
			TestTrue(
				FString::Printf(TEXT("'%s' is a discovered plugin"), *Name),
				DiscoveredNames.Contains(Name));
		}
	});
}

BEGIN_DEFINE_SPEC(FFindGameFeatureDataSpec, "AI.Toolsets.GameFeatureToolset.FindGameFeatureData",
	TestFlags)
END_DEFINE_SPEC(FFindGameFeatureDataSpec)

void FFindGameFeatureDataSpec::Define()
{
	It(TEXT("returns null for an empty plugin name"), [this]()
	{
		TestNull(TEXT("Result"), UGameFeaturesToolset::FindGameFeatureData(TEXT("")));
	});

	It(TEXT("returns null for a plugin that does not exist"), [this]()
	{
		TestNull(TEXT("Result"),
			UGameFeaturesToolset::FindGameFeatureData(TEXT("DoesNotExist_AutoTest_12345")));
	});

	It(TEXT("returns null for a plugin that is not a Game Feature Plugin"), [this]()
	{
		// ToolsetRegistry is a known plugin that is never a GFP.
		TestNull(TEXT("Result"),
			UGameFeaturesToolset::FindGameFeatureData(TEXT("ToolsetRegistry")));
	});

	It(TEXT("returns a valid asset for an existing Game Feature Plugin"), [this]()
	{
		const FString PluginName = FindAnyRegisteredGFPName();
		if (PluginName.IsEmpty())
		{
			AddInfo(TEXT("No registered GameFeatureData asset has a package root matching a "
			             "known GFP name; skipping happy-path assertion."));
			return;
		}

		UGameFeatureData* Data = UGameFeaturesToolset::FindGameFeatureData(PluginName);
		TestNotNull(TEXT("Data is non-null"), Data);
	});
}

BEGIN_DEFINE_SPEC(FGetPluginNameSpec, "AI.Toolsets.GameFeatureToolset.GetPluginName", TestFlags)
END_DEFINE_SPEC(FGetPluginNameSpec)

void FGetPluginNameSpec::Define()
{
	It(TEXT("returns an empty string for a null asset"), [this]()
	{
		TestEqual(TEXT("Result"), UGameFeaturesToolset::GetPluginName(nullptr), FString());
	});

	It(TEXT("round-trips the plugin name through FindGameFeatureData"), [this]()
	{
		const FString ExpectedName = FindAnyRegisteredGFPName();
		if (ExpectedName.IsEmpty())
		{
			AddInfo(TEXT("No registered GameFeatureData asset has a package root matching a "
			             "known GFP name; skipping round-trip assertion."));
			return;
		}

		UGameFeatureData* Data = UGameFeaturesToolset::FindGameFeatureData(ExpectedName);
		if (!TestNotNull(TEXT("Data is non-null"), Data))
		{
			return;
		}

		TestEqual(TEXT("Plugin name round-trips"), UGameFeaturesToolset::GetPluginName(Data), ExpectedName);
	});
}

BEGIN_DEFINE_SPEC(FGetActionsSpec, "AI.Toolsets.GameFeatureToolset.GetActions", TestFlags)
END_DEFINE_SPEC(FGetActionsSpec)

void FGetActionsSpec::Define()
{
	It(TEXT("returns an empty array for a null asset"), [this]()
	{
		TestTrue(TEXT("Empty"), UGameFeaturesToolset::GetActions(nullptr).IsEmpty());
	});

	It(TEXT("returns an empty array for a new data asset with no actions"), [this]()
	{
		TStrongObjectPtr<UGameFeatureData> Data(
			NewObject<UGameFeatureData>(GetTransientPackage(), NAME_None, RF_Transient));

		if (!TestNotNull(TEXT("Data"), Data.Get())) return;

		TestTrue(TEXT("Empty"), UGameFeaturesToolset::GetActions(Data.Get()).IsEmpty());
	});
}

BEGIN_DEFINE_SPEC(FCreateGameFeaturePluginSpec,
	"AI.Toolsets.GameFeatureToolset.CreateGameFeaturePlugin", TestFlags)
END_DEFINE_SPEC(FCreateGameFeaturePluginSpec)

void FCreateGameFeaturePluginSpec::Define()
{
	// The end-to-end creation path (successful plugin creation, mount, and asset save) is not
	// covered by an integration test because it creates persistent filesystem and plugin-manager
	// state that is difficult to roll back cleanly in the automation framework. Input-validation
	// paths (below) are unit-tested; the happy path is covered by manual verification.

	It(TEXT("returns null for an empty plugin name"), [this]()
	{
		TestNull(TEXT("Result"),
			UGameFeaturesToolset::CreateGameFeaturePlugin(TEXT(""), TEXT("")));
	});

	It(TEXT("returns null for a plugin name containing path separators"), [this]()
	{
		TestNull(TEXT("Result"),
			UGameFeaturesToolset::CreateGameFeaturePlugin(TEXT("../../etc/passwd"), TEXT("")));
		TestNull(TEXT("Result"),
			UGameFeaturesToolset::CreateGameFeaturePlugin(TEXT("foo/bar"), TEXT("")));
	});

	It(TEXT("returns null when the plugin already exists"), [this]()
	{
		// "GameFeatures" is an engine plugin that always exists.
		TestNull(TEXT("Result"),
			UGameFeaturesToolset::CreateGameFeaturePlugin(TEXT("GameFeatures"), TEXT("")));
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
