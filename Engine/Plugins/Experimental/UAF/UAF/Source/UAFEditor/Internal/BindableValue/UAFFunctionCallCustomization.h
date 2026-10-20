// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"

namespace UE::UAF::Editor
{

// Shows an FUAFFunctionCall as a function picker in its own row, so its function is not nested in a child row.
class FUAFFunctionCallCustomization : public IPropertyTypeCustomization
{
public:
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils) override {}

private:
	// Draws the function picker in the header row.
	// Kept alive here because the picker calls back into it.
	TSharedPtr<IPropertyTypeCustomization> FunctionCustomization;
};

} // namespace UE::UAF::Editor
