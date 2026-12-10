// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "Containers/Ticker.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealNames.h"

class UObject;

enum class EAssetOpenMethod : uint8;

/** The way that editors were requested to close */
enum class EAssetEditorCloseReason : uint8
{
	/* NOTE: All close reasons can be passed into OnRequestClose() and CloseWindow(), but only some are broadcast by
	 * UAssetEditorSubsystem::AssetEditorRequestCloseEvent currently while others are for the asset editors themselves
	 */
	
	// Close reasons broadcast by UAssetEditorSubsystem
	
	CloseAllEditorsForAsset,   // All asset editors operating on a specific asset are being requested to close
	CloseOtherEditors,         // An asset editor is requesting all asset editors using an asset except itself to close
	RemoveAssetFromAllEditors, // An asset is being removed from all asset editors (which may or may not actually close)
	CloseAllAssetEditors,      // Every single Asset Editor is being requested to close 

	// Close reasons for individual asset editors
	
	AssetEditorHostClosed,     // The "default" reason for an asset editor to close, e.g when the close button is clicked
	AssetUnloadingOrInvalid,   // The asset being edited is being unloaded or is no longer valid
	EditorRefreshRequested,    // The asset editor wants to close and re-open to edit the same asset
	AssetForceDeleted          // The asset being edited has been force deleted
};

/**
 * This class keeps track of a currently open asset editor; allowing it to be
 * brought into focus, closed, etc..., without concern for how the editor was
 * implemented.
 */
class IAssetEditorInstance
{
public:

	virtual FName GetEditorName() const = 0;
	virtual void FocusWindow(UObject* ObjectToFocusOn = nullptr) = 0;

	UE_DEPRECATED(5.3, "Use CloseWindow that takes in an EAssetEditorCloseReason instead")
	virtual bool CloseWindow() { return true; }
	
	virtual bool CloseWindow(EAssetEditorCloseReason InCloseReason)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return CloseWindow();
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	/** If false, the asset being edited will not be included in reopen assets prompt on restart */
	UE_DEPRECATED(5.4, "Use the override that takes in an UObject instead")
	virtual bool IncludeAssetInRestoreOpenAssetsPrompt() const { return true; }

	virtual bool IncludeAssetInRestoreOpenAssetsPrompt(UObject* Asset) const
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return IncludeAssetInRestoreOpenAssetsPrompt();
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	virtual bool IsPrimaryEditor() const = 0;
	virtual void InvokeTab(const struct FTabId& TabId) = 0;
	UE_DEPRECATED(5.0, "Toolbar tab no longer exists and tab ID will return None; do not add it to layouts")
	virtual FName GetToolbarTabId() const { return NAME_None; }
	virtual FName GetEditingAssetTypeName() const { return NAME_None; }
	virtual TSharedPtr<class FTabManager> GetAssociatedTabManager() = 0;
	virtual double GetLastActivationTime() = 0;
	virtual void RemoveEditingAsset(UObject* Asset) = 0;
	UNREALED_API virtual EAssetOpenMethod GetOpenMethod() const;

protected:
	// protected destructor since IAssetEditorInstance isn't meant to be used to delete derived class instances
	~IAssetEditorInstance() =  default;
};
