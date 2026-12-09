// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DataStorage/Handles.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Widgets/Docking/SDockTab.h"

class FPlaceholderObjectRegistration;
class IConsoleVariable;
struct FOnGenerateGlobalRowExtensionArgs;
struct FPropertyRowExtensionButton;

class FInstanceDataObjectFixupToolModule : public FDefaultModuleImpl
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	static FInstanceDataObjectFixupToolModule& Get()
	{
		return FModuleManager::LoadModuleChecked<FInstanceDataObjectFixupToolModule>("InstanceDataObjectFixupTool");
	}

	static FInstanceDataObjectFixupToolModule* GetPtr()
	{
		return FModuleManager::GetModulePtr<FInstanceDataObjectFixupToolModule>("InstanceDataObjectFixupTool");
	}

	static bool IsLoosePropertyFixupToolEnabled();

	static bool IsPlaceholderFixupToolEnabled();

	/** Opens the loose property fixup tool, focused on ClassPath if the tab is not already open. No-op unless the tool is enabled. */
	void OpenLoosePropertyFixupTool(const TOptional<FTopLevelAssetPath>& ClassPath);

	/** Opens the placeholder fixup tool and selects RowToSelect if valid. No-op unless the tool is enabled. */
	void OpenPlaceholderFixupTool(UE::Editor::DataStorage::RowHandle RowToSelect = UE::Editor::DataStorage::InvalidRowHandle);

	void RequestOpenTabIfAnyPlaceholders();
	void RequestCloseTabIfNoPlaceholders();

	/** Opens the Save Content dialog the next time the tab closes because no placeholders remain. */
	void RequestSavePromptOnCloseTabIfNoPlaceholders();

private:
	void RegisterLoosePropertyTabSpawner();
	void RegisterPlaceholderTabSpawner();
	void UnregisterLoosePropertyTabSpawner() const;
	void UnregisterPlaceholderTabSpawner() const;

	void RegisterPlaceholderPropertyRowExtension();
	void UnregisterPlaceholderPropertyRowExtension() const;

	void HandlePlaceholderPropertyRowExtension(const FOnGenerateGlobalRowExtensionArgs& Args, TArray<FPropertyRowExtensionButton>& OutExtensions);

	TSharedRef<SDockTab> CreateLoosePropertyFixupToolTab() const;

	void OnDataStorageFeaturesEnabled();
	void OnDataStorageUpdateCompleted();

	void OnCVarChanged(IConsoleVariable* Variable);

	/** Registers or unregisters placeholder objects with data storage and tab spawners and queries to match their enabled states. */
	void RefreshRegistration();

	/** Registers placeholder objects with data storage as they are constructed. */
	TUniquePtr<FPlaceholderObjectRegistration> PlaceholderRegistration;

	/** Class for the next spawned tab to select. Set by OpenLoosePropertyFixupTool, read by CreateLoosePropertyFixupToolTab. */
	TOptional<FTopLevelAssetPath> PendingClassPath;

	bool bLoosePropertyToolRegistered = false;
	bool bPlaceholderToolRegistered = false;
	bool bIsPlaceholderPropertyRowExtensionRegistered = false;

	bool bOpenTabIfAnyPlaceholdersOnNextUpdate = false;
	bool bCloseTabIfNoPlaceholdersOnNextUpdate = false;
	UE::Editor::DataStorage::RowHandle RowToSelectOnNextUpdate = UE::Editor::DataStorage::InvalidRowHandle;

	bool bIsSavePromptRequested = false;

	/** Updated by OnDataStorageUpdateCompleted whenever placeholder rows are added or removed. */
	uint32 CachedPlaceholderCount = 0;
};
