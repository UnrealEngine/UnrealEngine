// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationToolItem.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::Sequencer::NavigationTool
{

/** Item Class that represents a UObject */
class SEQUENCER_API FNavigationToolObject
	: public FNavigationToolItem
{
public:
	UE_NAVIGATIONTOOL_INHERITS_WITH_SUPER(FNavigationToolObject
		, FNavigationToolItem);

	FNavigationToolObject(INavigationTool& InTool
		, const FNavigationToolItemPtr& InParentItem
		, UObject* const InObject
		, const FNavigationToolItemWeakPtr& InWeakReferencingItem = nullptr
		, const FString& InReferencingId = FString());

	//~ Begin INavigationToolItem
	virtual bool IsItemValid() const override;
	virtual void Select(FNavigationToolScopedSelection& InSelection) const override;
	virtual bool IsSelected(const FNavigationToolScopedSelection& InSelection) const override;
	virtual void OnSelect() override;
	virtual void OnDoubleClick() override;
	virtual FText GetDisplayName() const override;
	virtual FText GetClassName() const override;
	virtual FSlateIcon GetIcon() const override;
	virtual FText GetIconTooltipText() const override;
	virtual bool IsAllowedInTool() const override;
	virtual void OnObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap, bool bRecursive) override;
	//~ End INavigationToolItem

	UObject* GetObject() const;
	void SetObject(UObject* InObject);

protected:
	//~Begin FNavigationToolItem
	virtual FNavigationToolItemId CalculateItemId() const override;
	//~End FNavigationToolItem
	
	virtual void SetObject_Impl(UObject* InObject);

	TWeakObjectPtr<> WeakObject;

	FNavigationToolItemWeakPtr WeakReferencingItem;
	FString ReferencingId;
};

}
