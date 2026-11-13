// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasSettingsVisibility.h"

#include "Misc/CommandLine.h"
#include "Misc/EngineBuildSettings.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealCanvasBridgeSettings.h"

namespace UE::UnrealCanvasBridge
{
	bool ListsAllBuildSettings()
	{
		return FEngineBuildSettings::IsInternalBuild() && !FParse::Param(FCommandLine::Get(), TEXT("UnrealCanvasPublicBuild"));
	}

	FUnrealCanvasSettingsVisibility DecideSettingsVisibility(
		bool bListAll,
		const UUnrealCanvasBridgeSettings& Settings,
		int32 NumListedVersions,
		const FString& InstallRoot)
	{
		FUnrealCanvasSettingsVisibility Visibility;
		if (bListAll)
		{
			return Visibility;
		}

		const bool bSearchesAnotherFolder = Settings.BuildsSearchPaths.ContainsByPredicate([&InstallRoot](const FString& Path)
		{
			return !FPaths::IsSamePath(Path, InstallRoot);
		});
		Visibility.bBuildSource = Settings.BuildSource != EUnrealCanvasBuildSource::LocalPaths
			|| !Settings.ArtifactoryServerUrl.IsEmpty()
			|| bSearchesAnotherFolder;

		// Another build source can list more versions once refreshed, and Refresh Versions is in this group.
		Visibility.bVersionSelection = Visibility.bBuildSource
			|| NumListedVersions > 1
			|| Settings.VersionSelectionMode != EUnrealCanvasVersionSelectionMode::Latest
			|| Settings.bShowPreviewBuilds
			|| Settings.bShowVersionToolbar;

		Visibility.bDeveloperMode = Settings.bUseDeveloperMode;
		return Visibility;
	}
}
