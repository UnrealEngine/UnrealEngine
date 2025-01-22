// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaRundownRCFieldItem.h"
#include "IDetailTreeNode.h"

struct FRemoteControlProperty;

class FAvaRundownRCDetailTreeNodeItem : public FAvaRundownRCFieldItem
{
	friend class FAvaRundownRCFieldItem;

public:
	static TSharedPtr<FAvaRundownRCDetailTreeNodeItem> CreateItem(const TSharedRef<SAvaRundownPageRemoteControlProps>& InPropertyPanel
		, const TSharedRef<FRemoteControlProperty>& InPropertyEntity
		, bool bInControlled);

	void Initialize(TSharedPtr<IDetailTreeNode> InDetailTreeNode);

	//~ Begin FAvaRundownRCFieldItem
	virtual TSharedPtr<SWidget> GetNameWidget() const override;
	virtual TSharedPtr<SWidget> GetValueWidget() const override;
	//~ End FAvaRundownRCFieldItem

private:
	void RefreshChildren();

	TSharedPtr<IDetailTreeNode> DetailTreeNode;

	FNodeWidgets NodeWidgets;
};
