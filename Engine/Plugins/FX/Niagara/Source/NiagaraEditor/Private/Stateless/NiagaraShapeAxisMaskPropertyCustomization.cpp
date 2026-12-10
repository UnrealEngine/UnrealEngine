// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stateless/NiagaraShapeAxisMaskPropertyCustomization.h"

#include "DetailWidgetRow.h"
#include "PropertyHandle.h"
#include "Stateless/Modules/NiagaraStatelessModule_ShapeLocation.h"
#include "Widgets/SNiagaraBitmaskToggleRow.h"

#define LOCTEXT_NAMESPACE "NiagaraShapeAxisMaskPropertyCustomization"

namespace NiagaraShapeAxisMaskPropertyCustomizationPrivate
{
	// Per object values so a multi selection only shows undetermined when this bit differs
	static ECheckBoxState GetBitState(int32 BitIndex, TSharedPtr<IPropertyHandle> MaskHandle)
	{
		TArray<FString> PerObjectValues;
		if (MaskHandle->GetPerObjectValues(PerObjectValues) != FPropertyAccess::Success || PerObjectValues.IsEmpty())
		{
			return ECheckBoxState::Unchecked;
		}

		const int32 Bit = 1 << BitIndex;
		const bool bFirstSet = (FCString::Atoi(*PerObjectValues[0]) & Bit) != 0;
		for (const FString& Value : PerObjectValues)
		{
			if (((FCString::Atoi(*Value) & Bit) != 0) != bFirstSet)
			{
				return ECheckBoxState::Undetermined;
			}
		}
		return bFirstSet ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	static void SetBitState(int32 BitIndex, bool bIsSet, TSharedPtr<IPropertyHandle> MaskHandle)
	{
		TArray<FString> PerObjectValues;
		if (MaskHandle->GetPerObjectValues(PerObjectValues) != FPropertyAccess::Success)
		{
			return;
		}

		const int32 Bit = 1 << BitIndex;
		for (FString& Value : PerObjectValues)
		{
			const int32 Mask = FCString::Atoi(*Value);
			Value = LexToString(bIsSet ? (Mask | Bit) : (Mask & ~Bit));
		}
		MaskHandle->SetPerObjectValues(PerObjectValues);
	}
}

TSharedRef<IPropertyTypeCustomization> FNiagaraShapeAxisMaskPropertyCustomization::MakeInstance()
{
	return MakeShared<FNiagaraShapeAxisMaskPropertyCustomization>();
}

void FNiagaraShapeAxisMaskPropertyCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	using namespace NiagaraShapeAxisMaskPropertyCustomizationPrivate;

	TSharedPtr<IPropertyHandle> MaskHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FNiagaraStatelessShapeAxisMask, Mask));
	if (!MaskHandle.IsValid())
	{
		HeaderRow.NameContent()[ PropertyHandle->CreatePropertyNameWidget() ];
		return;
	}

	const FText AxisLabels[] = { LOCTEXT("PositiveX", "+X"), LOCTEXT("NegativeX", "-X"), LOCTEXT("PositiveY", "+Y"), LOCTEXT("NegativeY", "-Y"), LOCTEXT("PositiveZ", "+Z"), LOCTEXT("NegativeZ", "-Z") };

	TArray<SNiagaraBitmaskToggleRow::FBit> Bits;
	for (const FText& AxisLabel : AxisLabels)
	{
		Bits.Add({ AxisLabel, FText::Format(LOCTEXT("AxisToolTip", "Allow spawning on the {0} side. Disabling both sides of an axis flattens the shape onto that plane."), AxisLabel) });
	}

	HeaderRow
	.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SNew(SNiagaraBitmaskToggleRow)
		.Bits(Bits)
		.OnGetBitState_Static(&GetBitState, MaskHandle)
		.OnBitChanged_Static(&SetBitState, MaskHandle)
	];
}

void FNiagaraShapeAxisMaskPropertyCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
}

#undef LOCTEXT_NAMESPACE
