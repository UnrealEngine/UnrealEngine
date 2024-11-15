// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class SWidget;
class IMessageLogListing;
struct FTopLevelAssetPath;
struct FGraphContextMenuBuilder;

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

namespace UE::AnimNext::Editor
{

const FLazyName CompilerResultsTabName("CompilerResultsTab");
const FLazyName LogListingName("AnimNextCompilerResults");

struct FVariablePickerArgs;
struct FActionMenuContextData;

class IAnimNextEditorModule : public IModuleInterface
{
public:
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FCollectGraphMenuActionsMulticast, const TWeakPtr<UE::Workspace::IWorkspaceEditor>& /*IWorkspaceEditor*/, FGraphContextMenuBuilder& /*InContexMenuBuilder*/, const FActionMenuContextData& /*ActionMenuContextData*/);
	typedef FCollectGraphMenuActionsMulticast::FDelegate FOnCollectGraphMenuActionsDelegate;

	// Register a valid fragment type name to be used with parameter UOLs
	// @param InLocatorFragmentEditorName The name of the locator fragment editor
	virtual void RegisterLocatorFragmentEditorType(FName InLocatorFragmentEditorName) = 0;

	// Unregister a valid fragment type name to be used with parameter UOLs
	// @param InLocatorFragmentEditorName The name of the locator fragment editor
	virtual void UnregisterLocatorFragmentEditorType(FName InLocatorFragmentEditorName) = 0;

	// Add a UClass path to the set of classes which can be opened within an AnimNext Workspace
	// @param InClassAssetPath Asset path for to-be-registered Class 
	virtual void AddWorkspaceSupportedAssetClass(const FTopLevelAssetPath& InClassAssetPath) = 0;
	
	// Remove a UClass path to the set of classes which can be opened within an AnimNext Workspace
	// @param InClassAssetPath Asset path for to-be-unregistered Class 
	virtual void RemoveWorkspaceSupportedAssetClass(const FTopLevelAssetPath& InClassAssetPath) = 0;

	// Register a graph context menu actions provider
	// @param InCollectDelegate Delegate to add
	// @return FDelegateHandle
	virtual FDelegateHandle RegisterGraphMenuActionsProvider(const FOnCollectGraphMenuActionsDelegate& InCollectDelegate) = 0;

	// Unregister a graph context menu actions provider
	// @param InDelegateHandle Handle of the delegate to remove
	virtual void UnregisterGraphMenuActionsProvider(const FDelegateHandle& InDelegateHandle) = 0;
};

}
