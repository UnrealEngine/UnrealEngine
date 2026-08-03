// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"

#define UE_API INSTANCEDATAOBJECTFIXUPTOOL_API

class FInstanceDataObjectFixupToolModule : public FDefaultModuleImpl
{
public:
	UE_API virtual void StartupModule() override;
	UE_API virtual void ShutdownModule() override;

	static FInstanceDataObjectFixupToolModule& Get()
	{
		return FModuleManager::LoadModuleChecked<FInstanceDataObjectFixupToolModule>("InstanceDataObjectFixupTool");
	}

	/** Opens the loose property fixup tool, focused on ClassPath if the tab is not already open. No-op unless the tool is enabled. */
	UE_API void OpenLoosePropertyFixupTool(const TOptional<FTopLevelAssetPath>& ClassPath);

private:
	void RegisterTabSpawners();
	void UnregisterTabSpawners() const;

	TSharedRef<SDockTab> CreateLoosePropertyFixupToolTab() const;

	bool IsLoosePropertyFixupToolEnabled() const;

	/** Class for the next spawned tab to select. Set by OpenLoosePropertyFixupTool, read by CreateLoosePropertyFixupToolTab. */
	TOptional<FTopLevelAssetPath> PendingClassPath;
};

#undef UE_API
