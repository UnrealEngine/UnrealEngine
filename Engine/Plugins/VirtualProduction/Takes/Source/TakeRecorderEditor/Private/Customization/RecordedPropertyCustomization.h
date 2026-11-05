// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Containers/UnrealString.h"

namespace UE::TakeRecorder
{
class FRecordedPropertyCustomization : public IPropertyTypeCustomization
{
	static const FString PropertyPathDelimiter;

	//~ Begin IPropertyTypeCustomization Interface
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils ) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils ) override
	{
		// Intentionally Left Blank, Child Customization was handled in the Header Row
	}
	//~ End IPropertyTypeCustomization Interface
};
}