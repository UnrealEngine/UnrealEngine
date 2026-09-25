// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/AssetComponentHelpers.h"

class FSoundAssetComponentEditorUtilities : public FAssetComponentEditorUtilities
{
public:
	virtual FTopLevelAssetPath GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const override;

	// Dropped sound waves are wrapped into a MetaSound preset (play mode chosen from a context menu) so they can back a sound_component.
	virtual bool CanConvertDroppedAssets(TConstArrayView<FAssetData> InAssets) const override;
	virtual void ConvertDroppedAssets(TConstArrayView<FAssetData> InAssets, TFunction<void(const FAssetData&)> InOnConverted) const override;
};
