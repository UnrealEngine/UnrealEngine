// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationToolObject.h"

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolObjectReference;

/**
 * Object Item that will be shared across multiple objects (e.g. Materials).
 * This is not an Item added directly to the Navigation Tool directly but rather shown through its Reference Items.
 * 
 * For Example, for a given material that is used across multiple Items,
 * the Material Object itself would be considered a FNavigationToolSharedObject
 * but the actual Item in the Navigation Tool shown will be a FNavigationToolObjectReference.
 * 
 * @see FNavigationToolObjectReference
 */
class SEQUENCER_API FNavigationToolSharedObject : public FNavigationToolObject
{
public:
	UE_NAVIGATIONTOOL_INHERITS_WITH_SUPER(FNavigationToolSharedObject, FNavigationToolObject);

	FNavigationToolSharedObject(INavigationTool& InTool
		, const FNavigationToolItemPtr& InParentItem
		, UObject* const InObject);

	//~ Begin INavigationToolItem
	virtual bool IsAllowedInTool() const override { return false; }
	virtual bool CanBeTopLevel() const override { return false; }
	//~ End INavigationToolItem
	
	void AddReference(const TSharedRef<FNavigationToolObjectReference>& InObjectReference);
	
	void RemoveReference(const TSharedRef<FNavigationToolObjectReference>& InObjectReference);

	TArray<FNavigationToolItemPtr> GetObjectReferences() const;

private:
	TArray<TWeakPtr<FNavigationToolObjectReference>> ObjectReferences;
};

/**
 * Reference Item of FNavigationToolSharedObject that holds an Object that is likely used across other items in the Navigation Tool.
 * @see FNavigationToolSharedObject
 */
class SEQUENCER_API FNavigationToolObjectReference : public FNavigationToolObject
{
public:
	UE_NAVIGATIONTOOL_INHERITS_WITH_SUPER(FNavigationToolObjectReference, FNavigationToolObject);

	FNavigationToolObjectReference(INavigationTool& InTool
		, const FNavigationToolItemPtr& InParentItem
		, UObject* InObject
		, const FNavigationToolItemPtr& InReferencingItem
		, const FString& InReferenceId);
	
	//~ Begin INavigationToolItem
	virtual void OnItemRegistered() override;
	virtual void OnItemUnregistered() override;
	virtual bool IsItemValid() const override;
	virtual FText GetDisplayName() const override;
	//~ End INavigationToolItem

	FNavigationToolItemPtr GetReferencingItem() const { return ReferencingItemWeak.Pin(); }
	
protected:
	//~Begin FNavigationToolItem
	virtual FNavigationToolItemId CalculateItemId() const override;
	//~End FNavigationToolItem
	
	/** The item referencing the object (e.g. a Component item holding reference of a Material) */
	FNavigationToolItemWeakPtr ReferencingItemWeak;
	
	/**
	 * Id to distinguish the reference from other references held by the same Referencing Item.
	 * This reference Id can be the for example a slot index of the material in a primitive component
	 * or can be the uproperty name of the variable holding the reference
	 */
	FString ReferenceId;
};

}
