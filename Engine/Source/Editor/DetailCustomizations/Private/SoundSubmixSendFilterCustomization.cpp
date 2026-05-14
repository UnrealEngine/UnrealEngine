// Copyright Epic Games, Inc. All Rights Reserved.

#include "SoundSubmixSendFilterCustomization.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "Math/UnitConversion.h"
#include "PropertyHandle.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/NumericTypeInterface.h"
#include "Widgets/Input/SNumericEntryBox.h"

namespace
{
	const FName LPFCutoffFrequencyName(TEXT("LPFCutoffFrequency"));
	const FName HPFCutoffFrequencyName(TEXT("HPFCutoffFrequency"));

	// Build an SNumericEntryBox<float> for an Hz cutoff property with one
	// fractional digit forced via direct widget args. This bypasses the
	// SPropertyEditorNumeric default path that ignores
	// meta=(MaxFractionalDigits=...) on floats (because SNumericEntryBox /
	// SSpinBox unconditionally overwrite the TypeInterface's MaxFractionalDigits
	// with their own DefaultMaxFractionalDigits=6 during Construct).
	TSharedRef<SWidget> BuildCutoffValueWidget(TSharedRef<IPropertyHandle> CutoffHandle)
	{
		TSharedRef<TNumericUnitTypeInterface<float>> TypeInterface = MakeShared<TNumericUnitTypeInterface<float>>(EUnit::Hertz);
		TypeInterface->UserDisplayUnits = TypeInterface->FixedDisplayUnits = EUnit::Hertz;

		return SNew(SNumericEntryBox<float>)
			.AllowSpin(true)
			.MinValue(20.0f)
			.MaxValue(20000.0f)
			.MinSliderValue(20.0f)
			.MaxSliderValue(20000.0f)
			.Delta(0.1f)
			.MinFractionalDigits(1)
			.MaxFractionalDigits(1)
			.TypeInterface(TypeInterface)
			.Value_Lambda([CutoffHandle]() -> TOptional<float>
			{
				float Value = 0.0f;
				return CutoffHandle->GetValue(Value) == FPropertyAccess::Success ? TOptional<float>(Value) : TOptional<float>();
			})
			.OnValueChanged_Lambda([CutoffHandle](float NewValue)
			{
				CutoffHandle->SetValue(NewValue, EPropertyValueSetFlags::InteractiveChange);
			})
			.OnValueCommitted_Lambda([CutoffHandle](float NewValue, ETextCommit::Type)
			{
				CutoffHandle->SetValue(NewValue);
			})
			.IsEnabled_Lambda([CutoffHandle]()
			{
				return CutoffHandle->IsEditable();
			});
	}
}

TSharedRef<IPropertyTypeCustomization> FSoundSubmixSendFilterCustomization::MakeInstance()
{
	return MakeShareable(new FSoundSubmixSendFilterCustomization);
}

void FSoundSubmixSendFilterCustomization::CustomizeHeader(
	TSharedRef<IPropertyHandle> StructHandle,
	FDetailWidgetRow& HeaderRow,
	IPropertyTypeCustomizationUtils& Utils)
{
	// Default header — show struct name + summary value widget. Intentionally
	// avoid MarkHiddenByCustomization() and any LayoutBuilder.EditCategory
	// reach-through, both of which can trip UE-377883's stale IsCustomized
	// flag bug under certain child-property-change triggers.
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
		if (!Child.IsValid() || !Child->GetProperty())
		{
			continue;
		}

		const FName PropertyName = Child->GetProperty()->GetFName();
		if (PropertyName == LPFCutoffFrequencyName || PropertyName == HPFCutoffFrequencyName)
		{
			IDetailPropertyRow& Row = ChildBuilder.AddProperty(Child.ToSharedRef());
			Row.CustomWidget(/*bShowChildren=*/ false)
				.NameContent()
				[
					Child->CreatePropertyNameWidget()
				]
				.ValueContent()
				.MinDesiredWidth(125.0f)
				[
					BuildCutoffValueWidget(Child.ToSharedRef())
				];
		}
		else
		{
			ChildBuilder.AddProperty(Child.ToSharedRef());
		}
	}
}
