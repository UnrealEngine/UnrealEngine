// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"

class SCompositePassTreePanel;
/**
 * Customization for the composite scene capture layer, primary for displaying a custom widget for picking actors
 */
class FCompositeLayerSceneCaptureCustomization : public IDetailCustomization
{
public:
	/** Makes a new instance of the details customization */
	static TSharedRef<IDetailCustomization> MakeInstance();

	// IDetailCustomization interface
	virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder) override;
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
	// End of IDetailCustomization interface

	/** Gets whether the specified object is one of the objects being customized by this details panel customization */
	bool IsCustomizingObject(UObject* InObject) const;

	/** Gets the pass panel widget the details panel is displaying */
	TSharedPtr<SCompositePassTreePanel> GetPassPanelWidget() const;
	
private:
	/** Raised when the custom widgets' layout size may have changed */
	void OnLayoutSizeChanged();
	
private:
	TWeakPtr<IDetailLayoutBuilder> CachedDetailBuilder;
	TWeakPtr<SCompositePassTreePanel> PassPanel;
};
