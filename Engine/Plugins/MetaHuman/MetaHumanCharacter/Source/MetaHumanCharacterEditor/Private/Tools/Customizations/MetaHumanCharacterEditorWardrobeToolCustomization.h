// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "IPropertyTypeCustomization.h"
#include "Layout/Visibility.h"

/**
 * Detail Customization for the UMetaHumanCharacterEditorWardrobeToolProperties class, which is 
 * used for wardrobe editing.
 */
class FMetaHumanCharacterEditorWardrobeToolDetailCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	//~Begin IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;
	//~End IDetailCustomization interface
private:
	TArray<TSharedPtr<class SMetaHumanCharacterEditorAssetsViewSection>> AssetViewers;

	EVisibility GetWardrobeWarningVisibility() const;
};
