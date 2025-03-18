// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorSkinToolView.h"

#include "IDetailsView.h"
#include "InteractiveTool.h"
#include "IStructureDetailsView.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Tools/MetaHumanCharacterEditorSkinTool.h"
#include "UI/Widgets/SMetaHumanCharacterEditorAccentRegionsPanel.h"
#include "UI/Widgets/SMetaHumanCharacterEditorSkinTonePicker.h"
#include "UI/Widgets/SMetaHumanCharacterEditorTileView.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "UObject/StructOnScope.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorSkinToolView"

void SMetaHumanCharacterEditorSkinToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorSkinTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorSkinToolView::GetToolProperties() const
{
	const UMetaHumanCharacterEditorSkinTool* SkinTool = Cast<UMetaHumanCharacterEditorSkinTool>(Tool);
	return IsValid(SkinTool) ? SkinTool->GetSkinToolProperties() : nullptr;
}

void SMetaHumanCharacterEditorSkinToolView::MakeToolView()
{
	if (ToolViewScrollBox.IsValid())
	{
		ToolViewScrollBox->AddSlot()
			.VAlign(VAlign_Top)
			[
				SNew(SVerticalBox)

				+SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateSkinToolViewPreviewMaterialSection()
				]

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateSkinToolViewSkinSection()
				]

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateSkinToolViewFrecklesSection()
				]

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateSkinToolViewAccentsSection()
				]

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateSkinToolViewTextureOverridesSection()
				]
			];
	}
}

void SMetaHumanCharacterEditorSkinToolView::NotifyPreChange(FProperty* PropertyAboutToChange)
{
	OnPreEditChangeProperty(PropertyAboutToChange, PropertyAboutToChange->GetName());
}

void SMetaHumanCharacterEditorSkinToolView::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	const bool bIsInteractive = PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive;
	OnPostEditChangeProperty(PropertyThatChanged, bIsInteractive);
}

TSharedRef<SWidget> SMetaHumanCharacterEditorSkinToolView::CreateSkinToolViewPreviewMaterialSection()
{
	UMetaHumanCharacterEditorSkinToolProperties* SkinToolProperties = Cast<UMetaHumanCharacterEditorSkinToolProperties>(GetToolProperties());
	if (!SkinToolProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* PreviewMaterialProperty = UMetaHumanCharacterEditorSkinToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorSkinToolProperties, PreviewMaterialType));

	const TSharedRef<SWidget> PreviewMaterialSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("PreviewMaterialSectionLabel", "Preview Material"))
		.Content()
		[
			SNew(SVerticalBox)

			// Preview Material section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyComboBoxWidget<EMetaHumanCharacterSkinPreviewMaterial>(TEXT("Preview Material"), SkinToolProperties->PreviewMaterialType, PreviewMaterialProperty, SkinToolProperties)
			]
		];

	return PreviewMaterialSectionWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorSkinToolView::CreateSkinToolViewSkinSection()
{
	UMetaHumanCharacterEditorSkinToolProperties* SkinToolProperties = Cast<UMetaHumanCharacterEditorSkinToolProperties>(GetToolProperties());
	void* SkinProperties = IsValid(SkinToolProperties) ? &SkinToolProperties->Skin : nullptr;
	if (!SkinProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* UProperty = FMetaHumanCharacterSkinProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterSkinProperties, U));
	FProperty* VProperty = FMetaHumanCharacterSkinProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterSkinProperties, V));
	FProperty* BodyTextureIndexProperty = FMetaHumanCharacterSkinProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterSkinProperties, TextureIndex));
	FProperty* TextureProperty = FMetaHumanCharacterSkinProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterSkinProperties, Texture));
	FProperty* ContrastProperty = FMetaHumanCharacterSkinProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterSkinProperties, Contrast));
	FProperty* RoughnessProperty = FMetaHumanCharacterSkinProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterSkinProperties, Roughness));

	const TSharedRef<SWidget> SkinSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("SkinSectionLabel", "Skin"))
		.Content()
		[
			SNew(SVerticalBox)
			.IsEnabled(this, &SMetaHumanCharacterEditorSkinToolView::IsEditEnabled)

			// Skin Tone Picker section
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.MinHeight(24.f)
			.Padding(2.f)
			.AutoHeight()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Center)
				.Padding(10.f, 0.f)
				.FillWidth(.3f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("SkinColorLabel", "Color"))
					.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
				]

				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				.Padding(8.f, 2.f, 80.f, 2.f)
				.FillWidth(.7f)
				[
					SNew(SMetaHumanCharacterEditorSkinTonePicker)
					.IsEnabled(this, &SMetaHumanCharacterEditorSkinToolView::IsEditEnabled)
					.U(this, &SMetaHumanCharacterEditorSkinToolView::GetFloatPropertyValue, UProperty, SkinProperties)
					.V(this, &SMetaHumanCharacterEditorSkinToolView::GetFloatPropertyValue, VProperty, SkinProperties)
					.OnSkinUVChanged(this, &SMetaHumanCharacterEditorSkinToolView::OnSkinUVChanged)
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[ 
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Body texture index section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Texture Index"), BodyTextureIndexProperty, SkinProperties, 4)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[ 
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Texture spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Texture"), TextureProperty, SkinProperties, 4)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Contrast spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Contrast"), ContrastProperty, SkinProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Roughness spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Roughness"), RoughnessProperty, SkinProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]
		];

	return SkinSectionWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorSkinToolView::CreateSkinToolViewFrecklesSection()
{
	UMetaHumanCharacterEditorSkinToolProperties* SkinToolProperties = Cast<UMetaHumanCharacterEditorSkinToolProperties>(GetToolProperties());
	void* FrecklesProperties = IsValid(SkinToolProperties) ? &SkinToolProperties->Freckles : nullptr;
	if (!FrecklesProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* DensityProperty = FMetaHumanCharacterFrecklesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterFrecklesProperties, Density));
	FProperty* StrengthProperty = FMetaHumanCharacterFrecklesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterFrecklesProperties, Strength));
	FProperty* SaturationProperty = FMetaHumanCharacterFrecklesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterFrecklesProperties, Saturation));
	FProperty* ToneShiftProperty = FMetaHumanCharacterFrecklesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterFrecklesProperties, ToneShift));
	FProperty* MaskProperty = FMetaHumanCharacterFrecklesProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterFrecklesProperties, Mask));

	const TSharedRef<SWidget> FrecklesSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("FrecklesSectionLabel", "Freckles"))
		.Content()
		[
			SNew(SVerticalBox)
			.IsEnabled(this, &SMetaHumanCharacterEditorSkinToolView::IsEditEnabled)

			// Density spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Density"), DensityProperty, FrecklesProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Strength spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Strength"), StrengthProperty, FrecklesProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Saturation spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Saturation"), SaturationProperty, FrecklesProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// ToneShift spinbox section
			+SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Tone Shift"), ToneShiftProperty, FrecklesProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.Padding(4.f)
			.AutoHeight()
			[
				SNew(SMetaHumanCharacterEditorTileView<EMetaHumanCharacterFrecklesMask>)
				.OnGetSlateBrush(this, &SMetaHumanCharacterEditorSkinToolView::GetFreckesSectionBrush)
				.OnSelectionChanged(this, &SMetaHumanCharacterEditorSkinToolView::OnEnumPropertyValueChanged, MaskProperty, FrecklesProperties)
				.InitiallySelectedItem(SkinToolProperties->Freckles.Mask)
			]
		];

	return FrecklesSectionWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorSkinToolView::CreateSkinToolViewAccentsSection()
{
	FProperty* RednessProperty = FMetaHumanCharacterAccentRegionProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterAccentRegionProperties, Redness));
	FProperty* SaturationProperty = FMetaHumanCharacterAccentRegionProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterAccentRegionProperties, Saturation));
	FProperty* LightnessProperty = FMetaHumanCharacterAccentRegionProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterAccentRegionProperties, Lightness));

	const TSharedRef<SWidget> AccentsSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("AccentsSectionLabel", "Accents"))
		.Content()
		[
			SNew(SVerticalBox)
			.IsEnabled(this, &SMetaHumanCharacterEditorSkinToolView::IsEditEnabled)

			//Accent Regions panel section
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.Padding(8.f)
			.AutoHeight()
			[
				SAssignNew(AccentRegionsPanel, SMetaHumanCharacterEditorAccentRegionsPanel)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Redness spinbox section
			+SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreateAccentRegionPropertySpinBoxWidget(TEXT("Redness"), RednessProperty)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Saturation spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreateAccentRegionPropertySpinBoxWidget(TEXT("Saturation"), SaturationProperty)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Lightness spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreateAccentRegionPropertySpinBoxWidget(TEXT("Lightness"), LightnessProperty)
			]
		];

	return AccentsSectionWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorSkinToolView::CreateSkinToolViewTextureOverridesSection()
{
	UMetaHumanCharacterEditorSkinToolProperties* SkinToolProperties = Cast<UMetaHumanCharacterEditorSkinToolProperties>(GetToolProperties());
	if (!SkinToolProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* EnableTexturesProperty = UMetaHumanCharacterEditorSkinToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorSkinToolProperties, bEnableTextureOverrides));

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bUpdatesFromSelection = false;
	DetailsViewArgs.bLockable = false;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.NotifyHook = this;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	FStructureDetailsViewArgs StructureViewArgs;
	StructureViewArgs.bShowObjects = true;
	StructureViewArgs.bShowAssets = true;
	StructureViewArgs.bShowClasses = true;
	StructureViewArgs.bShowInterfaces = true;

	TSharedRef<FStructOnScope> StructOnScope = MakeShared<FStructOnScope>(FMetaHumanCharacterSkinTextureSoftSet::StaticStruct(), (uint8*)&SkinToolProperties->TextureOverrides);
	TSharedRef<IStructureDetailsView> StructDetailsView = PropertyEditorModule.CreateStructureDetailView(DetailsViewArgs, StructureViewArgs, StructOnScope);

	const TSharedRef<SWidget> TextureOverridesSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("TextureOverrideSectionLabel", "Texture Override"))
		.Content()
		[
			SNew(SVerticalBox)

			// Density spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyCheckBoxWidget(TEXT("Enable Texture Overrides"), EnableTexturesProperty, SkinToolProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Strength spinbox section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.AutoHeight()
			[
				SNew(SBox)
				.IsEnabled(this, &SMetaHumanCharacterEditorSkinToolView::GetBoolPropertyValue, EnableTexturesProperty, static_cast<void*>(SkinToolProperties))
				[
					StructDetailsView->GetWidget().ToSharedRef()
				]
			]
		];

	return TextureOverridesSectionWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorSkinToolView::CreateAccentRegionPropertySpinBoxWidget(const FString Label, FProperty* Property, const int32 FractionalDigits)
{
	if (!Property)
	{
		return SNullWidget::NullWidget;
	}

	return
		SNew(SHorizontalBox)

		// Slider Label section
		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.FillWidth(.3f)
		.Padding(10.f, 0.f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Label))
			.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
		]

		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Fill)
		.FillWidth(.7f)
		.Padding(4.f, 2.f, 40.f, 2.f)
		[
			SNew(SNumericEntryBox<float>)
			.AllowSpin(true)
			.EditableTextBoxStyle(&FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox"))
			.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
			.MinValue(this, &SMetaHumanCharacterEditorSkinToolView::GetFloatPropertyMinValue, Property)
			.MaxValue(this, &SMetaHumanCharacterEditorSkinToolView::GetFloatPropertyMaxValue, Property)
			.MinSliderValue(this, &SMetaHumanCharacterEditorSkinToolView::GetFloatPropertyMinValue, Property)
			.MaxSliderValue(this, &SMetaHumanCharacterEditorSkinToolView::GetFloatPropertyMaxValue, Property)
			.SpinBoxStyle(&FCoreStyle::Get().GetWidgetStyle<FSpinBoxStyle>("SpinBox"))
			.Value(this, &SMetaHumanCharacterEditorSkinToolView::GetAccentRegionFloatPropertyValue, Property)
			.OnBeginSliderMovement(this, &SMetaHumanCharacterEditorSkinToolView::OnPreEditChangeProperty, Property, Label)
			.OnEndSliderMovement(this, &SMetaHumanCharacterEditorSkinToolView::OnAccentRegionFloatPropertyValueChanged, /* bIsInteractive */ false, Property)
			.OnValueChanged(this, &SMetaHumanCharacterEditorSkinToolView::OnAccentRegionFloatPropertyValueChanged, /* bIsDragging */ true, Property)
			.PreventThrottling(true)
			.MaxFractionalDigits(FractionalDigits)
			.LinearDeltaSensitivity(1.0)
			.Delta(.001f)
			.LabelPadding(FMargin(3))
			.LabelLocation(SNumericEntryBox<float>::ELabelLocation::Inside)
			.Label()
			[
				SNumericEntryBox<float>::BuildNarrowColorLabel(FLinearColor::Transparent)
			]
		];
}

void* SMetaHumanCharacterEditorSkinToolView::GetAccentRegionPropertyContainerFromSelection() const
{
	UMetaHumanCharacterEditorSkinToolProperties* SkinToolProperties = Cast<UMetaHumanCharacterEditorSkinToolProperties>(GetToolProperties());
	if (!SkinToolProperties || !AccentRegionsPanel.IsValid())
	{
		return nullptr;
	}

	const EMetaHumanCharacterAccentRegion SelectedRegion = AccentRegionsPanel->GetSelectedRegion();
	switch (SelectedRegion)
	{
	case EMetaHumanCharacterAccentRegion::Scalp:
		return &SkinToolProperties->Accents.Scalp;
		break;
	case EMetaHumanCharacterAccentRegion::Forehead:
		return &SkinToolProperties->Accents.Forehead;
		break;
	case EMetaHumanCharacterAccentRegion::Nose:
		return &SkinToolProperties->Accents.Nose;
		break;
	case EMetaHumanCharacterAccentRegion::UnderEye:
		return &SkinToolProperties->Accents.UnderEye;
		break;
	case EMetaHumanCharacterAccentRegion::Ears:
		return &SkinToolProperties->Accents.Ears;
		break;
	case EMetaHumanCharacterAccentRegion::Cheeks:
		return &SkinToolProperties->Accents.Cheeks;
		break;
	case EMetaHumanCharacterAccentRegion::Lips:
		return &SkinToolProperties->Accents.Lips;
		break;
	case EMetaHumanCharacterAccentRegion::Chin:
		return &SkinToolProperties->Accents.Chin;
		break;
	default:
		return nullptr;
		break;
	}
}

TOptional<float> SMetaHumanCharacterEditorSkinToolView::GetAccentRegionFloatPropertyValue(FProperty* Property) const
{
	TOptional<float> PropertyValue;
	void* PropertyContainerPtr = GetAccentRegionPropertyContainerFromSelection();
	if (PropertyContainerPtr)
	{
		PropertyValue = GetFloatPropertyValue(Property, PropertyContainerPtr);
	}

	return PropertyValue;
}

void SMetaHumanCharacterEditorSkinToolView::OnAccentRegionFloatPropertyValueChanged(const float Value, bool bIsDragging, FProperty* Property)
{
	void* PropertyContainerPtr = GetAccentRegionPropertyContainerFromSelection();
	if (PropertyContainerPtr)
	{
		OnFloatPropertyValueChanged(Value, bIsDragging, Property, PropertyContainerPtr);
	}
}

void SMetaHumanCharacterEditorSkinToolView::OnPreviewMaterialSelectionChanged(uint8 InItem)
{
	UMetaHumanCharacterEditorSkinToolProperties* SkinToolProperties = Cast<UMetaHumanCharacterEditorSkinToolProperties>(GetToolProperties());
	FProperty* PreviewMaterialProperty = UMetaHumanCharacterEditorSkinToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorSkinToolProperties, PreviewMaterialType));
	if (SkinToolProperties && PreviewMaterialProperty)
	{
		OnEnumPropertyValueChanged(InItem, PreviewMaterialProperty, SkinToolProperties);
	}
}

void SMetaHumanCharacterEditorSkinToolView::OnSkinUVChanged(const FVector2f& UV, bool bIsDragging)
{
	UMetaHumanCharacterEditorSkinToolProperties* ToolProperties = Cast<UMetaHumanCharacterEditorSkinToolProperties>(GetToolProperties());
	void* SkinProperties = IsValid(ToolProperties) ? &ToolProperties->Skin : nullptr;
	if (ToolProperties)
	{
		FProperty* UProperty = FMetaHumanCharacterSkinProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterSkinProperties, U));
		FProperty* VProperty = FMetaHumanCharacterSkinProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterSkinProperties, V));

		OnFloatPropertyValueChanged(UV.X, bIsDragging, UProperty, SkinProperties);
		OnFloatPropertyValueChanged(UV.Y, bIsDragging, VProperty, SkinProperties);
	}
}

const FSlateBrush* SMetaHumanCharacterEditorSkinToolView::GetFreckesSectionBrush(uint8 InItem)
{
	const FString FrecklesMaskName = StaticEnum<EMetaHumanCharacterFrecklesMask>()->GetAuthoredNameStringByValue(InItem);
	const FString FrecklesMaskBrushName = FString::Format(TEXT("Skin.Freckles.{0}"), { FrecklesMaskName });
	return FMetaHumanCharacterEditorStyle::Get().GetBrush(*FrecklesMaskBrushName);
}

bool SMetaHumanCharacterEditorSkinToolView::IsEditEnabled() const
{
	const UMetaHumanCharacterEditorSkinToolProperties* SkinToolProperties = Cast<UMetaHumanCharacterEditorSkinToolProperties>(GetToolProperties());
	return SkinToolProperties && SkinToolProperties->PreviewMaterialType == EMetaHumanCharacterSkinPreviewMaterial::Editable;
}

#undef LOCTEXT_NAMESPACE
