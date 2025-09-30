// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "PropertyHandle.h"

//////////////////////////////////////////////////////////////////////////
// FSettingsEditorCustomization

struct FInstancedPropertyBag;

class FSettingsEditorCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();
	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailLayoutBuilder) override;
	virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder) override;

private:
	void OnResetToDefault(TSharedPtr<IPropertyHandle> InHandle);
	bool IsResetToDefaultVisible(TSharedPtr<IPropertyHandle> InHandle);

	// Cache the latest default property values
	void ResetDefaultPropertyValues(IDetailLayoutBuilder& InDetailLayoutBuilder, UObject* SettingsObject);

	TMap<FName, FString> DefaultPropertyValues;
	TWeakPtr<IDetailLayoutBuilder> DetailBuilderPtr;
};
