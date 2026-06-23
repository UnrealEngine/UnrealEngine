// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "Templates/SharedPointer.h"

/**
 * Detail customization for ULandscapeSettings. In addition to the landscape settings themselves, this injects
 * any settings classes that external modules (e.g. plugins) have contributed via
 * ILandscapeEditorModule::RegisterLandscapeSettingsExternalClass, each in its own category. This lets related
 * landscape settings stay grouped on the Landscape settings page without the Landscape module having to know
 * about each contributing plugin.
 */
class FLandscapeSettingsDetailCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	//~ Begin IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~ End IDetailCustomization interface
};
