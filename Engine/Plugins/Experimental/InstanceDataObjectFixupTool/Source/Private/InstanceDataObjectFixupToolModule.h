// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"

class IConsoleVariable;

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

	/** Opens the placeholder fixup tool and selects RowToSelect if valid. No-op unless the tool is enabled. */
	void OpenPlaceholderFixupTool(UE::Editor::DataStorage::RowHandle RowToSelect = UE::Editor::DataStorage::InvalidRowHandle);

	void RequestOpenTabIfAnyPlaceholders();
	void RequestCloseTabIfNoPlaceholders();

private:
	void RegisterLoosePropertyTabSpawner();
	void RegisterPlaceholderTabSpawner();
	void UnregisterLoosePropertyTabSpawner() const;
	void UnregisterPlaceholderTabSpawner() const;

	TSharedRef<SDockTab> CreateLoosePropertyFixupToolTab() const;

	void OnDataStorageFeaturesEnabled();
	void OnDataStorageUpdateCompleted();

	void OnCVarChanged(IConsoleVariable* Variable);

	/** Registers or unregisters each tool's tab spawner and data storage queries to match its enabled state. */
	void RefreshRegistration();

	/** Class for the next spawned tab to select. Set by OpenLoosePropertyFixupTool, read by CreateLoosePropertyFixupToolTab. */
	TOptional<FTopLevelAssetPath> PendingClassPath;

	bool bLoosePropertyToolRegistered = false;
	bool bPlaceholderToolRegistered = false;

	bool bOpenTabIfAnyPlaceholdersOnNextUpdate = false;
	bool bCloseTabIfNoPlaceholdersOnNextUpdate = false;
	UE::Editor::DataStorage::RowHandle RowToSelectOnNextUpdate = UE::Editor::DataStorage::InvalidRowHandle;

	/** Updated by OnDataStorageUpdateCompleted whenever placeholder rows are added or removed. */
	uint32 CachedPlaceholderCount = 0;
};
