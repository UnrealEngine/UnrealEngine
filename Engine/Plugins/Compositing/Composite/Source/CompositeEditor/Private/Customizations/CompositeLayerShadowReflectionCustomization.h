// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositeLayerCustomization.h"

class IDetailLayoutBuilder;
class SCompositePassTreePanel;

/**
 * Customization for the composite shadow/reflection layer, primarily for displaying custom widgets for picking actors and managing passes
 */
class FCompositeLayerShadowReflectionCustomization : public FCompositeLayerCustomization
{
public:
	/** Makes a new instance of the details customization */
	static TSharedRef<IDetailCustomization> MakeInstance();

	// IDetailCustomization interface
	virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder) override;
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
	// End of IDetailCustomization interface

	// ICompositeLayerPassPanelHost
	virtual TSharedPtr<SCompositePassTreePanel> GetPassPanelWidget() const override;
	virtual bool IsCustomizingObject(UObject* InObject) const override;

private:
	/** Raised when the custom widgets' layout size may have changed */
	void OnLayoutSizeChanged();

private:
	TWeakPtr<IDetailLayoutBuilder> CachedDetailBuilder;
	TWeakPtr<SCompositePassTreePanel> PassPanel;
};
