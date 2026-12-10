// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"

#include "GameFeaturePluginOperationResult.h"
#include "GameFeaturePluginStateMachine.h"
#include "GameFeaturesSubsystem.h"
#include "GameFeatureTypes.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Tests/GameFeaturePluginTestHelper.h"

using namespace UE::GameFeatures::Testing;

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FWaitForTrue, bool*, bVariableToWaitFor);
bool FWaitForTrue::Update()
{
    return *bVariableToWaitFor;
}

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FExecuteFunction, TFunction<bool()>, Function);
bool FExecuteFunction::Update()
{
	return Function();
}

EGameFeaturePluginState ConvertTargetStateToPluginState(const EGameFeatureTargetState TargetState)
{
	switch (TargetState)
	{
		case EGameFeatureTargetState::Installed:
			return EGameFeaturePluginState::Installed;
		case EGameFeatureTargetState::Registered:
			return EGameFeaturePluginState::Registered;
		case EGameFeatureTargetState::Loaded:
			return EGameFeaturePluginState::Loaded;
		case EGameFeatureTargetState::Active:
			return EGameFeaturePluginState::Active;
		default:
			break;
	}

	return EGameFeaturePluginState::MAX;
}

class FTestGameFeaturePluginBase : public FAutomationTestBase
{
public:
	FTestGameFeaturePluginBase(const FString& InName, const bool bInComplexTask)
		: FAutomationTestBase(InName, bInComplexTask)
	{
	}

	~FTestGameFeaturePluginBase()
	{
	}

	bool IsPluginInPluginStateRange(const FGameFeaturePluginStateRange PluginStateRange, const FString& PluginURL)
	{
		EGameFeaturePluginState CurrentPluginState = UGameFeaturesSubsystem::Get().GetPluginState(PluginURL);

		return PluginStateRange.Contains(CurrentPluginState);
	}

	void LatentTestPluginState(const EGameFeatureTargetState PluginTargetState, const FString& PluginURL)
	{
		LatentTestPluginState(FGameFeaturePluginStateRange(ConvertTargetStateToPluginState(PluginTargetState)), PluginURL);
	}

	void LatentTestPluginState(const FGameFeaturePluginStateRange PluginStateRange, const FString& PluginURL)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FExecuteFunction([this, PluginStateRange, PluginURL]
		{
			TestTrue(FString::Printf(TEXT("Plugin %s in %s state, expected plugin state in range (%s, %s)"),
				*PluginURL, *UE::GameFeatures::ToString(UGameFeaturesSubsystem::Get().GetPluginState(PluginURL)), *UE::GameFeatures::ToString(PluginStateRange.MinState), *UE::GameFeatures::ToString(PluginStateRange.MaxState)),
				IsPluginInPluginStateRange(PluginStateRange, PluginURL));

			return true;
		}));
	}

	void LatentTestTransitionGFP(const EGameFeatureTargetState TargetState, const FString& PluginURL)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FExecuteFunction([this, TargetState, PluginURL]
		{
			*bAsyncCommandComplete = false;

			UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(PluginURL, TargetState,
				FGameFeaturePluginChangeStateComplete::CreateLambda([this, TargetState, PluginURL](const UE::GameFeatures::FResult& Result)
				{
					*bAsyncCommandComplete = true;
					TestFalse(FString::Printf(TEXT("Failed to transition to %s: error: %s"), *LexToString(TargetState), *UE::GameFeatures::ToString(Result)),
						Result.HasError());
				}
			));

			return true;
		}));

		ADD_LATENT_AUTOMATION_COMMAND(FWaitForTrue(&*bAsyncCommandComplete));

		LatentTestPluginState(TargetState, PluginURL);
	}

	void LatentCheckInitialPluginState()
	{
		// Check we are somewhere between uninited, and uninstalled for the first time we check this and after we restore the plugin state
		// depending on the initial state as well as deactivating/terminating the plugin we should be in the Terminal or UnknownStatus node
		LatentTestPluginState(FGameFeaturePluginStateRange(EGameFeaturePluginState::Uninitialized, EGameFeaturePluginState::Uninstalled), GFPFileURL);
	}

	void LatentRestorePluginState()
	{
		ADD_LATENT_AUTOMATION_COMMAND(FExecuteFunction([this]
		{
			*bAsyncCommandComplete = false;

			// We are in an uninstalled/terminal/not setup state. Dont try to Deactivate/Terminate when we are not Activated/Installed
			if (IsPluginInPluginStateRange(FGameFeaturePluginStateRange(EGameFeaturePluginState::Uninitialized, EGameFeaturePluginState::Uninstalled), GFPFileURL))
			{
				*bAsyncCommandComplete = true;
				return true;
			}

			UGameFeaturesSubsystem::Get().DeactivateGameFeaturePlugin(GFPFileURL,
				FGameFeaturePluginReleaseComplete::CreateLambda([this](const UE::GameFeatures::FResult& Result)
				{
					*bAsyncCommandComplete = true;
					TestFalse(FString::Printf(TEXT("Failed to deactivate plugin, error: %s"), *UE::GameFeatures::ToString(Result)),
						Result.HasError());
				}
			));

			return true;
		}));
		ADD_LATENT_AUTOMATION_COMMAND(FWaitForTrue(&*bAsyncCommandComplete));

		ADD_LATENT_AUTOMATION_COMMAND(FExecuteFunction([this]
		{
			*bAsyncCommandComplete = false;

			// We are in an uninstalled/terminal/not setup state. Dont try to Deactivate/Terminate when we are not Activated/Installed
			if (IsPluginInPluginStateRange(FGameFeaturePluginStateRange(EGameFeaturePluginState::Uninitialized, EGameFeaturePluginState::Uninstalled), GFPFileURL))
			{
				*bAsyncCommandComplete = true;
				return true;
			}

			UGameFeaturesSubsystem::Get().TerminateGameFeaturePlugin(GFPFileURL,
				FGameFeaturePluginReleaseComplete::CreateLambda([this](const UE::GameFeatures::FResult& Result)
				{
					*bAsyncCommandComplete = true;
					TestFalse(FString::Printf(TEXT("Failed to terminate plugin, error: %s"), *UE::GameFeatures::ToString(Result)),
						Result.HasError());
				}
			));

			return true;
		}));
		ADD_LATENT_AUTOMATION_COMMAND(FWaitForTrue(&*bAsyncCommandComplete));
	}

	// For now hard-coded into EngineTest area but can always be adjusted later
	const FString GFPPluginPath = TEXT("../../../EngineTest/Plugins/GameFeatures/GameFeatureEngineTestC/GameFeatureEngineTestC.uplugin");
	const FString GFPFileURL = FString(TEXT("file:")) + GFPPluginPath;
	TSharedRef<bool> bAsyncCommandComplete = MakeShared<bool>(false);
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameFeatureSubsystemTestChangeState, FTestGameFeaturePluginBase, "GameFeaturePlugin.Subsystem.ChangeTargetState", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
bool FGameFeatureSubsystemTestChangeState::RunTest(const FString& Parameters)
{
	// Ensure if the test was canceled we restore the plugin back to an deactivated/terminated state
	LatentRestorePluginState();
	LatentCheckInitialPluginState();
	ON_SCOPE_EXIT
	{
		LatentRestorePluginState();
	};

	LatentTestTransitionGFP(EGameFeatureTargetState::Installed, GFPFileURL);
	LatentTestTransitionGFP(EGameFeatureTargetState::Registered, GFPFileURL);
	LatentTestTransitionGFP(EGameFeatureTargetState::Loaded, GFPFileURL);
	LatentTestTransitionGFP(EGameFeatureTargetState::Active, GFPFileURL);

    return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameFeatureSubsystemTestUninstall, FTestGameFeaturePluginBase, "GameFeaturePlugin.Subsystem.FilePluginProtocol", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
bool FGameFeatureSubsystemTestUninstall::RunTest(const FString& Parameters)
{
	// Ensure if the test was canceled we restore the plugin back to an deactivated/terminated state
	LatentRestorePluginState();
	LatentCheckInitialPluginState();
	ON_SCOPE_EXIT
	{
		LatentRestorePluginState();
	};

	// Get us into an installed state so we can query info about the GFP
	LatentTestTransitionGFP(EGameFeatureTargetState::Installed, GFPFileURL);

	ADD_LATENT_AUTOMATION_COMMAND(FExecuteFunction([this]
	{
		EGameFeaturePluginProtocol FilePluginProtocol = UGameFeaturesSubsystem::Get().GetPluginURLProtocol(GFPFileURL);
		if (!TestEqual(FString::Printf(TEXT("Expected PluginProtocol to be File but was %i"), (int)FilePluginProtocol),
				FilePluginProtocol, EGameFeaturePluginProtocol::File))
		{
			return true;
		}

		if (!TestTrue(TEXT("Expected PluginProtocol to be File but was not"),
				UGameFeaturesSubsystem::Get().IsPluginURLProtocol(GFPFileURL, EGameFeaturePluginProtocol::File)))
		{
			return true;
		}

		EGameFeaturePluginProtocol PluginProtocol;
		FStringView PluginPath;
		if (!TestTrue(TEXT("Failed to parse plugin URL"),
				UGameFeaturesSubsystem::Get().ParsePluginURL(GFPFileURL, &PluginProtocol, &PluginPath)))
		{
			return true;
		}

		if (!TestEqual(FString::Printf(TEXT("Expected PluginProtocol to be File but was %i"), (int)PluginProtocol),
				PluginProtocol, EGameFeaturePluginProtocol::File))
		{
			return true;
		}

		if (!TestEqual(FString::Printf(TEXT("Expected parsed PluginPath %s to equal %s"), PluginPath.GetData(), *GFPPluginPath),
			PluginPath, GFPPluginPath))
		{
			return true;
		}

		return true;
	}));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameFeatureSubsystemTestGetGameFeatureData, FTestGameFeaturePluginBase, "GameFeaturePlugin.Subsystem.GetGameFeatureData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
bool FGameFeatureSubsystemTestGetGameFeatureData::RunTest(const FString& Parameters)
{
	// Ensure if the test was canceled we restore the plugin back to an deactivated/terminated state
	LatentRestorePluginState();
	LatentCheckInitialPluginState();
	ON_SCOPE_EXIT
	{
		LatentRestorePluginState();
	};

	LatentTestTransitionGFP(EGameFeatureTargetState::Installed, GFPFileURL);

	ADD_LATENT_AUTOMATION_COMMAND(FExecuteFunction([this]
	{
		const UGameFeatureData* GameFeatureData = UGameFeaturesSubsystem::Get().GetGameFeatureDataForRegisteredPluginByURL(GFPFileURL);
		TestNull(TEXT("GameFeatureData is not NULL, GFP is only in the Installed state and should not have any GameFeatureData"), GameFeatureData);

		return true;
	}));

	LatentTestTransitionGFP(EGameFeatureTargetState::Registered, GFPFileURL);

	ADD_LATENT_AUTOMATION_COMMAND(FExecuteFunction([this]
	{
		const UGameFeatureData* GameFeatureData = UGameFeaturesSubsystem::Get().GetGameFeatureDataForRegisteredPluginByURL(GFPFileURL);
		TestNotNull(TEXT("GameFeatureData is NULL, but the GFP should have a valid GameFeatureData"), GameFeatureData);

		return true;
	}));

	LatentTestTransitionGFP(EGameFeatureTargetState::Active, GFPFileURL);

	ADD_LATENT_AUTOMATION_COMMAND(FExecuteFunction([this]
	{
		const UGameFeatureData* GameFeatureData = UGameFeaturesSubsystem::Get().GetGameFeatureDataForActivePluginByURL(GFPFileURL);
		TestNotNull(TEXT("GameFeatureData is NULL, but the GFP should have a valid GameFeatureData"), GameFeatureData);

		return true;
	}));

	return true;
}

// This test is testing that non-compiled in plugins do not get marked as built in once they are loaded through external APIs
// To see the test fail set GameFeaturePlugin.TrimNonStartupEnabledPlugins=false, which will go back to the old way the plugin system would handle new plugins not set as built in
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameFeatureSubsystemTestNonBuiltinPluginDoesntConvertToBuiltinPlugin, FTestGameFeaturePluginBase, "GameFeaturePlugin.Subsystem.NonBuiltinPluginDoesntConvertToBuiltinPlugin", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
bool FGameFeatureSubsystemTestNonBuiltinPluginDoesntConvertToBuiltinPlugin::RunTest(const FString& Parameters)
{
	// Ensure if the test was canceled we restore the plugin back to an deactivated/terminated state
	LatentRestorePluginState();
	LatentCheckInitialPluginState();
	ON_SCOPE_EXIT
	{
		LatentRestorePluginState();
	};

	LatentTestTransitionGFP(EGameFeatureTargetState::Installed, GFPFileURL);
	LatentTestTransitionGFP(EGameFeatureTargetState::Registered, GFPFileURL);

	// Test we get to registered, installed -> mounted which will get our plugin in the enabled/mounted state
	ADD_LATENT_AUTOMATION_COMMAND(FExecuteFunction([this]
	{
		TestFalse(FString::Printf(TEXT("WasGameFeaturePluginLoadedAsBuiltIn on GFP %s to be false but was true"), *GFPFileURL),
			UGameFeaturesSubsystem::Get().WasGameFeaturePluginLoadedAsBuiltIn(GFPFileURL));
		return true;
	}));

	ADD_LATENT_AUTOMATION_COMMAND(FExecuteFunction([this]
	{
		*bAsyncCommandComplete = false;

		auto AdditionalFilter = [&](const FString& PluginFilename, const FGameFeaturePluginDetails& PluginDetails, FBuiltInGameFeaturePluginBehaviorOptions& OutOptions) -> bool
		{
			return true;
		};

		UGameFeaturesSubsystem::Get().LoadBuiltInGameFeaturePlugins(AdditionalFilter,
			FBuiltInGameFeaturePluginsLoaded::CreateLambda([this](const TMap<FString, UE::GameFeatures::FResult>& Results)
			{
				*bAsyncCommandComplete = true;
				for (const TPair<FString, UE::GameFeatures::FResult>& Result : Results)
				{
					TestFalse(FString::Printf(TEXT("Failed to LoadBuiltInGameFeaturePlugins on %s error: %s"), *Result.Get<0>(), *UE::GameFeatures::ToString(Result.Get<1>())),
						Result.Get<1>().HasError());
				}
			}
		));

		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FWaitForTrue(&*bAsyncCommandComplete));

	ADD_LATENT_AUTOMATION_COMMAND(FExecuteFunction([this]
	{
		TestFalse(FString::Printf(TEXT("WasGameFeaturePluginLoadedAsBuiltIn on GFP %s to be false but was true"), *GFPFileURL),
			UGameFeaturesSubsystem::Get().WasGameFeaturePluginLoadedAsBuiltIn(GFPFileURL));
		return true;
	}));

	return true;
}


/**
 * This is a test that will fail currently:
 *   Create GFPs A -> C, D and B -> C, D then activate A and B
 *   move B to registered causing C, D to transition to Loaded (since they are ShouldActive)
 *     expect:
 *       C, D to stay active since A is still active and depends on that
 *     result:
 *       C, D become deactiving/loaded since B we downgraded to registered, which deactivates its depends
 *
 *   TODO this is simply testing our CreatePlugin logic for now, Leaving on even though it doesnt test the failure at the bottom!
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameFeatureSubsystemTestCreatePlugin, FTestGameFeaturePluginBase, "GameFeaturePlugin.Subsystem.DeactivatePreventsDependsDowngradeIfRefCount", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
bool FGameFeatureSubsystemTestCreatePlugin::RunTest(const FString& Parameters)
{
	FGameFeatureProperties PropertiesA;
	PropertiesA.PluginName = TEXT("TestingA");
	PropertiesA.BuiltinAutoState = EGameFeatureTargetState::Installed;
	PropertiesA.Depends = { FGameFeatureDependsProperties{ TEXT("TestingD"), EShouldActivate::Yes }, FGameFeatureDependsProperties{ TEXT("TestingC"), EShouldActivate::Yes } };

	FString PluginAURL;
	CreateGameFeaturePlugin(PropertiesA, PluginAURL);

	FGameFeatureProperties PropertiesB;
	PropertiesB.PluginName = TEXT("TestingB");
	PropertiesB.BuiltinAutoState = EGameFeatureTargetState::Installed;
	PropertiesB.Depends = { FGameFeatureDependsProperties{ TEXT("TestingD"), EShouldActivate::Yes }, FGameFeatureDependsProperties{ TEXT("TestingC"), EShouldActivate::Yes } };

	FString PluginBURL;
	CreateGameFeaturePlugin(PropertiesB, PluginBURL);

	FGameFeatureProperties PropertiesC;
	PropertiesC.PluginName = TEXT("TestingC");
	PropertiesC.BuiltinAutoState = EGameFeatureTargetState::Installed;

	FString PluginCURL;
	CreateGameFeaturePlugin(PropertiesC, PluginCURL);

	FGameFeatureProperties PropertiesD;
	PropertiesD.PluginName = TEXT("TestingD");
	PropertiesD.BuiltinAutoState = EGameFeatureTargetState::Installed;

	FString PluginDURL;
	CreateGameFeaturePlugin(PropertiesD, PluginDURL);

	// make sure they are all installed
	LatentTestTransitionGFP(EGameFeatureTargetState::Installed, PluginCURL);
	LatentTestTransitionGFP(EGameFeatureTargetState::Installed, PluginDURL);
	LatentTestTransitionGFP(EGameFeatureTargetState::Installed, PluginAURL);
	LatentTestTransitionGFP(EGameFeatureTargetState::Installed, PluginBURL);

	// register A, and B which will pull in C, D to registered
	LatentTestTransitionGFP(EGameFeatureTargetState::Registered, PluginAURL);
	LatentTestTransitionGFP(EGameFeatureTargetState::Registered, PluginBURL);
	LatentTestPluginState(EGameFeatureTargetState::Registered, PluginCURL);
	LatentTestPluginState(EGameFeatureTargetState::Registered, PluginDURL);

	// activate A, and B which will pull in C, D to active
	LatentTestTransitionGFP(EGameFeatureTargetState::Active, PluginAURL);
	LatentTestTransitionGFP(EGameFeatureTargetState::Active, PluginBURL);
	LatentTestPluginState(EGameFeatureTargetState::Active, PluginCURL);
	LatentTestPluginState(EGameFeatureTargetState::Active, PluginDURL);

	// drop A to registered, which currently drops C, D to Loaded which is a bug
	LatentTestTransitionGFP(EGameFeatureTargetState::Registered, PluginAURL);

	/* TODO remove this once we have ref counting working, and stop deactiving C and D here
	LatentTestPluginState(EGameFeaturePluginState::Active, PluginCURL);
	LatentTestPluginState(EGameFeaturePluginState::Active, PluginDURL);
	*/

	return true;
}

/**
 * BuildActivateDependencyAutoStateOverrides:
 *   Parent (Active) -> Child (Loaded, Activate=true)
 *     expect: override map contains Child -> Active, Parent absent.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameFeatureSubsystemTest_ActivateDependencyOverride, FTestGameFeaturePluginBase, "GameFeaturePlugin.Subsystem.ActivateDependencyOverride", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
bool FGameFeatureSubsystemTest_ActivateDependencyOverride::RunTest(const FString& Parameters)
{
	// Always clean up on-disk synthetic plugin dirs and refresh IPluginManager so registrations are dropped,
	// even on early-return error paths. Set up before any state mutation so partial-failure cases also clean up.
	ON_SCOPE_EXIT
	{
		const FString GFPDir = FPaths::ProjectPluginsDir() / TEXT("GameFeatures");
		IFileManager& FM = IFileManager::Get();
		FM.DeleteDirectory(*(GFPDir / TEXT("GFPTestSingleRoot")), /*bRequireExists*/ false, /*Tree*/ true);
		FM.DeleteDirectory(*(GFPDir / TEXT("GFPTestSingleDep")),  /*bRequireExists*/ false, /*Tree*/ true);
		IPluginManager::Get().RefreshPluginsList();
	};

	FGameFeatureProperties ChildProperties;
	ChildProperties.PluginName = TEXT("GFPTestSingleDep");
	ChildProperties.BuiltinAutoState = EGameFeatureTargetState::Loaded;
	FString ChildURL;
	if (!CreateGameFeaturePlugin(ChildProperties, ChildURL))
	{
		AddError(TEXT("Failed to create child synthetic GFP"));
		return true;
	}

	FGameFeatureProperties ParentProperties;
	ParentProperties.PluginName = TEXT("GFPTestSingleRoot");
	ParentProperties.BuiltinAutoState = EGameFeatureTargetState::Active;
	ParentProperties.Depends = { FGameFeatureDependsProperties{ TEXT("GFPTestSingleDep"), EShouldActivate::Yes } };
	FString ParentURL;
	if (!CreateGameFeaturePlugin(ParentProperties, ParentURL))
	{
		AddError(TEXT("Failed to create parent synthetic GFP"));
		return true;
	}

	IPluginManager& PM = IPluginManager::Get();
	PM.AddToPluginsList(FPaths::ProjectPluginsDir() / TEXT("GameFeatures") / TEXT("GFPTestSingleRoot") / TEXT("GFPTestSingleRoot.uplugin"));
	PM.AddToPluginsList(FPaths::ProjectPluginsDir() / TEXT("GameFeatures") / TEXT("GFPTestSingleDep") / TEXT("GFPTestSingleDep.uplugin"));
	PM.RefreshPluginsList();

	TSharedPtr<IPlugin> ParentPlugin = PM.FindPlugin(TEXT("GFPTestSingleRoot"));
	TSharedPtr<IPlugin> ChildPlugin = PM.FindPlugin(TEXT("GFPTestSingleDep"));
	if (!TestNotNull(TEXT("Parent plugin not registered with IPluginManager"), ParentPlugin.Get()) ||
		!TestNotNull(TEXT("Child plugin not registered with IPluginManager"), ChildPlugin.Get()))
	{
		return true;
	}

	TArray<TSharedRef<IPlugin>> Plugins;
	Plugins.Add(ParentPlugin.ToSharedRef());
	Plugins.Add(ChildPlugin.ToSharedRef());

	TMap<FString, EBuiltInAutoState> Overrides;
	UGameFeaturesSubsystem::Get().BuildActivateDependencyAutoStateOverrides(Plugins, Overrides);

	// Child must be lifted to Active because the default-Active Parent activates it via dep.
	const EBuiltInAutoState* ChildOverride = Overrides.Find(TEXT("GFPTestSingleDep"));
	TestNotNull(TEXT("Child must have an auto-state override entry"), ChildOverride);
	if (ChildOverride)
	{
		TestEqual(TEXT("Child auto-state override must be Active"), *ChildOverride, EBuiltInAutoState::Active);
	}

	// Parent is the activator, not the target. It must NOT have an entry.
	TestFalse(TEXT("Parent must NOT appear in the override map"), Overrides.Contains(TEXT("GFPTestSingleRoot")));

	return true;
}

/**
 * BuildActivateDependencyAutoStateOverrides transitive closure:
 *   Root (Active) -> Mid (Loaded, Activate=true on Leaf) -> Leaf (Loaded)
 *     expect: override map contains both Mid -> Active and Leaf -> Active, Root absent.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameFeatureSubsystemTest_ActivateDependencyOverrideTransitive, FTestGameFeaturePluginBase, "GameFeaturePlugin.Subsystem.ActivateDependencyOverrideTransitive", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
bool FGameFeatureSubsystemTest_ActivateDependencyOverrideTransitive::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT
	{
		const FString GFPDir = FPaths::ProjectPluginsDir() / TEXT("GameFeatures");
		IFileManager& FM = IFileManager::Get();
		FM.DeleteDirectory(*(GFPDir / TEXT("GFPTestChainLeaf")), /*bRequireExists*/ false, /*Tree*/ true);
		FM.DeleteDirectory(*(GFPDir / TEXT("GFPTestChainMid")),  /*bRequireExists*/ false, /*Tree*/ true);
		FM.DeleteDirectory(*(GFPDir / TEXT("GFPTestChainRoot")), /*bRequireExists*/ false, /*Tree*/ true);
		IPluginManager::Get().RefreshPluginsList();
	};

	FGameFeatureProperties LeafProperties;
	LeafProperties.PluginName = TEXT("GFPTestChainLeaf");
	LeafProperties.BuiltinAutoState = EGameFeatureTargetState::Loaded;
	FString LeafURL;
	if (!CreateGameFeaturePlugin(LeafProperties, LeafURL))
	{
		AddError(TEXT("Failed to create leaf synthetic GFP"));
		return true;
	}

	FGameFeatureProperties MidProperties;
	MidProperties.PluginName = TEXT("GFPTestChainMid");
	MidProperties.BuiltinAutoState = EGameFeatureTargetState::Loaded;
	MidProperties.Depends = { FGameFeatureDependsProperties{ TEXT("GFPTestChainLeaf"), EShouldActivate::Yes } };
	FString MidURL;
	if (!CreateGameFeaturePlugin(MidProperties, MidURL))
	{
		AddError(TEXT("Failed to create mid synthetic GFP"));
		return true;
	}

	FGameFeatureProperties RootProperties;
	RootProperties.PluginName = TEXT("GFPTestChainRoot");
	RootProperties.BuiltinAutoState = EGameFeatureTargetState::Active;
	RootProperties.Depends = { FGameFeatureDependsProperties{ TEXT("GFPTestChainMid"), EShouldActivate::Yes } };
	FString RootURL;
	if (!CreateGameFeaturePlugin(RootProperties, RootURL))
	{
		AddError(TEXT("Failed to create root synthetic GFP"));
		return true;
	}

	IPluginManager& PM = IPluginManager::Get();
	const FString GFPDir = FPaths::ProjectPluginsDir() / TEXT("GameFeatures");
	PM.AddToPluginsList(GFPDir / TEXT("GFPTestChainRoot") / TEXT("GFPTestChainRoot.uplugin"));
	PM.AddToPluginsList(GFPDir / TEXT("GFPTestChainMid")  / TEXT("GFPTestChainMid.uplugin"));
	PM.AddToPluginsList(GFPDir / TEXT("GFPTestChainLeaf") / TEXT("GFPTestChainLeaf.uplugin"));
	PM.RefreshPluginsList();

	TSharedPtr<IPlugin> RootPlugin = PM.FindPlugin(TEXT("GFPTestChainRoot"));
	TSharedPtr<IPlugin> MidPlugin  = PM.FindPlugin(TEXT("GFPTestChainMid"));
	TSharedPtr<IPlugin> LeafPlugin = PM.FindPlugin(TEXT("GFPTestChainLeaf"));
	if (!TestNotNull(TEXT("Root plugin not registered with IPluginManager"), RootPlugin.Get()) ||
		!TestNotNull(TEXT("Mid plugin not registered with IPluginManager"),  MidPlugin.Get())  ||
		!TestNotNull(TEXT("Leaf plugin not registered with IPluginManager"), LeafPlugin.Get()))
	{
		return true;
	}

	TArray<TSharedRef<IPlugin>> Plugins;
	Plugins.Add(RootPlugin.ToSharedRef());
	Plugins.Add(MidPlugin.ToSharedRef());
	Plugins.Add(LeafPlugin.ToSharedRef());

	TMap<FString, EBuiltInAutoState> Overrides;
	UGameFeaturesSubsystem::Get().BuildActivateDependencyAutoStateOverrides(Plugins, Overrides);

	// Direct dep of the Active root.
	if (const EBuiltInAutoState* MidOverride = Overrides.Find(TEXT("GFPTestChainMid")))
	{
		TestEqual(TEXT("Mid auto-state override must be Active"), *MidOverride, EBuiltInAutoState::Active);
	}
	else
	{
		AddError(TEXT("Mid must have an auto-state override entry"));
	}

	// Transitive dep two levels deep. This is the case the simpler one-level walk missed.
	if (const EBuiltInAutoState* LeafOverride = Overrides.Find(TEXT("GFPTestChainLeaf")))
	{
		TestEqual(TEXT("Leaf auto-state override must be Active"), *LeafOverride, EBuiltInAutoState::Active);
	}
	else
	{
		AddError(TEXT("Leaf must have an auto-state override entry (transitive activation)"));
	}

	// Root is the Active source, not a target.
	TestFalse(TEXT("Root must NOT appear in the override map"), Overrides.Contains(TEXT("GFPTestChainRoot")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
