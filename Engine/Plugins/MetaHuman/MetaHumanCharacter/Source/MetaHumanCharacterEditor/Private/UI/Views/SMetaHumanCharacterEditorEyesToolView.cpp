// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorEyesToolView.h"

#include "MetaHumanCharacterEditorStyle.h"
#include "Tools/MetaHumanCharacterEditorEyesTool.h"
#include "UI/Widgets/SMetaHumanCharacterEditorTileView.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorEyesToolView"

void SMetaHumanCharacterEditorEyesToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorEyesTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorEyesToolView::GetToolProperties() const
{
	const UMetaHumanCharacterEditorEyesTool* EyesTool = Cast<UMetaHumanCharacterEditorEyesTool>(Tool);
	return IsValid(EyesTool) ? EyesTool->GetEyesToolProperties() : nullptr;
}

void SMetaHumanCharacterEditorEyesToolView::MakeToolView()
{
	if (ToolViewScrollBox.IsValid())
	{
		ToolViewScrollBox->AddSlot()
			.VAlign(VAlign_Top)
			[
				SNew(SVerticalBox)

				// TODO: Re-enable when preset definitions are in place
				// + SVerticalBox::Slot()
				// .Padding(4.f)
				// .AutoHeight()
				// [
				// 	CreateEyesToolViewPresetsSection()
				// ]

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateEyesToolViewIrisSection()
				]

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateEyesToolViewScleraSection()
				]
			];
	}
}

TSharedRef<SWidget> SMetaHumanCharacterEditorEyesToolView::CreateEyesToolViewPresetsSection()
{
	UMetaHumanCharacterEditorEyesToolProperties* EyesToolProperties = Cast<UMetaHumanCharacterEditorEyesToolProperties>(GetToolProperties());
	void* PresetsProperties = IsValid(EyesToolProperties) ? &EyesToolProperties->Presets : nullptr;
	if (!PresetsProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* TypeProperty = FMetaHumanCharacterPresetsEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterPresetsEyesProperties, Type));

	const TSharedRef<SWidget> PresetsSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("PresetsSectionLabel", "Presets"))
		.Content()
		[
			SNew(SVerticalBox)

			// Presets tile view section
			+SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.Padding(4.f)
			.AutoHeight()
			[
				SNew(SMetaHumanCharacterEditorTileView<EMetaHumanCharacterEyesPresetType>)
				.OnGetSlateBrush(this, &SMetaHumanCharacterEditorEyesToolView::GetPresetsSectionBrush)
				.OnSelectionChanged(this, &SMetaHumanCharacterEditorEyesToolView::OnEnumPropertyValueChanged, TypeProperty, PresetsProperties)
				.InitiallySelectedItem(EyesToolProperties->Presets.Type)
				.ExcludedItems({ EMetaHumanCharacterEyesPresetType::None })
			]
		];

	return PresetsSectionWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorEyesToolView::CreateEyesToolViewIrisSection()
{
	UMetaHumanCharacterEditorEyesToolProperties* EyesToolProperties = Cast<UMetaHumanCharacterEditorEyesToolProperties>(GetToolProperties());
	void* IrisProperties = IsValid(EyesToolProperties) ? &EyesToolProperties->Iris : nullptr;
	if (!IrisProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* EyeProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, Eye));
	FProperty* BaseColorUProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, BaseColorU));
	FProperty* BaseColorVProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, BaseColorV));
	FProperty* DetailColorUProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, DetailColorU));
	FProperty* DetailColorVProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, DetailColorV));
	FProperty* BlendMethodProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, BlendMethod));
	FProperty* ColorBalanceProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, ColorBalance));
	FProperty* ColorBalanceSmoothnessProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, ColorBalanceSmoothness));
	FProperty* IrisSizeProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, IrisSize));
	FProperty* IrisSaturationProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, IrisSaturation));
	FProperty* LimbusDarknessProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, LimbusDarkness));
	FProperty* IrisTypeProperty = FMetaHumanCharacterIrisEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterIrisEyesProperties, IrisType));

	const TSharedRef<SWidget> IrisSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("IrisSectionLabel", "Iris"))
		.Content()
		[
			SNew(SVerticalBox)

			// Eye combo box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyComboBoxWidget<EMetaHumanCharacterEyesSelectionType>(TEXT("Eye"), EyesToolProperties->Iris.Eye, EyeProperty, IrisProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// BaseColor color picker section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Base Color U"), BaseColorUProperty, IrisProperties)
			]

			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Base Color V"), BaseColorVProperty, IrisProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// DetailColor color picker section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Detail Color U"), DetailColorUProperty, IrisProperties)
			]

			// DetailColor color picker section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Detail Color V"), DetailColorVProperty, IrisProperties)
			]

			// BlendMethod combo box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyComboBoxWidget<EMetaHumanCharacterEyesBlendMethod>(TEXT("Blend Method"), EyesToolProperties->Iris.BlendMethod, BlendMethodProperty, IrisProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// ColorBalance spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Color Balance"), ColorBalanceProperty, IrisProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// ColorBalanceSmoothness spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Color Smoothness"), ColorBalanceSmoothnessProperty, IrisProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// IrisSize spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Iris Size"), IrisSizeProperty, IrisProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// IrisSaturation spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Iris Saturation"), IrisSaturationProperty, IrisProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// LimbusDarkness spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Limbus Darkness"), LimbusDarknessProperty, IrisProperties)
			]


			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Type tile view section
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.Padding(4.f)
			.AutoHeight()
			[
				SNew(SMetaHumanCharacterEditorTileView<EMetaHumanCharacterEyesIrisType>)
				.OnGetSlateBrush(this, &SMetaHumanCharacterEditorEyesToolView::GetIrisSectionBrush)
				.OnSelectionChanged(this, &SMetaHumanCharacterEditorEyesToolView::OnEnumPropertyValueChanged, IrisTypeProperty, IrisProperties)
				.InitiallySelectedItem(EyesToolProperties->Iris.IrisType)
			]
		];

	return IrisSectionWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorEyesToolView::CreateEyesToolViewScleraSection()
{
	UMetaHumanCharacterEditorEyesToolProperties* EyesToolProperties = Cast<UMetaHumanCharacterEditorEyesToolProperties>(GetToolProperties());
	void* ScleraProperties = IsValid(EyesToolProperties) ? &EyesToolProperties->Sclera : nullptr;
	if (!ScleraProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* EyeProperty = FMetaHumanCharacterScleraEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterScleraEyesProperties, Eye));
	FProperty* TintProperty = FMetaHumanCharacterScleraEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterScleraEyesProperties, Tint));
	FProperty* BrightnessProperty = FMetaHumanCharacterScleraEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterScleraEyesProperties, Brightness));
	FProperty* ScleraRotationProperty = FMetaHumanCharacterScleraEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterScleraEyesProperties, ScleraRotation));
	FProperty* VascularityProperty = FMetaHumanCharacterScleraEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterScleraEyesProperties, Vascularity));
	FProperty* VeinsRotationProperty = FMetaHumanCharacterScleraEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterScleraEyesProperties, VeinsRotation));

	const TSharedRef<SWidget> ScleraSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("ScleraSectionLabel", "Sclera"))
		.Content()
		[
			SNew(SVerticalBox)

			// Eye combo box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyComboBoxWidget<EMetaHumanCharacterEyesSelectionType>(TEXT("Eye"), EMetaHumanCharacterEyesSelectionType::Both, EyeProperty, ScleraProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Tint color picker section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyColorPickerWidget(TEXT("Tint"), TintProperty, ScleraProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Brightness spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Brightness"), BrightnessProperty, ScleraProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// ScleraRotation spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Sclera Rotation"), ScleraRotationProperty, ScleraProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Vascularity spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Vascularity"), VascularityProperty, ScleraProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// VeinsRotation spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Veins Rotation"), VeinsRotationProperty, ScleraProperties)
			]
		];

	return ScleraSectionWidget;
}

void SMetaHumanCharacterEditorEyesToolView::OnEyeTypeSelectionChanged(uint8 InItem)
{
	UMetaHumanCharacterEditorEyesToolProperties* EyesToolProperties = Cast<UMetaHumanCharacterEditorEyesToolProperties>(GetToolProperties());
	void* ScleraProperties = IsValid(EyesToolProperties) ? &EyesToolProperties->Sclera : nullptr;

	FProperty* EyeProperty = FMetaHumanCharacterScleraEyesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterScleraEyesProperties, Eye));
	if (ScleraProperties && EyeProperty)
	{
		OnEnumPropertyValueChanged(InItem, EyeProperty, ScleraProperties);
	}
}

const FSlateBrush* SMetaHumanCharacterEditorEyesToolView::GetPresetsSectionBrush(uint8 InItem)
{
	const FString PresetsMaskName = StaticEnum<EMetaHumanCharacterEyesPresetType>()->GetAuthoredNameStringByValue(InItem);
	const FString PresetsMaskBrushName = FString::Format(TEXT("Eyes.Presets.{0}"), { PresetsMaskName });
	return FMetaHumanCharacterEditorStyle::Get().GetBrush(*PresetsMaskBrushName);
}

const FSlateBrush* SMetaHumanCharacterEditorEyesToolView::GetIrisSectionBrush(uint8 InItem)
{
	const FString IrisMaskName = StaticEnum<EMetaHumanCharacterEyesIrisType>()->GetAuthoredNameStringByValue(InItem);
	const FString IrisMaskBrushName = FString::Format(TEXT("Eyes.Iris.{0}"), { IrisMaskName });
	return FMetaHumanCharacterEditorStyle::Get().GetBrush(*IrisMaskBrushName);
}

#undef LOCTEXT_NAMESPACE
