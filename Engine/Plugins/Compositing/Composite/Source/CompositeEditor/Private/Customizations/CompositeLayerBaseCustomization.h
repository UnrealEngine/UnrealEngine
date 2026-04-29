// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositeLayerCustomization.h"

class IDetailLayoutBuilder;
class SCompositePassTreePanel;

/**
 * Common-base customization for UCompositeLayerBase. UE invokes this for every layer subclass,
 * chained alongside any class-specific customization. Keep it minimal: just rename the
 * "Composite" category to the running layer class's display name.
 *
 * Layers without their own specialized customization (UCompositeLayerMainRender, UCompositeLayerProcessing)
 * get rename + Passes group via FCompositeLayerSimplePassesCustomization, registered separately.
 */
class FCompositeLayerBaseCustomization : public FCompositeLayerCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	// IDetailCustomization
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;

	// ICompositeLayerPassPanelHost
	virtual TSharedPtr<SCompositePassTreePanel> GetPassPanelWidget() const override { return nullptr; }
	virtual bool IsCustomizingObject(UObject* InObject) const override { return false; }
};
