// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class SDockTab;
class SWidget;
struct FFilterBarSettings;

/**
 * The Event Collection Editor's Content Browser tab: a Content Browser in the editor's left sidebar, beside Variables
 * and References, from which assets drag onto action rows and cards.
 *
 * The browser starts in List view until the user picks another view type, which it saves.
 *
 * On its first open the browser shows only the asset types actions take, in a horizontal filter bar. A Content Browser
 * saves its filters and their layout in the FilterBar editor config (UFilterBarConfig) under its instance name, so an
 * instance with no settings there has never been opened, and the tab seeds that entry before it creates the browser.
 * From then on the browser keeps the filters and layout the user leaves it with, and every Event Collection Editor
 * shares them under one instance name.
 */
namespace UE::Subsonic::Editor::ContentBrowserTab
{
	// The Content Browser type filters for the asset types actions take: every filter of each asset definition whose class
	// is, or derives from, the class of an object member some action declares (USubsonicEditorSubsystem::IsActionObjectClass).
	// Sorted.
	TArray<FString> GetActionAssetTypeFilterNames();

	// If FilterBars holds no settings for InstanceName, then adds them with each of GetActionAssetTypeFilterNames shown and
	// enabled and a horizontal filter bar, and returns true. Otherwise leaves FilterBars as it is and returns false, since
	// the Content Browser of that name has already saved the user's filters, even if the user removed them all.
	bool SeedFilterSettings(TMap<FName, FFilterBarSettings>& FilterBars, FName InstanceName);

	// Creates the tab's Content Browser under InstanceName, seeding its filter settings first (see SeedFilterSettings).
	TSharedRef<SWidget> CreateContentBrowser(FName InstanceName, const TSharedRef<SDockTab>& ContainingTab);
} // namespace UE::Subsonic::Editor::ContentBrowserTab
