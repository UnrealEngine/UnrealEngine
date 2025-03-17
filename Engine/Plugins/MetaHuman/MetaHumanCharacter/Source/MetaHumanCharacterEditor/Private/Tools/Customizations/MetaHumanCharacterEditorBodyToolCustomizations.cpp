// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Customizations/MetaHumanCharacterEditorBodyToolCustomizations.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailChildrenBuilder.h"
#include "DetailWidgetRow.h"
#include "PropertyCustomizationHelpers.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

TSharedRef<IDetailCustomization> FMetaHumanCharacterEditorBodyToolDetailCustomization::MakeInstance()
{
	return MakeShared<FMetaHumanCharacterEditorBodyToolDetailCustomization>();
}

void FMetaHumanCharacterEditorBodyToolDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	IDetailCategoryBuilder& BodyCategoryBuilder = InDetailBuilder.EditCategory(TEXT("Body"));

	UMetaHumanCharacterEditorBodyFitToolProperties* BodyToolProperties;
	if (!InDetailBuilder.GetSelectedObjects().IsEmpty())
	{
		BodyToolProperties = Cast<UMetaHumanCharacterEditorBodyFitToolProperties>(InDetailBuilder.GetSelectedObjects()[0].Get());
	}
	else
	{
		return;
	}

	TSharedPtr<IPropertyHandle> BodyConstraintsProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorBodyFitToolProperties, BodyConstraints));
	TSharedRef<FDetailArrayBuilder> BodyConstraintsBuilder = MakeShareable(new FDetailArrayBuilder(BodyConstraintsProperty.ToSharedRef(), false, false, false));

	BodyConstraintsBuilder->OnGenerateArrayElementWidget(FOnGenerateArrayElementWidget::CreateSP(this, &FMetaHumanCharacterEditorBodyToolDetailCustomization::GenerateBodyConstraintWidget));
	BodyCategoryBuilder.AddCustomBuilder(BodyConstraintsBuilder);
}

void FMetaHumanCharacterEditorBodyToolDetailCustomization::GenerateBodyConstraintWidget(TSharedRef<IPropertyHandle> PropertyHandle, int32 ArrayIndex, IDetailChildrenBuilder& ChildrenBuilder)
{
	IDetailPropertyRow& BodyConstraintRow = ChildrenBuilder.AddProperty(PropertyHandle);

	const TSharedPtr<IPropertyHandle> NameProperty = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterBodyConstraintProperties, Name));
	FName ConstraintName;
	NameProperty->GetValue(ConstraintName);

	TSharedPtr<IPropertyHandle> IsActiveProperty = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterBodyConstraintProperties, bIsActive));
	TSharedPtr<IPropertyHandle> TargetMeasurementProperty = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterBodyConstraintProperties, TargetMeasurement));
	TSharedPtr<IPropertyHandle> ActualMeasurementProperty = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterBodyConstraintProperties, ActualMeasurement));

	float TargetMin = 0.0f;
	float TargetMax = 200.0f;
	PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterBodyConstraintProperties, MinMeasurement))->GetValue(TargetMin);
	PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterBodyConstraintProperties, MaxMeasurement))->GetValue(TargetMax);

	const FResetToDefaultOverride ResetDefaultOverride = FResetToDefaultOverride::Create(TAttribute<bool>(false));
	BodyConstraintRow.OverrideResetToDefault(ResetDefaultOverride);
	BodyConstraintRow.ShowPropertyButtons(false);

	BodyConstraintRow.CustomWidget(false)
	.WholeRowContent()
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.HAlign(EHorizontalAlignment::HAlign_Left)
			.AutoWidth()
			.Padding(2)
			[
				SNew(STextBlock)
				.Font(FAppStyle::GetFontStyle(TEXT("BoldFont")))
				.Text(FText::FromName(ConstraintName))
			]
			+ SHorizontalBox::Slot()
			.HAlign(EHorizontalAlignment::HAlign_Left)
			.VAlign(EVerticalAlignment::VAlign_Bottom)
			.AutoWidth()
			.Padding(2)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
				.Text_Lambda([TargetMeasurementProperty, ActualMeasurementProperty]() {
					float TargetValue = 100.f, ActualValue = 100.f; 
					TargetMeasurementProperty->GetValue(TargetValue);
					ActualMeasurementProperty->GetValue(ActualValue);
					return FText::Format(LOCTEXT("MeasurementsLabel", "   Target: {0} Actual: {1}"), TargetValue, ActualValue);
				})
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(0.1f)
			[
				SNew( SProperty, IsActiveProperty )
				.ShouldDisplayName(false)
			]
			+ SHorizontalBox::Slot()
			.FillWidth(0.9f)
			[
				SNew(SSlider)
				.MinValue(TargetMin)
				.MaxValue(TargetMax)
				.RequiresControllerLock(false)
				.Value_Lambda([TargetMeasurementProperty]
				{
					float TargetValue = 100.f;
					TargetMeasurementProperty->GetValue(TargetValue);
					return TargetValue;
				})
				.OnValueChanged_Lambda([TargetMeasurementProperty, IsActiveProperty](float InValue)
				{
					TargetMeasurementProperty->SetValue(InValue);
					IsActiveProperty->SetValue(true);
				})
			]
		]
	];
}

#undef LOCTEXT_NAMESPACE