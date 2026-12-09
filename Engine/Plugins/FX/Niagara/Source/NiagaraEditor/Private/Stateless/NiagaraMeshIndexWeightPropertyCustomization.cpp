// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stateless/NiagaraMeshIndexWeightPropertyCustomization.h"

#include "DetailWidgetRow.h"
#include "PropertyHandle.h"
#include "Stateless/Modules/NiagaraStatelessModule_MeshIndex.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NiagaraMeshIndexWeightPropertyCustomization"

namespace NiagaraMeshIndexWeightPropertyCustomizationPrivate
{
	static const FName NAME_Weight = GET_MEMBER_NAME_CHECKED(FNiagaraStatelessMeshIndexWeight, Weight);

	// Matches the runtime which treats an all zero weight list as uniform
	static TOptional<float> GetProbability(TSharedPtr<IPropertyHandle> WeightHandle, TSharedPtr<IPropertyHandle> ArrayHandle)
	{
		TSharedPtr<IPropertyHandleArray> Array = ArrayHandle.IsValid() ? ArrayHandle->AsArray() : nullptr;

		float Weight = 0.0f;
		uint32 NumElements = 0;
		if (!WeightHandle.IsValid() || !Array.IsValid() || WeightHandle->GetValue(Weight) != FPropertyAccess::Success || Array->GetNumElements(NumElements) != FPropertyAccess::Success || NumElements == 0)
		{
			return TOptional<float>();
		}

		float TotalWeight = 0.0f;
		for (uint32 ElementIndex = 0; ElementIndex < NumElements; ++ElementIndex)
		{
			TSharedPtr<IPropertyHandle> ElementWeightHandle = Array->GetElement(ElementIndex)->GetChildHandle(NAME_Weight);
			float ElementWeight = 0.0f;
			if (ElementWeightHandle.IsValid() && ElementWeightHandle->GetValue(ElementWeight) == FPropertyAccess::Success)
			{
				TotalWeight += FMath::Max(ElementWeight, 0.0f);
			}
		}

		return TotalWeight > 0.0f ? FMath::Max(Weight, 0.0f) / TotalWeight : 1.0f / float(NumElements);
	}

	static FText GetChanceText(TSharedPtr<IPropertyHandle> WeightHandle, TSharedPtr<IPropertyHandle> ArrayHandle)
	{
		const TOptional<float> Probability = GetProbability(WeightHandle, ArrayHandle);
		if (!Probability.IsSet())
		{
			return FText();
		}

		FNumberFormattingOptions FormattingOptions;
		FormattingOptions.MinimumFractionalDigits = 1;
		FormattingOptions.MaximumFractionalDigits = 1;
		return FText::Format(LOCTEXT("ChanceFormat", "Chance {0}"), FText::AsPercent(Probability.GetValue(), &FormattingOptions));
	}
}

TSharedRef<IPropertyTypeCustomization> FNiagaraMeshIndexWeightPropertyCustomization::MakeInstance()
{
	return MakeShared<FNiagaraMeshIndexWeightPropertyCustomization>();
}

void FNiagaraMeshIndexWeightPropertyCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	using namespace NiagaraMeshIndexWeightPropertyCustomizationPrivate;

	TSharedPtr<IPropertyHandle> MeshIndexHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FNiagaraStatelessMeshIndexWeight, MeshIndex));
	TSharedPtr<IPropertyHandle> WeightHandle = PropertyHandle->GetChildHandle(NAME_Weight);
	TSharedPtr<IPropertyHandle> ArrayHandle = PropertyHandle->GetParentHandle();
	if (!MeshIndexHandle.IsValid() || !WeightHandle.IsValid())
	{
		HeaderRow.NameContent()[ PropertyHandle->CreatePropertyNameWidget() ];
		return;
	}

	const FSlateFontInfo Font = FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont");

	HeaderRow
	.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.MinDesiredWidth(250.0f)
	.MaxDesiredWidth(TOptional<float>())
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(STextBlock).Font(Font).Text(LOCTEXT("MeshIndexLabel", "Mesh"))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 8.0f, 0.0f)
		[
			SNew(SBox).WidthOverride(50.0f)[ MeshIndexHandle->CreatePropertyValueWidget() ]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(STextBlock).Font(Font).Text(LOCTEXT("WeightLabel", "Weight"))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 8.0f, 0.0f)
		[
			SNew(SBox).WidthOverride(60.0f)[ WeightHandle->CreatePropertyValueWidget() ]
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Font(Font)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.ToolTipText(LOCTEXT("ChanceToolTip", "Chance of this mesh being selected, calculated from its weight divided by the sum of all weights. This is read only, change the weights to adjust it."))
			.Text(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateStatic(&GetChanceText, WeightHandle, ArrayHandle)))
		]
	];
}

void FNiagaraMeshIndexWeightPropertyCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
}

#undef LOCTEXT_NAMESPACE
