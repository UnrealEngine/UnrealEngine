// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "UObject/UObjectGlobals.h"
#include "UnrealCanvasBridgeSettings.h"
#include "UnrealCanvasSettingsVisibility.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealCanvasSettingsVisibilityTest,
	"UnrealCanvas.Settings.Visibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealCanvasSettingsVisibilityTest::RunTest(const FString& Parameters)
{
	using UE::UnrealCanvasBridge::DecideSettingsVisibility;
	using UE::UnrealCanvasBridge::FUnrealCanvasSettingsVisibility;

	const FString InstallRoot = TEXT("C:/Canvas/Builds");

	// One build in the install folder, whatever this machine's own settings hold.
	auto MakeSingleBuildSettings = [&InstallRoot]()
	{
		UUnrealCanvasBridgeSettings* Settings = NewObject<UUnrealCanvasBridgeSettings>();
		Settings->VersionSelectionMode = EUnrealCanvasVersionSelectionMode::Latest;
		Settings->bShowPreviewBuilds = false;
		Settings->bShowVersionToolbar = false;
		Settings->BuildSource = EUnrealCanvasBuildSource::LocalPaths;
		Settings->ArtifactoryServerUrl.Empty();
		Settings->BuildsSearchPaths = { InstallRoot };
		Settings->bUseDeveloperMode = false;
		return Settings;
	};

	auto TestGroups = [this](
		const TCHAR* What,
		const FUnrealCanvasSettingsVisibility& Actual,
		bool bVersionSelection,
		bool bBuildSource,
		bool bDeveloperMode)
	{
		TestEqual(*FString::Printf(TEXT("%s: version selection"), What), Actual.bVersionSelection, bVersionSelection);
		TestEqual(*FString::Printf(TEXT("%s: build source"), What), Actual.bBuildSource, bBuildSource);
		TestEqual(*FString::Printf(TEXT("%s: developer mode"), What), Actual.bDeveloperMode, bDeveloperMode);
	};

	UUnrealCanvasBridgeSettings* Settings = MakeSingleBuildSettings();
	TestGroups(TEXT("list all"), DecideSettingsVisibility(/*bListAll=*/true, *Settings, 1, InstallRoot), true, true, true);
	TestGroups(TEXT("one build"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 1, InstallRoot), false, false, false);
	TestGroups(TEXT("no build yet"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 0, InstallRoot), false, false, false);
	TestGroups(TEXT("two versions"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 2, InstallRoot), true, false, false);

	Settings->BuildsSearchPaths = { InstallRoot.Replace(TEXT("/"), TEXT("\\")) };
	TestGroups(TEXT("install folder, other separators"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 1, InstallRoot), false, false, false);
	Settings->BuildsSearchPaths.Empty();
	TestGroups(TEXT("empty folder list"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 1, InstallRoot), false, false, false);

	Settings = MakeSingleBuildSettings();
	Settings->VersionSelectionMode = EUnrealCanvasVersionSelectionMode::Pinned;
	TestGroups(TEXT("pinned"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 1, InstallRoot), true, false, false);

	Settings = MakeSingleBuildSettings();
	Settings->bShowPreviewBuilds = true;
	TestGroups(TEXT("preview builds"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 1, InstallRoot), true, false, false);

	Settings = MakeSingleBuildSettings();
	Settings->bShowVersionToolbar = true;
	TestGroups(TEXT("version toolbar"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 1, InstallRoot), true, false, false);

	// A build source that is set lists version selection too, where Refresh Versions is.
	Settings = MakeSingleBuildSettings();
	Settings->BuildSource = EUnrealCanvasBuildSource::Artifactory;
	TestGroups(TEXT("build server chosen"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 1, InstallRoot), true, true, false);

	Settings = MakeSingleBuildSettings();
	Settings->ArtifactoryServerUrl = TEXT("https://example.invalid/builds");
	TestGroups(TEXT("build server URL"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 1, InstallRoot), true, true, false);

	Settings = MakeSingleBuildSettings();
	Settings->BuildsSearchPaths.Add(TEXT("D:/Shared/Builds"));
	TestGroups(TEXT("another builds folder"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 1, InstallRoot), true, true, false);

	Settings = MakeSingleBuildSettings();
	Settings->bUseDeveloperMode = true;
	TestGroups(TEXT("developer mode"), DecideSettingsVisibility(/*bListAll=*/false, *Settings, 1, InstallRoot), false, false, true);

	return true;
}

#endif // WITH_AUTOMATION_TESTS
