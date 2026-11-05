// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

class FWorkspaceItem;

class ILoreSourceControlConflictResolutionController;
class ILoreSourceControlBranchHistoryController;
class ILoreSourceControlBranchExplorerController;

class SWidget;

class ILoreSourceControlSlateModule : public IModuleInterface
{
public:
	/** Registers a tab spawner for the widget reflector. */
	virtual void RegisterTabSpawner(const TSharedPtr<FWorkspaceItem>& WorkspaceGroup) = 0;

	/** Unregisters the tab spawner for the widget reflector. */
	virtual void UnregisterTabSpawner() = 0;

	/** Creates the conflict resolution widget */
	virtual TSharedPtr<SWidget> MakeConflictResolutionWidget(const TSharedPtr<ILoreSourceControlConflictResolutionController>& Controller) = 0;

	/** Creates the branch history widget */
	virtual TSharedPtr<SWidget> MakeBranchHistoryWidget(const TSharedPtr<ILoreSourceControlBranchHistoryController>& Controller) = 0;

	/** Creates the branch explorer widget */
	virtual TSharedPtr<SWidget> MakeBranchExplorerWidget(const TSharedPtr<ILoreSourceControlBranchExplorerController>& Controller, bool bIsDrawer = false) = 0;

	/** Creates the branch explorer re-usable drawer */
	virtual void CreateBranchExplorerDrawer(const TSharedPtr<ILoreSourceControlBranchExplorerController>& Controller) = 0;

	/** Destroys the branch explorer re-usable drawer */
	virtual void DestroyBranchExplorerDrawer() = 0;

public:
	/** Returns a reference to the ILoreSourceControlSlateModule instance. */
	static inline ILoreSourceControlSlateModule& Get()
	{
		static FName LoreSourceControlSlateModule("LoreSourceControlSlate");
		return FModuleManager::LoadModuleChecked<ILoreSourceControlSlateModule>(LoreSourceControlSlateModule);
	}

	/** Returns a pointer to the LoreSourceControlModule instance - or null if it's not loaded. */
	static inline ILoreSourceControlSlateModule* TryGet()
	{
		static FName LoreSourceControlSlateModule("LoreSourceControlSlate");
		return FModuleManager::GetModulePtr<ILoreSourceControlSlateModule>(LoreSourceControlSlateModule);
	}
};


