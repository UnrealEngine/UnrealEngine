// Copyright Epic Games, Inc. All Rights Reserved.

#include "BindableValue/UAFFunctionCallCustomization.h"

#include "AnimNextFunctionReferenceDetails.h"
#include "BindableValue/UAFFunctionCall.h"
#include "DetailWidgetRow.h"
#include "PropertyHandle.h"

namespace UE::UAF::Editor
{

void FUAFFunctionCallCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	const TSharedRef<IPropertyHandle> FunctionHandle = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FUAFFunctionCall, Function)).ToSharedRef();

	FunctionCustomization = MakeShared<FAnimNextFunctionReferenceDetails>();
	FunctionCustomization->CustomizeHeader(FunctionHandle, InHeaderRow, InCustomizationUtils);

	// The picker would otherwise name the row after the reference inside the call.
	InHeaderRow.NameContent()
	[
		InPropertyHandle->CreatePropertyNameWidget()
	];
}

} // namespace UE::UAF::Editor
