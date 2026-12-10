// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "GameFeaturePluginOperationResult.h"
#include "GameFeaturesSubsystem.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// End-to-end coverage for the DeviceProfile dynamic-config reconcile driven by a real GameFeaturePlugin activation.
// The DeviceProfileManagerTests suite (Engine module) exercises the reconcile by simulating the config change via
// PerformDynamicConfig; this test mounts and activates an actual runtime-authored GFP so the whole
// plugin-mount -> InitializeHierarchicalPluginIniFiles -> AddPluginToAllBranches -> UpdateCVarsAfterDynamicConfig
// path is under test. Lives in the GameFeatures module because it needs UGameFeaturesSubsystem, which the Engine
// module cannot depend on.

namespace
{
	// Owned by this test so the applied value/priority is deterministic and independent of any real project cvar.
	TAutoConsoleVariable<int32> CVarDPTestGFP(TEXT("r.DPTest.GFP"), -1, TEXT("Test cvar applied by a GameFeaturePlugin-mounted device-profile fragment."), ECVF_Default);

	FString GetCVarStringValue(const TCHAR* Key)
	{
		const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Key, false);
		return CVar != nullptr ? CVar->GetString() : FString(TEXT("<missing>"));
	}
}

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FDPGFPExecuteFunction, TFunction<bool()>, Function);
bool FDPGFPExecuteFunction::Update()
{
	return Function();
}

// Waits for a shared flag to be set true by an async completion delegate. If the flag is not set within the
// timeout, it fails the test and returns true anyway: a dropped/never-invoked callback (an internal GFP failure
// path) would otherwise loop this command forever with no escape and hang the whole automation run. Returning true
// on timeout lets the remaining latent commands (including terminate/cleanup) still run. Holds the TSharedPtr so the
// flag stays alive for as long as the command is queued.
class FDPGFPWaitForTrue : public IAutomationLatentCommand
{
public:
	FDPGFPWaitForTrue(FAutomationTestBase& InTest, TSharedPtr<bool> InFlag, const TCHAR* InStepLabel, double InTimeoutSeconds = 60.0)
		: Test(InTest)
		, Flag(MoveTemp(InFlag))
		, StepLabel(InStepLabel)
		, TimeoutSeconds(InTimeoutSeconds)
	{
	}

	virtual bool Update() override
	{
		if (Flag.IsValid() && *Flag)
		{
			return true;
		}

		if (GetCurrentRunTime() >= TimeoutSeconds)
		{
			Test.AddError(FString::Printf(TEXT("Timed out after %.0fs waiting for %s; its async completion delegate never fired."), TimeoutSeconds, StepLabel));
			return true;
		}

		return false;
	}

private:
	FAutomationTestBase& Test;
	TSharedPtr<bool> Flag;
	const TCHAR* StepLabel;
	double TimeoutSeconds;
};

/**
 * Activates a runtime-authored GameFeaturePlugin whose config adds a device-profile fragment (setting r.DPTest.GFP)
 * to the currently active device profile's chain, and verifies the reconcile applies it. Deactivating the plugin
 * must remove the fragment and clean the cvar. This exercises the real GFP mount/activate/deactivate path into
 * UpdateCVarsAfterDynamicConfig under the default apply mode.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileGFPMountReconcileTest, "System.Engine.DeviceProfiles.CVarApplyMode.GFPMountReconcile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileGFPMountReconcileTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	const FString PluginName = TEXT("DPTestGFP");
	const FString PluginDir = FPaths::ProjectPluginsDir() / TEXT("GameFeatures") / PluginName;
	const FString UPluginPath = PluginDir / (PluginName + TEXT(".uplugin"));
	const FString ConfigDir = PluginDir / TEXT("Config");
	const FString DeviceProfilesIniPath = ConfigDir / (PluginName + TEXT("DeviceProfiles.ini"));

	// Clean any stale copy from an interrupted previous run, then create the plugin tree.
	if (FPaths::DirectoryExists(PluginDir))
	{
		IFileManager::Get().DeleteDirectory(*PluginDir, /*RequireExists*/ false, /*Tree*/ true);
	}
	IFileManager::Get().MakeDirectory(*ConfigDir, /*Tree*/ true);

	// Clean up the authored plugin directory if synchronous setup fails before we hand off to the latent commands.
	// On the normal path the latent commands own cleanup - the files must survive until activation reads them off
	// disk (which happens after this function's scope has already exited), so this only fires on early return.
	bool bSetupSucceeded = false;
	ON_SCOPE_EXIT
	{
		if (!bSetupSucceeded)
		{
			IFileManager::Get().DeleteDirectory(*PluginDir, /*RequireExists*/ false, /*Tree*/ true);
		}
	};

	// Content-less GFP: the Registering state synthesizes a transient GameFeatureData, and Activating still runs
	// InitializeHierarchicalPluginIniFiles (config-driven), so no .uasset is needed to reach the reconcile.
	const FString UPluginText = TEXT(R"({
	"FileVersion": 3,
	"Version": 1,
	"VersionName": "1.0",
	"FriendlyName": "DPTestGFP",
	"Description": "Runtime-authored GFP for DeviceProfile reconcile testing",
	"Category": "GFPTesting",
	"CanContainContent": false,
	"ExplicitlyLoaded": true,
	"EnabledByDefault": false,
	"Installed": false,
	"BuiltInInitialFeatureState": "Installed"
})");
	if (!TestTrue(TEXT("wrote .uplugin"), FFileHelper::SaveStringToFile(UPluginText, *UPluginPath)))
	{
		return false;
	}

	// The plugin adds a fragment (setting our test cvar) to the *currently active* device profile's chain, so the
	// activation drives the reconcile for the active DP. Reading the active name at runtime keeps this independent
	// of which platform profile the automation editor booted with.
	const FString ActiveProfileName = UDeviceProfileManager::Get().GetActiveDeviceProfileName();
	const FString DeviceProfilesIniText = FString::Printf(TEXT(
		"[%s DeviceProfile]\n"
		"+FragmentIncludes=DPTestGFPFrag\n"
		"\n"
		"[DPTestGFPFrag DeviceProfileFragment]\n"
		"+CVars=r.DPTest.GFP=42\n"), *ActiveProfileName);
	if (!TestTrue(TEXT("wrote DeviceProfiles ini"), FFileHelper::SaveStringToFile(DeviceProfilesIniText, *DeviceProfilesIniPath)))
	{
		return false;
	}

	const FString PluginURL = UGameFeaturesSubsystem::GetPluginURL_FileProtocol(IFileManager::Get().ConvertToRelativePath(*UPluginPath));

	// Precondition: the fragment is not part of the active chain yet.
	TestEqual(TEXT("before activation: test cvar at default"), GetCVarStringValue(TEXT("r.DPTest.GFP")), FString(TEXT("-1")));

	// Setup complete: from here the latent commands (ending with the terminate/cleanup command) own the plugin dir.
	bSetupSucceeded = true;

	const TSharedRef<bool> bComplete = MakeShared<bool>(false);

	// Activate the plugin (async - wait for the completion delegate), then assert the fragment cvar was applied.
	ADD_LATENT_AUTOMATION_COMMAND(FDPGFPExecuteFunction([this, bComplete, PluginURL]
	{
		*bComplete = false;
		UGameFeaturesSubsystem::Get().LoadAndActivateGameFeaturePlugin(PluginURL,
			FGameFeaturePluginLoadComplete::CreateLambda([this, bComplete](const UE::GameFeatures::FResult& Result)
			{
				*bComplete = true;
				TestFalse(FString::Printf(TEXT("activate error: %s"), *UE::GameFeatures::ToString(Result)), Result.HasError());
			}));
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FDPGFPWaitForTrue(*this, bComplete, TEXT("GFP activation")));
	ADD_LATENT_AUTOMATION_COMMAND(FDPGFPExecuteFunction([this]
	{
		TestEqual(TEXT("after GFP activation: fragment cvar applied to active DP"), GetCVarStringValue(TEXT("r.DPTest.GFP")), FString(TEXT("42")));
		return true;
	}));

	// Deactivate the plugin, then assert the fragment left the chain and its cvar was cleaned.
	ADD_LATENT_AUTOMATION_COMMAND(FDPGFPExecuteFunction([this, bComplete, PluginURL]
	{
		*bComplete = false;
		UGameFeaturesSubsystem::Get().DeactivateGameFeaturePlugin(PluginURL,
			FGameFeaturePluginDeactivateComplete::CreateLambda([this, bComplete](const UE::GameFeatures::FResult& Result)
			{
				*bComplete = true;
				TestFalse(FString::Printf(TEXT("deactivate error: %s"), *UE::GameFeatures::ToString(Result)), Result.HasError());
			}));
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FDPGFPWaitForTrue(*this, bComplete, TEXT("GFP deactivation")));
	ADD_LATENT_AUTOMATION_COMMAND(FDPGFPExecuteFunction([this]
	{
		TestEqual(TEXT("after GFP deactivation: fragment cvar cleaned"), GetCVarStringValue(TEXT("r.DPTest.GFP")), FString(TEXT("-1")));
		return true;
	}));

	// Terminate the plugin and remove the authored files.
	ADD_LATENT_AUTOMATION_COMMAND(FDPGFPExecuteFunction([bComplete, PluginURL]
	{
		*bComplete = false;
		UGameFeaturesSubsystem::Get().TerminateGameFeaturePlugin(PluginURL,
			FGameFeaturePluginTerminateComplete::CreateLambda([bComplete](const UE::GameFeatures::FResult&)
			{
				*bComplete = true;
			}));
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FDPGFPWaitForTrue(*this, bComplete, TEXT("GFP termination")));
	ADD_LATENT_AUTOMATION_COMMAND(FDPGFPExecuteFunction([PluginDir]
	{
		IFileManager::Get().DeleteDirectory(*PluginDir, /*RequireExists*/ false, /*Tree*/ true);
		IPluginManager::Get().RefreshPluginsList();
		return true;
	}));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
