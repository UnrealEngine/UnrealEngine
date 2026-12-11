// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customizations/LinearColorRampCustomization.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "SColorGradientEditor.h"
#include "Curves/LinearColorRamp.h"
#include "DetailWidgetRow.h"

FLinearColorRampCustomization::FLinearColorRampCustomization(const FLinearColorRampCustomizationArgs InArgs)
	: Args(InArgs)
{
}

TSharedRef<IPropertyTypeCustomization> FLinearColorRampCustomization::MakeInstance()
{
	return MakeShared<FLinearColorRampCustomization>();
}

TSharedRef<IPropertyTypeCustomization> FLinearColorRampCustomization::MakeInstance(const FLinearColorRampCustomizationArgs InArgs)
{
	return MakeShared<FLinearColorRampCustomization>(InArgs);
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

				// A property can hide the opacity row itself with HideAlphaChannel (as for color properties), whichever details panel shows it
				const bool bWithAlphaChannel = Args.bWithAlphaChannel && !PropertyHandle->HasMetaData(TEXT("HideAlphaChannel"));

				// The built-in preset (Curves/ColorRampPresets.h) the property's owner starts it with, for "Reset to Default"
				const FName DefaultPreset = PropertyHandle->HasMetaData(TEXT("ColorRampDefaultPreset"))
					? FName(*PropertyHandle->GetMetaData(TEXT("ColorRampDefaultPreset")))
					: NAME_None;

				HeaderRow
					[
						SAssignNew(GradientEditor, SColorGradientEditor)
							.ViewMinInput(0.0f)
							.ViewMaxInput(1.0f)
							.ClampStopsToViewRange(true)
							.WithAlphaChannel(bWithAlphaChannel)
							.DefaultPreset(DefaultPreset)
					];

				GradientEditor->SetCurveOwner(ColorRamp);
			}
		}
	}
}


