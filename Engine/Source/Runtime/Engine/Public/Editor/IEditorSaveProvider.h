// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/FunctionFwd.h"

#if WITH_EDITOR

class UWorld;
class UPackage;

/**
 * Editor-side save / file-utility operations callable from the runtime Engine module.
 *
 * Covers two concerns:
 *   1. Physics-scene-for-save: the WorldCookPackageSplitter pair on GEditor.
 *   2. FEditorFileUtils statics, re-expressed as provider methods.
 *
 * PromptForCheckoutAndSave returns a bool (true == PR_Success) since callers only compare
 * the EPromptReturnCode `!= PR_Success`. The dirty-package predicate uses
 * TFunctionRef<bool(UPackage*)>, matching FEditorFileUtils::FShouldIgnorePackageFunctionRef.
 */
class IEditorSaveProvider
{
public:
	virtual ~IEditorSaveProvider() = default;

	// --- A9: physics scene for save (GEditor) ---

	/** GEditor->InitializePhysicsSceneForSaveIfNecessary(World, bOutForceInitialized). */
	virtual bool InitializePhysicsSceneForSaveIfNecessary(UWorld* World, bool& bOutForceInitialized) = 0;

	/** GEditor->CleanupPhysicsSceneThatWasInitializedForSave(World, bForceInitialized). */
	virtual void CleanupPhysicsSceneThatWasInitializedForSave(UWorld* World, bool bForceInitialized) = 0;

	// --- FEditorFileUtils statics ---

	/** FEditorFileUtils::PromptForCheckoutAndSave(...). Returns true on PR_Success. */
	virtual bool PromptForCheckoutAndSave(const TArray<UPackage*>& PackagesToSave, bool bCheckDirty, bool bPromptToSave, TArray<UPackage*>* OutFailedPackages = nullptr) = 0;

	/** FEditorFileUtils::GetDirtyPackages(OutDirtyPackages, ShouldIgnorePackage). */
	virtual void GetDirtyPackages(TArray<UPackage*>& OutDirtyPackages, TFunctionRef<bool(UPackage*)> ShouldIgnorePackage) const = 0;

	/** FEditorFileUtils::SaveDirtyPackages(...). */
	virtual bool SaveDirtyPackages(bool bPromptUserToSave, bool bSaveMapPackages, bool bSaveContentPackages, bool bFastSave, bool bNotifyNoPackagesSaved, bool bCanBeDeclined, bool* bOutPackagesNeededSaving, TFunctionRef<bool(UPackage*)> ShouldIgnorePackage) = 0;

	/** FEditorFileUtils::FindAllPackageFiles(OutPackages). */
	virtual void FindAllPackageFiles(TArray<FString>& OutPackages) const = 0;

	/** FEditorFileUtils::IsMapPackageAsset(ObjectPath). */
	virtual bool IsMapPackageAsset(const FString& ObjectPath) const = 0;
};

ENGINE_API void SetEditorSaveProvider(IEditorSaveProvider* InProvider);
ENGINE_API IEditorSaveProvider* GetEditorSaveProvider();

#endif // WITH_EDITOR
