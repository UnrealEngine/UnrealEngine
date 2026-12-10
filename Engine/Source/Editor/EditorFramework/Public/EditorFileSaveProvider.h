// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class UPackage;

/**
 * Backend for editor package-save / source-control-prompt operations. The editor (UnrealEd) registers
 * an implementation wrapping FEditorFileUtils at startup, so lower editor modules (e.g. StatusBar) can
 * drive "save dirty / checkout & save" flows without depending on UnrealEd. Unbound (e.g. no editor
 * engine) => calls are no-ops / return false.
 */
class IEditorFileSaveProvider
{
public:
	virtual ~IEditorFileSaveProvider() = default;

	/** Are there any dirty (unsaved) packages? */
	virtual bool HasDirtyPackages() = 0;

	/** Collect the currently dirty packages. */
	virtual void GetDirtyPackages(TArray<UPackage*>& OutDirtyPackages) = 0;

	/** Prompt to check out and save the given packages. */
	virtual void PromptForCheckoutAndSave(const TArray<UPackage*>& Packages, bool bCheckDirty, bool bPromptToSave, bool bIsExplicitSave) = 0;

	/** Save dirty packages (map and/or content), optionally prompting the user. */
	virtual void SaveDirtyPackages(bool bPromptUserToSave, bool bSaveMapPackages, bool bSaveContentPackages, bool bFastSave, bool bNotifyNoPackagesSaved, bool bCanBeDeclined) = 0;
};

/** Registers (or clears, with nullptr) the active editor file-save backend. Called by UnrealEd at startup. */
EDITORFRAMEWORK_API void SetEditorFileSaveProvider(IEditorFileSaveProvider* InProvider);
EDITORFRAMEWORK_API IEditorFileSaveProvider* GetEditorFileSaveProvider();
