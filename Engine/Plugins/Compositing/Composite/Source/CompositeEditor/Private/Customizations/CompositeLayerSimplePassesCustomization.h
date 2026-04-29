// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositeLayerCustomization.h"

class IDetailLayoutBuilder;
class SCompositePassTreePanel;

/**
 * Customization for layers that only need the standard "Composite" category rename + a Passes group
 * over the inherited UCompositeLayerBase::LayerPasses array. Used by UCompositeLayerMainRender and
 * UCompositeLayerProcessing, which have no other custom widgets.
 */
class FCompositeLayerSimplePassesCustomization : public FCompositeLayerCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	// IDetailCustomization
	virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder) override;
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;

	// ICompositeLayerPassPanelHost
	virtual TSharedPtr<SCompositePassTreePanel> GetPassPanelWidget() const override;
	virtual bool IsCustomizingObject(UObject* InObject) const override;

private:
	void OnLayoutSizeChanged();

	TWeakPtr<IDetailLayoutBuilder> CachedDetailBuilder;
	TWeakPtr<SCompositePassTreePanel> PassPanel;
};
