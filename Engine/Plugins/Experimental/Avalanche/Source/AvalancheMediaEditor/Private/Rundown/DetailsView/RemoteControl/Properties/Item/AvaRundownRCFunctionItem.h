// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaRundownRCFieldItem.h"

class FReply;

class FAvaRundownRCFunctionItem : public FAvaRundownRCFieldItem
{
public:
	//~ Begin FAvaRundownRCFieldItem
	virtual TSharedPtr<SWidget> GetValueWidget() const override;
	//~ End FAvaRundownRCFieldItem

private:
	FReply OnFunctionButtonClicked() const;
};
