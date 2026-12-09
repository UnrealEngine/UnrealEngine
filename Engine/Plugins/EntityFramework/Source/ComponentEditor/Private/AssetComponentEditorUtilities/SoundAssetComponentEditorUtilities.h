// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/AssetComponentHelpers.h"

class FSoundAssetComponentEditorUtilities : public FAssetComponentEditorUtilities
{
public:
	virtual FTopLevelAssetPath GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const override;

	// Sound waves are wrapped into a MetaSound preset (base chosen from a context menu) to back a sound_component.
	// The dropped flow prompts for the base after the drop; the picked flow prompts first, then calls InPickAssets.
	virtual bool CanConvertDroppedAssets(TConstArrayView<FAssetData> InAssets) const override;
	virtual void ConvertDroppedAssets(TConstArrayView<FAssetData> InAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData&)> InOnConverted) const override;
	virtual void ConvertPickedAssets(TFunction<TArray<FAssetData>()> InPickAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData&)> InOnConverted) const override;
	virtual TArray<UClass*> GetConvertibleAssetClasses() const override;
};
