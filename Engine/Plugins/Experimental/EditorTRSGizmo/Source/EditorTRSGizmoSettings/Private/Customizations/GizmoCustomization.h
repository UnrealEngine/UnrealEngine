// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "Misc/Attribute.h"

class IPropertyHandle;

class FTransformGizmoEditorSettingsCustomizationBase
	: public IDetailCustomization
{
public:
	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;

protected:
	void HideAllProperties(IDetailLayoutBuilder& InDetailBuilder);
	void IsolateCategory(IDetailLayoutBuilder& InDetailBuilder, const TSharedRef<IPropertyHandle>& InContainerProperty, const FName InCategoryName);	

	bool IsResetToDefaultVisible(TSharedPtr<IPropertyHandle> InPropertyHandle) const;

	void OnResetToDefault(TSharedPtr<IPropertyHandle> InPropertyHandle);

	virtual FName GetIsolatedPropertyName() const = 0;
	virtual FName GetIsolatedCategoryName() const = 0;
	virtual const UScriptStruct* GetIsolatedStructType() const = 0;
	virtual const void* GetDefaultValue() const = 0;

	TAttribute<bool> IsPropertyEnabledAttribute;
};
