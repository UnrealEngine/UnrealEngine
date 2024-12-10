// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"

struct FGroomBindingAttributeSelection
{
	int32 SelectedBindingAttribute = INDEX_NONE;
	TArray<FName> BindingAttributeNames;
};

class FGroomBindingDetailsCustomization : public IDetailCustomization
{
public:
	/** Begin IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& LayoutBuilder) override;
	/** End IDetailCustomization interface */
	static TSharedRef<IDetailCustomization> MakeInstance();
	FGroomBindingAttributeSelection BindingAttributeSelection;
};

class FGroomCreateBindingDetailsCustomization : public IDetailCustomization
{
public:
	/** Begin IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& LayoutBuilder) override;
	/** End IDetailCustomization interface */
	static TSharedRef<IDetailCustomization> MakeInstance();
	FGroomBindingAttributeSelection BindingAttributeSelection;
};
