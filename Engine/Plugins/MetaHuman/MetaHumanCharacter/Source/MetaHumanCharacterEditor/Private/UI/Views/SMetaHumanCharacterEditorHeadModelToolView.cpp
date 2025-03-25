// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorHeadModelToolView.h"

#include "Algo/Find.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "Tools/MetaHumanCharacterEditorHeadModelTool.h"
#include "UI/Widgets/SMetaHumanCharacterEditorTileView.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorHeadModelToolView"

void SMetaHumanCharacterEditorHeadModelToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorHeadModelTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);

}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorHeadModelToolView::GetToolProperties() const
{
	TArray<UObject*> ToolProperties;
	const UMetaHumanCharacterEditorHeadModelTool* HeadModelTool = Cast<UMetaHumanCharacterEditorHeadModelTool>(Tool);
	if (IsValid(HeadModelTool))
	{
		constexpr bool bOnlyEnabled = true;
		ToolProperties = HeadModelTool->GetToolProperties(bOnlyEnabled);
	}

	UObject* const* SubToolProperties = Algo::FindByPredicate(ToolProperties,
		[](UObject* ToolProperty)
		{
			return IsValid(Cast<UMetaHumanCharacterHeadModelSubToolBase>(ToolProperty));
		});

	return SubToolProperties ? Cast<UInteractiveToolPropertySet>(*SubToolProperties) : nullptr;
}

void SMetaHumanCharacterEditorHeadModelToolView::MakeToolView()
{
	if (ToolViewScrollBox.IsValid())
	{
		ToolViewScrollBox->AddSlot()
			.VAlign(VAlign_Top)
			[
				SNew(SVerticalBox)

				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SAssignNew(EyelashesSubToolView, SVerticalBox)
					.Visibility(this, &SMetaHumanCharacterEditorHeadModelToolView::GetEyelashesSubToolViewVisibility)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SAssignNew(TeethSubToolView, SVerticalBox)
					.Visibility(this, &SMetaHumanCharacterEditorHeadModelToolView::GetTeethSubToolViewVisibility)
				]
			];

		MakeEyelashesSubToolView();
		MakeTeethSubToolView();

		Tool.Pin()->OnPropertySetsModified.AddSP(this, &SMetaHumanCharacterEditorHeadModelToolView::OnPropertySetsModified);
	}
}

void SMetaHumanCharacterEditorHeadModelToolView::OnPropertySetsModified()
{
	UMetaHumanCharacterHeadModelSubToolBase* EnabledSubToolProperties = Cast<UMetaHumanCharacterHeadModelSubToolBase>(GetToolProperties());
	if (EnabledSubToolProperties)
	{
		UMetaHumanCharacterEditorHeadModelTool* HeadTool = Cast<UMetaHumanCharacterEditorHeadModelTool>(Tool);
		if (HeadTool)
		{
			HeadTool->SetEnabledSubTool(EnabledSubToolProperties, true);

			TArray<UObject*> AllSubToolProperties = Tool->GetToolProperties(false);
			for (int32 Ind = 0; Ind < AllSubToolProperties.Num(); ++Ind)
			{
				if (AllSubToolProperties[Ind] != EnabledSubToolProperties)
				{
					UMetaHumanCharacterHeadModelSubToolBase* SubTool = Cast<UMetaHumanCharacterHeadModelSubToolBase>(AllSubToolProperties[Ind]);
					if (SubTool)
					{
						HeadTool->SetEnabledSubTool(SubTool, false);
					}
				}
			}
		}
	}
}


UInteractiveToolPropertySet* SMetaHumanCharacterEditorHeadModelToolView::GetEyelashesProperties() const
{
	UMetaHumanCharacterHeadModelEyelashesProperties* EyelashesToolProperties = nullptr;
	if (Tool.IsValid())
	{
		constexpr bool bOnlyEnabled = false;
		Tool->GetToolProperties(bOnlyEnabled).FindItemByClass<UMetaHumanCharacterHeadModelEyelashesProperties>(&EyelashesToolProperties);
	}

	return EyelashesToolProperties;
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorHeadModelToolView::GetTeethProperties() const
{
	UMetaHumanCharacterHeadModelTeethProperties* TeethToolProperties = nullptr;
	if (Tool.IsValid())
	{
		constexpr bool bOnlyEnabled = false;
		Tool->GetToolProperties(bOnlyEnabled).FindItemByClass<UMetaHumanCharacterHeadModelTeethProperties>(&TeethToolProperties);
	}

	return TeethToolProperties;
}

void SMetaHumanCharacterEditorHeadModelToolView::MakeEyelashesSubToolView()
{
	if (EyelashesSubToolView.IsValid())
	{
		EyelashesSubToolView->AddSlot()
			.AutoHeight()
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateEyelashesSubToolViewStyleSection()
				]

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateEyelashesSubToolViewMaterialSection()
				]
			];
	}
}

void SMetaHumanCharacterEditorHeadModelToolView::MakeTeethSubToolView()
{
	if (TeethSubToolView.IsValid())
	{
		TeethSubToolView->AddSlot()
			.AutoHeight()
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateTeethSubToolViewParametersSection()
				]
			];
	}
}

TSharedRef<SWidget> SMetaHumanCharacterEditorHeadModelToolView::CreateEyelashesSubToolViewStyleSection()
{
	UMetaHumanCharacterHeadModelEyelashesProperties* HeadModelProperties = Cast<UMetaHumanCharacterHeadModelEyelashesProperties>(GetEyelashesProperties());
	FMetaHumanCharacterEyelashesProperties* EyelashesProperties = IsValid(HeadModelProperties) ? &HeadModelProperties->Eyelashes : nullptr;
	if (!EyelashesProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* TypeProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, Type));
	const TSharedRef<SWidget> EyelashesStyleWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("EyelashesStyleSectionLabel", "Style"))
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
		];

	return EyelashesStyleWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorHeadModelToolView::CreateEyelashesSubToolViewMaterialSection()
{
	UMetaHumanCharacterHeadModelEyelashesProperties* HeadModelProperties = Cast<UMetaHumanCharacterHeadModelEyelashesProperties>(GetEyelashesProperties());
	FMetaHumanCharacterEyelashesProperties* EyelashesProperties = IsValid(HeadModelProperties) ? &HeadModelProperties->Eyelashes : nullptr;
	if (!EyelashesProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* DyeColorProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, DyeColor));
	FProperty* MelaninProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, Melanin));
	FProperty* RednessProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, Redness));
	FProperty* RoughnessProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, Roughness));
	FProperty* SaltAndPepperProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, SaltAndPepper));
	FProperty* LightnessProperty = FMetaHumanCharacterEyelashesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterEyelashesProperties, Lightness));

	const TSharedRef<SWidget> EyelashesMaterialWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("EyelashesMaterialSectionLabel", "Material"))
		.Content()
		[
			SNew(SVerticalBox)

			// Color color picker section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyColorPickerWidget(TEXT("Dye Color"), DyeColorProperty, EyelashesProperties)
			]

			// TODO: Replace Melanin and Redness with a color picker similar to the Skin Tone one
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Melanin"), MelaninProperty, EyelashesProperties)
			]

			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Redness"), RednessProperty, EyelashesProperties)
			]

			// Roughness spin box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Roughness"), RoughnessProperty, EyelashesProperties)
			]

			// TODO: Salt&Pepper and Lightness are only used in the Groom materials, not in the cards
			// Reenable this when groom material overrides are supported
			// Salt&Pepper spin box section
			// + SVerticalBox::Slot()
			// .MinHeight(24.f)
			// .Padding(2.f, 0.f)
			// .AutoHeight()
			// [
			// 	CreatePropertySpinBoxWidget(TEXT("Salt & Pepper"), SaltAndPepperProperty, EyelashesProperties)
			// ]

			// Lightness spin box section
			// + SVerticalBox::Slot()
			// .MinHeight(24.f)
			// .Padding(2.f, 0.f)
			// .AutoHeight()
			// [
			// 	CreatePropertySpinBoxWidget(TEXT("Lightness"), LightnessProperty, EyelashesProperties)
			// ]
	];

	return EyelashesMaterialWidget;
}


TSharedRef<SWidget> SMetaHumanCharacterEditorHeadModelToolView::CreateTeethSubToolViewParametersSection()
{
	UMetaHumanCharacterHeadModelTeethProperties* HeadModelProperties = Cast<UMetaHumanCharacterHeadModelTeethProperties>(GetTeethProperties());
	FMetaHumanCharacterTeethProperties* TeethProperties = IsValid(HeadModelProperties) ? &HeadModelProperties->Teeth : nullptr;
	if (!TeethProperties)
	{
		return SNullWidget::NullWidget;
	}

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

	const TSharedRef<SWidget> TeetParametersWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("TeethParametersSectionLabel", "Parameters"))
		.Content()
		[
			SNew(SVerticalBox)

			// Color color picker section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyColorPickerWidget(TEXT("Color"), ColorProperty, TeethProperties)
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

	return TeetParametersWidget;
}

const FSlateBrush* SMetaHumanCharacterEditorHeadModelToolView::GetEyelashesSectionBrush(uint8 InItem)
{
	const FString EyelashesMaskName = StaticEnum<EMetaHumanCharacterEyelashesType>()->GetAuthoredNameStringByValue(InItem);
	const FString EyelashesMaskBrushName = FString::Format(TEXT("Eyelashes.{0}"), { EyelashesMaskName });
	return FMetaHumanCharacterEditorStyle::Get().GetBrush(*EyelashesMaskBrushName);
}

const FSlateBrush* SMetaHumanCharacterEditorHeadModelToolView::GetTeethSectionBrush(uint8 InItem)
{
	// TODO this doesn't exist yet
	const FString TeethMaskName = StaticEnum<EMetaHumanCharacterTeethType>()->GetAuthoredNameStringByValue(InItem);
	const FString TeethMaskBrushName = FString::Format(TEXT("Teeth.{0}"), { TeethMaskName });
	return FMetaHumanCharacterEditorStyle::Get().GetBrush(*TeethMaskBrushName);
}

EVisibility SMetaHumanCharacterEditorHeadModelToolView::GetEyelashesSubToolViewVisibility() const
{
	const bool bIsVisible = IsValid(Cast<UMetaHumanCharacterHeadModelEyelashesProperties>(GetToolProperties()));
	return bIsVisible ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SMetaHumanCharacterEditorHeadModelToolView::GetTeethSubToolViewVisibility() const
{
	const bool bIsVisible = IsValid(Cast<UMetaHumanCharacterHeadModelTeethProperties>(GetToolProperties()));
	return bIsVisible ? EVisibility::Visible : EVisibility::Collapsed;
}

#undef LOCTEXT_NAMESPACE
