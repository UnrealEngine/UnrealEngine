// Copyright Epic Games, Inc. All Rights Reserved.

#include "SoundSubmixSendFilterCustomization.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "PropertyHandle.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"

TSharedRef<IPropertyTypeCustomization> FSoundSubmixSendFilterCustomization::MakeInstance()
{
	return MakeShareable(new FSoundSubmixSendFilterCustomization);
}

void FSoundSubmixSendFilterCustomization::CustomizeHeader(
	TSharedRef<IPropertyHandle> StructHandle,
	FDetailWidgetRow& HeaderRow,
	IPropertyTypeCustomizationUtils& Utils)
{
	HeaderRow
		.NameContent()  [ StructHandle->CreatePropertyNameWidget()  ]
		.ValueContent() [ StructHandle->CreatePropertyValueWidget() ];
}

void FSoundSubmixSendFilterCustomization::CustomizeChildren(
	TSharedRef<IPropertyHandle> StructHandle,
	IDetailChildrenBuilder& ChildBuilder,
	IPropertyTypeCustomizationUtils& Utils)
{
	uint32 NumChildren = 0;
	StructHandle->GetNumChildren(NumChildren);

	for (uint32 i = 0; i < NumChildren; ++i)
	{
		TSharedPtr<IPropertyHandle> Child = StructHandle->GetChildHandle(i);
		if (!Child.IsValid())
		{
			continue;
		}

		const FName PropertyName = Child->GetProperty()->GetFName();
		if (PropertyName == FName("LPFCutoffFrequency"))
		{
			// Stamp metadata onto the inner float property so the spinbox shows "Hz",
			// steps by 0.1 Hz, and rejects values below 20 Hz.
			// UHT rejects these on TOptional<float>, so we inject them here instead.
			if (FOptionalProperty* OptProp = CastField<FOptionalProperty>(Child->GetProperty()))
			{
				OptProp->GetValueProperty()->SetMetaData(TEXT("Units"), TEXT("Hz"));
				OptProp->GetValueProperty()->SetMetaData(TEXT("Delta"), TEXT("0.1"));
				OptProp->GetValueProperty()->SetMetaData(TEXT("ClampMin"), TEXT("20.0"));
			}
			ChildBuilder.AddProperty(Child.ToSharedRef());
		}
		else if (PropertyName == FName("HPFCutoffFrequency"))
		{
			if (FOptionalProperty* OptProp = CastField<FOptionalProperty>(Child->GetProperty()))
			{
				OptProp->GetValueProperty()->SetMetaData(TEXT("Units"), TEXT("Hz"));
				OptProp->GetValueProperty()->SetMetaData(TEXT("Delta"), TEXT("0.1"));
				OptProp->GetValueProperty()->SetMetaData(TEXT("ClampMin"), TEXT("20.0"));
			}
			ChildBuilder.AddProperty(Child.ToSharedRef());
		}
		else
		{
			ChildBuilder.AddProperty(Child.ToSharedRef());
		}
	}
}
