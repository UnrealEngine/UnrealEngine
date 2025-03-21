// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorHeadModelToolView.h"

#include "Algo/Find.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "Tools/MetaHumanCharacterEditorHeadModelTool.h"
#include "UI/Widgets/SMetaHumanCharacterEditorTileView.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "MetaHumanCharacter.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorHeadModelToolView"

void SMetaHumanCharacterEditorHeadModelToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorHeadModelTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorHeadModelToolView::GetToolProperties() const
{
	TArray<UObject*> ToolProperties;
	const UMetaHumanCharacterEditorHeadModelTool* HeadModelTool = Cast<UMetaHumanCharacterEditorHeadModelTool>(Tool);
	return IsValid(HeadModelTool) ? HeadModelTool->GetHeadModelProperties() : nullptr;
}

void SMetaHumanCharacterEditorHeadModelToolView::MakeToolView()
{
	if(ToolViewScrollBox.IsValid())
	{
		ToolViewScrollBox->AddSlot()
			.VAlign(VAlign_Top)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateConformToolViewEyelashesSection()
				]
			];
		ToolViewScrollBox->AddSlot()
			.VAlign(VAlign_Top)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateConformToolViewTeethSection()
				]
			];

	}
}

TSharedRef<SWidget> SMetaHumanCharacterEditorHeadModelToolView::CreateConformToolViewEyelashesSection()
{
	UMetaHumanCharacterEditorHeadModelToolProperties* HeadModelProperties = Cast<UMetaHumanCharacterEditorHeadModelToolProperties>(GetToolProperties());
	FMetaHumanCharacterEyelashesProperties* EyelashesProperties = IsValid(HeadModelProperties) ? &HeadModelProperties->Eyelashes : nullptr;
	if (!EyelashesProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* TypeProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, Type));
	FProperty* ColorProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, Color));
	FProperty* RoughnessProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, Roughness));
	FProperty* SaltAndPepperProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, SaltAndPepper));
	FProperty* LightnessProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, Lightness));

	const TSharedRef<SWidget> EyelashesSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("EyelashesSectionLabel", "Eyelashes"))
		.Content()
		[
			SNew(SVerticalBox)

			// Type combo box section
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.Padding(4.f)
			.AutoHeight()
			[
				SNew(SMetaHumanCharacterEditorTileView<EMetaHumanCharacterEyelashesType>)
				.OnGetSlateBrush(this, &SMetaHumanCharacterEditorHeadModelToolView::GetEyelashesSectionBrush)
				.OnSelectionChanged(this, &SMetaHumanCharacterEditorHeadModelToolView::OnEnumPropertyValueChanged, TypeProperty, static_cast<void*>(EyelashesProperties))
				.InitiallySelectedItem(EyelashesProperties->Type)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Color color picker section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyColorPickerWidget(TEXT("Color"), ColorProperty, EyelashesProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Roughness spin box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Roughness"), RoughnessProperty, EyelashesProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Salt&Pepper spin box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Salt & Pepper"), SaltAndPepperProperty, EyelashesProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Lightness spin box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Lightness"), LightnessProperty, EyelashesProperties)
			]
	];

	return EyelashesSectionWidget;
}

const FSlateBrush* SMetaHumanCharacterEditorHeadModelToolView::GetEyelashesSectionBrush(uint8 InItem)
{
	const FString EyelashesMaskName = StaticEnum<EMetaHumanCharacterEyelashesType>()->GetAuthoredNameStringByValue(InItem);
	const FString EyelashesMaskBrushName = FString::Format(TEXT("Eyelashes.{0}"), { EyelashesMaskName });
	return FMetaHumanCharacterEditorStyle::Get().GetBrush(*EyelashesMaskBrushName);
}

TSharedRef<SWidget> SMetaHumanCharacterEditorHeadModelToolView::CreateConformToolViewTeethSection()
{
	UMetaHumanCharacterEditorHeadModelToolProperties* HeadModelProperties = Cast<UMetaHumanCharacterEditorHeadModelToolProperties>(GetToolProperties());
	FMetaHumanCharacterTeethProperties* TeethProperties = IsValid(HeadModelProperties) ? &HeadModelProperties->Teeth : nullptr;
	if (!TeethProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* TypeProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, Type));
	FProperty* ColorProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, Color));
	FProperty* ToothLengthProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, ToothLength));
	FProperty* ToothSpacingProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, ToothSpacing));
	FProperty* UpperShiftProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, UpperShift));
	FProperty* LowerShiftProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, LowerShift));
	FProperty* OverbiteProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, Overbite));
	FProperty* OverjetProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, Overjet));
	FProperty* WornDownProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, WornDown));
	FProperty* PolycanineProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, Polycanine));
	FProperty* RecedingGumsProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, RecedingGums));
	FProperty* NarrownessProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, Narrowness));
	FProperty* VariationProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, Variation));
	FProperty* JawOpenProperty = FMetaHumanCharacterTeethProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTeethProperties, JawOpen));

	const TSharedRef<SWidget> TeethSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("TeethSectionLabel", "Teeth"))
		.Content()
		[
			SNew(SVerticalBox)

				// TODO basic placeholder

				// Type combo box section
				+ SVerticalBox::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				.Padding(4.f)
				.AutoHeight()
				[
					SNew(SMetaHumanCharacterEditorTileView<EMetaHumanCharacterTeethType>)
						.OnGetSlateBrush(this, &SMetaHumanCharacterEditorHeadModelToolView::GetTeethSectionBrush)
						.OnSelectionChanged(this, &SMetaHumanCharacterEditorHeadModelToolView::OnEnumPropertyValueChanged, TypeProperty, static_cast<void*>(TeethProperties))
						.InitiallySelectedItem(TeethProperties->Type)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SSeparator)
						.Thickness(1.f)
				]

				// Color color picker section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertyColorPickerWidget(TEXT("Color"), ColorProperty, TeethProperties)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SSeparator)
						.Thickness(1.f)
				]

				// ToothLength spin box section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Tooth Length"), ToothLengthProperty, TeethProperties)
				]

				// ToothSpacing spin box section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Tooth Spacing"), ToothSpacingProperty, TeethProperties)
				]

				// UpperShift spin box section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Upper Shift"), UpperShiftProperty, TeethProperties)
				]

				// LowerShift spin box section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Lower Shift"), LowerShiftProperty, TeethProperties)
				]

				// Overbite spin box section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Overbite"), OverbiteProperty, TeethProperties)
				]

				// Overjet spin box section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Overjet"), OverjetProperty, TeethProperties)
				]

				// WornDown spin box section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Worn Down"), WornDownProperty, TeethProperties)
				]

				// Polycanine spin box section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Polycanine"), PolycanineProperty, TeethProperties)
				]

				// RecedingGums spin box section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Receding Gums"), RecedingGumsProperty, TeethProperties)
				]

				// Narrowness spin box section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Narrowness"), NarrownessProperty, TeethProperties)
				]

				// Variation spin box section
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Variation"), VariationProperty, TeethProperties)
				]

				// JawOpen spin box section
				+SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertySpinBoxWidget(TEXT("Jaw Open"), JawOpenProperty, TeethProperties)
				]

		];

	return TeethSectionWidget;
}

const FSlateBrush* SMetaHumanCharacterEditorHeadModelToolView::GetTeethSectionBrush(uint8 InItem)
{
	// TODO this doesn't exist yet
	const FString TeethMaskName = StaticEnum<EMetaHumanCharacterTeethType>()->GetAuthoredNameStringByValue(InItem);
	const FString TeethMaskBrushName = FString::Format(TEXT("Teeth.{0}"), { TeethMaskName });
	return FMetaHumanCharacterEditorStyle::Get().GetBrush(*TeethMaskBrushName);
}


#undef LOCTEXT_NAMESPACE
