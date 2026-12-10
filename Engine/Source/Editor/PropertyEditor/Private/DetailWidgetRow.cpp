// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DetailWidgetRow.h"
#include "PropertyEditorHelpers.h"

const float FDetailWidgetRow::DefaultValueMinWidth = 125.0f;
const float FDetailWidgetRow::DefaultValueMaxWidth = 125.0f;

const FName FDetailWidgetRow::FCustomMenuData::GetEntryName() const
{
	if (!EntryName.IsNone())
	{
		return EntryName;
	}
	
	return FName(Name.ToString().Replace(TEXT(" "), TEXT("")));
}

bool FResetToDefaultOverride::IsResetToDefaultVisible(TSharedPtr<IPropertyHandle> Property) const
{
	if (bForceShow)
	{
		return true;
	}

	if (bForceHide)
	{
		return false;
	}

	if (IsVisiblePropertyDelegate.IsBound())
	{
		return IsVisiblePropertyDelegate.Execute(Property);
	}

	if (IsVisibleAttribute.IsSet())
	{
		return IsVisibleAttribute.Get();
	}
	
	return false;
}

void FResetToDefaultOverride::OnResetToDefaultClicked(TSharedPtr<IPropertyHandle> PropertyHandle) const
{
	if (PropertyHandle.IsValid() && OnClickedPropertyDelegate.IsBound())
	{
		PropertyHandle->ExecuteCustomResetToDefault(*this);
	} 
	else
	{
		OnClickedDelegate.ExecuteIfBound();
	}
}
