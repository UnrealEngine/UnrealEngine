// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"

#if WITH_EDITOR

class UObject;
class AActor;

// Editor-side asset-editor / asset-reference / asset-subsystem operations callable from the
// runtime Engine module. Exposes the GEditor->GetEditorSubsystem<...>() operations Engine invokes:
//   - UAssetEditorSubsystem::OpenEditorForAsset / FindEditorForAsset / FindEditorsForAsset / GetAllEditedAssets
//   - UEditorActorSubsystem::DestroyActor
//   - UEditorAssetSubsystem::DoesAssetExist
// The subsystem objects themselves never cross the boundary; only the operations do.
//
// PassesAssetReferenceFilter collapses the "make filter + add one referencing asset +
// PassesFilter(target)" pattern into one operation. Returns true when no editor is present
// (matches the `Filter.IsValid() ? ... : true` fallback).
class IEditorAssetProvider
{
public:
	virtual ~IEditorAssetProvider() = default;

	/** UAssetEditorSubsystem::OpenEditorForAsset(Asset). */
	virtual bool OpenEditorForAsset(UObject* Asset) = 0;

	/** UAssetEditorSubsystem::FindEditorForAsset(Asset, bFocusIfOpen) != nullptr. */
	virtual bool HasEditorForAsset(UObject* Asset, bool bFocusIfOpen) const = 0;

	/** UAssetEditorSubsystem::FindEditorsForAsset(Asset).Num() (count of open editors). */
	virtual int32 GetNumEditorsForAsset(UObject* Asset) const = 0;

	/** UAssetEditorSubsystem::GetAllEditedAssets(). */
	virtual TArray<UObject*> GetAllEditedAssets() const = 0;

	/** UEditorActorSubsystem::DestroyActor(ActorToDestroy). */
	virtual bool DestroyActor(AActor* ActorToDestroy) = 0;

	/** UAssetEditorSubsystem::CloseAllEditorsForAsset(Asset). */
	virtual void CloseAllEditorsForAsset(UObject* Asset) = 0;

	/** UEditorAssetSubsystem::DoesAssetExist(AssetPath). */
	virtual bool DoesAssetExist(const FString& AssetPath) const = 0;

	/**
	 * Collapses GEditor->MakeAssetReferenceFilter(ctx{ReferencingAsset}) + Filter->PassesFilter(TargetAsset).
	 * Returns true if the reference is allowed (or if no filter could be made).
	 */
	virtual bool PassesAssetReferenceFilter(const FAssetData& ReferencingAsset, const FAssetData& TargetAsset, FText* OutFailureReason) const = 0;
};

ENGINE_API void SetEditorAssetProvider(IEditorAssetProvider* InProvider);
ENGINE_API IEditorAssetProvider* GetEditorAssetProvider();

#endif // WITH_EDITOR
