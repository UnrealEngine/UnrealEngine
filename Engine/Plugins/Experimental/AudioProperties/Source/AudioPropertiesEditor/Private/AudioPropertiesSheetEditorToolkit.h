// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Toolkits/AssetEditorToolkit.h"

class SAudioPropertiesSheetInheritanceTreeWidget;
class UAudioPropertiesSheetAsset;
struct FAssetData;

/*
  * Asset editor for property sheets. Each opened sheet gets its own editor instance, placed like any other asset editor.
  * It hosts the inheritance tree, the property list, and the details view of the selected asset in three dockable tabs.
*/
class FAudioPropertiesSheetEditorToolkit : public FAssetEditorToolkit
{
public:
	void InitEditor(const EToolkitMode::Type InMode, const TSharedPtr<IToolkitHost>& InToolkitHost, UAudioPropertiesSheetAsset* InSheet);

	//~ Begin FAssetEditorToolkit
	virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual FName GetToolkitFName() const override;
	virtual FText GetBaseToolkitName() const override;
	virtual FString GetWorldCentricTabPrefix() const override;
	virtual FLinearColor GetWorldCentricTabColorScale() const override;
	//~ End FAssetEditorToolkit

private:
	TSharedRef<SDockTab> SpawnTreeTab(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnPropertiesTab(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnDetailsTab(const FSpawnTabArgs& Args);

	//A re-center changes the edited sheet, so opening that sheet later brings up this editor
	void OnSelectedSheetChanged(const FAssetData& InNewSheet);

	TSharedPtr<SAudioPropertiesSheetInheritanceTreeWidget> TreeWidget;
};
