// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IClassTypeActions.h"

/**
 * Registered against the native entity class so that any BPGC derived from it (cooked prefabs)
 * can run custom behavior without changing the generic compiled Blueprint class. 
 * UAssetDefinition_BlueprintGeneratedClass resolves this via GetClassTypeActions, which walks the
 * asset's NativeParentClassPath/ParentClassPath tags up to its native ancestor
 */
class FEntityClassTypeActions : public IClassTypeActions
{
public:
	virtual UClass* GetSupportedClass() const override;
	virtual TSharedPtr<SWidget> GetThumbnailOverlay(const FAssetData& AssetData) const override;
	virtual EAssetCommandResult OpenAssets(const FAssetOpenArgs& OpenArgs) const override;
	virtual void CustomizeAssetContextMenu(FToolMenuSection& Section, const FAssetData& AssetData) const override;
};
