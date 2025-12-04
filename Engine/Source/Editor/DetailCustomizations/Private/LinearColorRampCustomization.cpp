// Copyright Epic Games, Inc. All Rights Reserved.

#include "Customizations/LinearColorRampCustomization.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "SColorGradientEditor.h"
#include "Curves/LinearColorRamp.h"
#include "DetailWidgetRow.h"

TSharedRef<IPropertyTypeCustomization> FLinearColorRampCustomization::MakeInstance()
{
	return MakeShareable(new FLinearColorRampCustomization);
}

void FLinearColorRampCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	if (const FStructProperty* const StructProperty = CastField<FStructProperty>(PropertyHandle->GetProperty()))
	{
		if (StructProperty->Struct == FLinearColorRamp::StaticStruct())
		{
			void* Data = nullptr;

			if (PropertyHandle->GetValueData(Data) == FPropertyAccess::Success)
			{
				FLinearColorRamp* ColorRamp = reinterpret_cast<FLinearColorRamp*>(Data);

				TSharedPtr<SColorGradientEditor> GradientEditor;

				HeaderRow
					[
						SAssignNew(GradientEditor, SColorGradientEditor)
							.ViewMinInput(0.0f)
							.ViewMaxInput(1.0f)
							.ClampStopsToViewRange(true)
					];

				GradientEditor->SetCurveOwner(ColorRamp);
			}
		}
	}
}


