// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"

/**
 * Base customization for all derivations of UCompositeLayerBase.
 * Renames the "Composite" category to the layer class display name (e.g. "Main Render", "Processing").
 */
class FCompositeLayerBaseCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};
