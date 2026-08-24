// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"

class FInstanceDataObjectFixupToolModule : public FDefaultModuleImpl
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	static FInstanceDataObjectFixupToolModule& Get()
	{
		return FModuleManager::LoadModuleChecked<FInstanceDataObjectFixupToolModule>("InstanceDataObjectFixupTool");
	}

	static bool IsLoosePropertyFixupToolEnabled();

	static bool IsPlaceholderFixupToolEnabled();

	/** Opens the loose property fixup tool, focused on ClassPath if the tab is not already open. No-op unless the tool is enabled. */
	void OpenLoosePropertyFixupTool(const TOptional<FTopLevelAssetPath>& ClassPath);

	/** Opens the placeholder fixup tool. No-op unless the tool is enabled and there is one or more placeholders. */
	void OpenPlaceholderFixupTool();

	void NotifyPlaceholderAdded();
	void NotifyPlaceholderRemoved();

private:
	void RegisterLoosePropertyTabSpawner();
	void RegisterPlaceholderTabSpawner();
	void UnregisterTabSpawners() const;

	TSharedRef<SDockTab> CreateLoosePropertyFixupToolTab() const;

	void OnDataStorageFeaturesEnabled();
	void OnDataStorageUpdateCompleted();

	/** Class for the next spawned tab to select. Set by OpenLoosePropertyFixupTool, read by CreateLoosePropertyFixupToolTab. */
	TOptional<FTopLevelAssetPath> PendingClassPath;

	bool bOpenTabIfAnyPlaceholdersOnNextUpdate = false;
	bool bCloseTabIfNoPlaceholdersOnNextUpdate = false;

	/** Updated by OnDataStorageUpdateCompleted whenever placeholder rows are added or removed. */
	uint32 CachedPlaceholderCount = 0;
};
