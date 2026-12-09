// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FSpawnTabArgs;
class IConsoleObject;
struct FAssetData;
class SDockTab;

/*
  * Registers the browse-only inheritance tree tab in Window > Tools, the sound context menu entry,
  * and the AudioProperties.ShowInheritanceTree console command.
  * Opening a sheet opens its property sheet editor, through UAssetDefinition_AudioPropertiesSheetAsset::OpenAssets.
*/
class FAudioPropertiesSheetInheritanceTreeInstantiator : public TSharedFromThis<FAudioPropertiesSheetInheritanceTreeInstantiator>
{
public:
	static const FName TabId;

	void RegisterTabSpawner();
	void UnregisterTabSpawner();
	void ExtendContentBrowserSelectionMenu();

	//Opens one property sheet editor per sheet, or brings up the editor that already has the sheet open
	static void OpenSheetEditors(TConstArrayView<FAssetData> InSheets);

private:
	TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs& Args);

	//AudioProperties.ShowInheritanceTree <ObjectPath>
	void HandleShowInheritanceTreeCommand(const TArray<FString>& Args);

	IConsoleObject* ShowInheritanceTreeCommand = nullptr;
};
