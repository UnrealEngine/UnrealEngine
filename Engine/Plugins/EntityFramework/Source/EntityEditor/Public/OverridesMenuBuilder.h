// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Component.h"
#include "ToolElementRegistry.h"
#include "ToolMenu.h"
#include "Widgets/SWidget.h"

class FPropertyPath;
class FEntityDetailsDisplayManager;

/**
 * Builder for the Entity Component menu that goes on the top right side of each Entity
 * Component in the details panel
 */
class  FOverridesMenuBuilder : public FToolElementRegistrationArgs
{

	DECLARE_DELEGATE(FResetToDefault);
	
public:
	/**
	* The delegate used as a way for external code to call an otherwise private function. 
	* The test hook and really should not be relied upon for anything else.
	*/
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnClearOverrideRequested, UObject*, TSharedPtr<FPropertyPath>);
	static ENTITYEDITOR_API FOnClearOverrideRequested OnClearOverrideRequestedEvent;

	/**
	 * constructor
	 *
	 * @param bIsCategoryOverride if true, this override menu is for an object (ie. component) as opposed to a property
	 */
	FOverridesMenuBuilder(
		bool bIsCategoryOverride,
		TWeakObjectPtr<UObject> InObject,
		const TWeakPtr<FEntityDetailsDisplayManager>& InDisplayManager);

	~FOverridesMenuBuilder() override;

	/**
	 * Fill this method in with your Slate to create it
	 */
	virtual TSharedPtr<SWidget> GenerateWidget() override;

	/**
	 * Override the active Entity Component
	 */
	void OverrideAllObjectProperties();
	bool CanOverrideAllObjectProperties() const;
	
	/**
	 * Clears any active overrides on the property or row
	 */
	void ClearOverride();
	bool CanClearOverride() const;

	/**
	 * Override the active Component property
	 */
	void OverrideProperty();
	bool CanOverrideProperty() const;

	/**
	 * Set up the menu
	 */
	void InitializeMenu();

	void SetPropertyPath(const TSharedRef<FPropertyPath>& InPropertyPath);

	/**
	 * Sets the reset to default delegate 
	 */
	FOverridesMenuBuilder& Set_ResetToDefault(FResetToDefault InResetToDefault);

	/**
	 * Resets the related Property or Component
	 */
	virtual void ResetWidget() override;
	bool CanResetToDefault() const;
	bool IsResetToDefaultVisible() const;

	void RemoveComponent();
	bool CanRemoveComponent() const;
	void OpenDataRecoveryTool() const;

	bool IsDataRecoveryToolVisible() const;


private:
	/**
	* The function to call clear override w/o manual interaction via the details panel. Needed for an automation.
	*/
	void OnClearOverrideRequested(UObject* Object, TSharedPtr<FPropertyPath> PropertyPath);

	/**
	 * The UToolMenu providing the context menu
	 */
	TWeakObjectPtr<UToolMenu> ToolMenu;

	TWeakPtr<FEntityDetailsDisplayManager> DisplayManager;

	/**
	 * A delegate for resetting the active property row
	 */
	FResetToDefault ResetToDefault;

	/**
	* if true, this override menu is for a Category, rather than a property
	*/
	bool bIsCategoryOverride;

	/**
	 * The object that will be queried for its override state
	 */
	TWeakObjectPtr<UObject> Object;

	TSharedPtr<FPropertyPath> PropertyPath;

};

