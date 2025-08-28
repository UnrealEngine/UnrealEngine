// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"

class SCompositePlatePassPanel;
class FMenuBuilder;

/**
 * Customization for the composite plate layer, primary for displaying a custom widget for passes and composite meshes
 */
class FCompositeLayerPlateCustomization : public IDetailCustomization
{
public:
	/** Makes a new instance of the details customization */
	static TSharedRef<IDetailCustomization> MakeInstance();

	// IDetailCustomization interface
	virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder) override;
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
	// End of IDetailCustomization interface

private:
	/** Raised by the composite mesh actor list when building the Add Actor menu */
	void OnExtendCompositeMeshAddMenu(FMenuBuilder& MenuBuilder);

	/** Creates a composite mesh actor at the appropriate position in the level and adds it to the plate's composite meshes list */
	void CreateCompositeMeshActor();
	
	/** Gets whether a composite mesh actor can be created for this plate layer */
	bool CanCreateCompositeMeshActor() const;

	/** Raised when the custom widgets' layout size may have changed */
	void OnLayoutSizeChanged();
	
private:
	TWeakPtr<IDetailLayoutBuilder> CachedDetailBuilder;
};
