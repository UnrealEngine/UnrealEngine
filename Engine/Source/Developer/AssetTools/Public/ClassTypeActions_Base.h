// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SWidget.h"
#include "IClassTypeActions.h"

struct FAssetData;

/** A base class for all ClassTypeActions. Provides helper functions useful for many types. Deriving from this class is optional. */
class FClassTypeActions_Base : public IClassTypeActions
{
public:
	// Begin IClassTypeActions implementation
	virtual TSharedPtr<class SWidget> GetThumbnailOverlay(const FAssetData& AssetData) const override
	{
		return nullptr;
	}

	virtual EAssetCommandResult OpenAssets(const FAssetOpenArgs& OpenArgs) const override
	{
		return EAssetCommandResult::Unhandled;
	}

	virtual void CustomizeAssetContextMenu(FToolMenuSection& Section, const FAssetData& AssetData) const override
	{
	}
	// End IClassTypeActions implementation
};
