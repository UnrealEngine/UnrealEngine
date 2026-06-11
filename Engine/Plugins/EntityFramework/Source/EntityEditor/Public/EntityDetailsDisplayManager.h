//  Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DetailsDisplayManager.h"
#include "Component.h"
#include "EntityProxyActor.h"
#include "DetailsViewStyleKey.h"
#include "OverridesMenuBuilder.h"

class FDetailsItemStatusWidgetBuilder;

class FEntityDetailsDisplayManager : public FDetailsDisplayManager
{
public:

	virtual ~FEntityDetailsDisplayManager() override;

	/**
	 * Returns a @code bool @endcode indicating whether this @code DetailsViewObjectFilter @endcode instance
	 * should show a category menu
	 */
	virtual bool ShouldHideComponentEditor() override;

	/**
	 * Returns a @code bool @endcode indicating whether this @code DetailsViewObjectFilter @endcode instance
	 * has a category menu
	 */
	virtual bool ShouldShowCategoryMenu() override;

	/**
	 * Sets whether the details view is displaying an Entity
	 */
	void SetIsDisplayingEntity(bool bInIsDisplayingEntity);
		
	virtual TSharedPtr<SWidget> GetCategoryMenu(FName InCategoryName) override;

	/**
	 * Sets the @code verse::entity* Entity @endcode for this details display. The entity is used in order to
	 * get information from it that may affect the view, and an api that the view can interact with the to do things
	 * such as delete a component from the entity.
	 */
	void SetEntity(verse::entity* InEntity);

	/**
	 * Adds the @code verse::component @endcode Component to this display.
	 *
	 * @param Component the Entity Component to add to this details display
	 */
	void AddComponentToDisplay(verse::component* Component);

	/** Adds the @code verse::component @endcode Component to the displayed entity, and this display. */
	void AddComponentToEntityAndDisplay(const TSubclassOf<verse::component> InNewComponentClass);

	/**
	 * Remove Component
	 */
	void RemoveComponent(const verse::component* InComponent);

	/** Replaces the supplied target component with a new component of the supplied type. */
	void ReplaceComponent(TNotNull<const verse::component*> InTargetComponent, const TSubclassOf<verse::component> InNewComponentClass);
	
	/**
	 * Returns the @code const FDetailsViewStyleKey& @endcode that is the Key to the current FDetailsViewStyle style
	 */
	virtual const FDetailsViewStyleKey& GetDetailsViewStyleKey() const override;

	const TSet<TNotNull<UClass*>>& GetEntityOwnedComponentClasses() { return OwnedComponentClasses; };
	
	/**
	* Returns true if the specified UObject should show an empty Category stub even if it has no UProperty Data,
	* else it returns false
	*
	* @param InNode the @code UObject* @endcode which will be tested to see if it needs an empty category stub
	*/
	virtual bool ShowEmptyCategoryIfRootUObjectHasNoPropertyData(UObject* InNode) const override;
	
	UE_DEPRECATED_OVERRIDE(5.5, "Experimental API")
	virtual bool CanConstructPropertyUpdatedWidgetBuilder() const override;

	UE_DEPRECATED_OVERRIDE(5.5, "Experimental API")
	virtual TSharedPtr<FPropertyUpdatedWidgetBuilder> ConstructPropertyUpdatedWidgetBuilder(const FConstructPropertyUpdatedWidgetBuilderArgs& Args) override;

	virtual bool SupportsDetailTreeOverlay() const override { return true; }

	virtual TSharedRef<SWidget> ConstructDetailTreeOverlay() override;

	/**
	 * Broadcast when the list of entity components tracked by this manager changes in some way.
	 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnComponentListModified, FEntityDetailsDisplayManager* ThisDisplayManager);
	FOnComponentListModified OnComponentListModified;
private:
	void OnNewAssetComponentTypeSelected(const verse::component& TargetComponent, const TSubclassOf<verse::component> NewAssetComponentType);
	/**
	 * 
	 * @param ResetToDefault the delegate which should be called to reset the row to default
	 * @param InCategoryObjectName the name of the UObject associated with the Category for the widget builder, if one exists, else it is NAME_NONE
	 * @param bIsCategoryUpdateWidget  if true, the row update widget is for a Category, else it is for a property
	 * @return a TSharedPtr<FOverridesComboButtonBuilder> which will build the overrides ComboButton for the given inputs if they need one, else it returns nullptr 
	 */
	TSharedPtr<FDetailsItemStatusWidgetBuilder> ConstructOverrideWidgetBuilder(const FConstructPropertyUpdatedWidgetBuilderArgs& Args);
	
	/**
	 * returns the component with the given FName 
	 */
	TWeakObjectPtr<verse::component> GetComponent(const FName ComponentName);

	EVisibility GetDetailTreeOverlayVisibility() const;

	void OnObjectPropertyChanged(UObject* ObjectBeingModified, FPropertyChangedEvent& PropertyChangedEvent);

	bool DetailTreeAllowDrop(TSharedPtr<FDragDropOperation> InDragOperation) const;

	void DetailTreeDragEnter(const FDragDropEvent& InDragEvent) const;

	FReply DetailTreeDropped(const FGeometry& InGeometry, const FDragDropEvent& InDropEvent);

private:
	/**
	 * Indicates whether this details view is displaying an Entity
	 */
	bool bIsDisplayingEntity = false;

	/**
	 * A raw pointer to the @code verse::entity* Entity @endcode for this details display. The entity is used in order to
	 * get information from it that may affect the view, and an api that the view can interact with the to do things
	 * such as delete a component from the entity.
	 */
	TWeakObjectPtr<verse::entity> Entity = nullptr;

	/**
	 * A map of Component name to component pointers which contains all current components in the details panel
	 */
	TMap<FName, TWeakObjectPtr<verse::component>> ComponentMap;
	
	/**
	* The set of UClass* which are currently Components for this details view
	*/
	TSet<TNotNull<UClass*>> OwnedComponentClasses;

	/**
	* A pointer to the currently active FOverridesMenuBuilder
	*/
	TSharedPtr<FOverridesMenuBuilder> OverridesMenuBuilderSP;

	FExecuteAction InvalidateCachedState;
};
