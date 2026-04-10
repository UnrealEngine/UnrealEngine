// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "Materials/Material.h"
#include "UObject/SoftObjectPtr.h"
#include "Styling/SlateTypes.h"

class SWidget;
class IDetailPropertyRow;
class IPropertyHandle;
class SCompositeActorPickerTable;
class SCompositePassTreePanel;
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

	bool IsCustomizingObject(UObject* InObject) const;
	TSharedPtr<SCompositePassTreePanel> GetPassPanelWidget() const;
	TSharedPtr<SCompositeActorPickerTable> GetCompositeMeshPickerWidget() const;
	
private:
	/** Customizes the Texture property in UCompositeLayerPlate to add in the media profile source selector */
	void CustomizeTexturePropertyRow(const TSharedPtr<IPropertyHandle>& InPropertyHandle, IDetailPropertyRow& InPropertyRow);

	/** Gets whether there is an active media profile configured in the editor */
	bool HasActiveMediaProfile() const;

	/** Gets the dropdown menu widget to display when the media profile button is pressed */
	TSharedRef<SWidget> GetMediaProfileSourceSelectorMenu();

	/** Sets the Texture property handle's value to the media texture corresponding to the specified media source in the active media profile */
	void SetTextureToMediaProfileSource(int32 InMediaSourceIndex);

	/** Opens the active media profile in the media profile editor */
	void OpenMediaProfile();
	
	/** Creates the widget to display for each actor in the Components column of the actor picker table */
	TSharedRef<SWidget> GetCompositeMeshColumnWidget(const TSoftObjectPtr<AActor>& InActor, const FName& InColumnName);

	/** Gets the label to display for each actor in the Components column of the actor picker table */
	FText GetCompositeMeshComponentsLabel(TSoftObjectPtr<AActor> InActor) const;

	/** Raised by the composite mesh actor list when building the Add Actor menu */
	void OnExtendCompositeMeshAddMenu(FMenuBuilder& MenuBuilder);

	/** Raised by the composite mesh actor list when building the context menu */
	void OnExtendCompositeMeshContextMenu(FMenuBuilder& MenuBuilder, TArray<TSoftObjectPtr<AActor>>& SelectedActors);

	/** Raised when the composite mesh actor's entry in the Component section of the context menu is toggled */
	void OnCompositeMeshActorToggled(TSoftObjectPtr<AActor> InActor);
	
	/** Gets whether the composite mesh actor's entry in the Component section of the context menu can be toggled */
	bool CanToggleCompositeMeshActor(TSoftObjectPtr<AActor> InActor) const;
	
	/** Gets the check state for the composite mesh actor's entry in the Component section of the context menu */
	bool IsCompositeMeshActorChecked(TSoftObjectPtr<AActor> InActor) const;
	
	/** Raised when a composite mesh primitive entry is toggled in the Component section of the context menu */
	void OnCompositeMeshPrimitiveToggled(TSoftObjectPtr<AActor> InActor, UPrimitiveComponent* InPrimitive);
	
	/** Gets whether a composite mesh primitive entry is checked in the Component section of the context menu */
	bool IsCompositeMeshPrimitiveChecked(TSoftObjectPtr<AActor> InActor, UPrimitiveComponent* InPrimitive) const;
		
	/** Raised when a material should be appplied to an actor in the actor picker list */
	void ApplyMaterialToActor(TSoftObjectPtr<AActor>& InActor, UMaterial* InMaterial);

	/** Creates a composite mesh actor at the appropriate position in the level and adds it to the plate's composite meshes list */
	void CreateCompositeMeshActor();
	
	/** Gets whether a composite mesh actor can be created for this plate layer */
	bool CanCreateCompositeMeshActor() const;

	/** Raised when the custom widgets' layout size may have changed */
	void OnLayoutSizeChanged();
	
private:
	TWeakPtr<IDetailLayoutBuilder> CachedDetailBuilder;
	TWeakPtr<SCompositePassTreePanel> PassPanel;
	TWeakPtr<SCompositeActorPickerTable> CompositeMeshPicker;
	TSharedPtr<IPropertyHandle> TexturePropertyHandle;
};
