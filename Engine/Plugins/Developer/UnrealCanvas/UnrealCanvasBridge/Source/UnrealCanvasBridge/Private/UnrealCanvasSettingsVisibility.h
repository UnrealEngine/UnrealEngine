// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

class UUnrealCanvasBridgeSettings;

namespace UE::UnrealCanvasBridge
{
	/** Which groups of build settings the Unreal Canvas Bridge settings page lists. */
	struct FUnrealCanvasSettingsVisibility
	{
		/** Version Selection Mode, Pinned Version, Refresh Versions, Show Preview and Unreleased Builds,
		 *  Show Version Toolbar in Panel. */
		bool bVersionSelection = true;

		/** Build Source, Artifactory Server URL, Builds Search Paths. */
		bool bBuildSource = true;

		/** Use Developer Mode, Developer Mode URL. */
		bool bDeveloperMode = true;
	};

	/**
	 * True on an internal engine build, whose settings page lists every build setting. Any other engine
	 * runs the one build its plugin ships, so its page lists a group only when DecideSettingsVisibility
	 * finds a choice in it.
	 *
	 * -UnrealCanvasPublicBuild makes an internal build answer false, to check the page other engines get.
	 */
	bool ListsAllBuildSettings();

	/**
	 * Decide which groups of build settings the settings page lists. Pure.
	 *
	 * With bListAll false, a group is listed only when it holds a choice: more than one version to pick
	 * from, or a setting that already departs from one build in the install folder, which has to stay
	 * reachable to be changed back.
	 *
	 * @param bListAll            ListsAllBuildSettings().
	 * @param Settings            The settings as loaded.
	 * @param NumListedVersions   How many versions the pinned-version dropdown offers.
	 * @param InstallRoot         GetInstallRoot(), the builds folder that is always searched.
	 */
	FUnrealCanvasSettingsVisibility DecideSettingsVisibility(
		bool bListAll,
		const UUnrealCanvasBridgeSettings& Settings,
		int32 NumListedVersions,
		const FString& InstallRoot);
}
