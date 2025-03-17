// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorConformToolView.h"

#include "Algo/Find.h"
#include "IDetailsView.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SWarningOrErrorBox.h"
#include "Tools/MetaHumanCharacterEditorConformTool.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorConformToolView"

void SMetaHumanCharacterEditorConformToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorConformTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorConformToolView::GetToolProperties() const
{
	TArray<UObject*> ToolProperties;
	const UMetaHumanCharacterEditorConformTool* ConformTool = Cast<UMetaHumanCharacterEditorConformTool>(Tool);
	if (IsValid(ConformTool))
	{
		constexpr bool bEnabled = true;
		ToolProperties = ConformTool->GetToolProperties(bEnabled);
	}

	UObject* const* SubToolProperties = Algo::FindByPredicate(ToolProperties,
		[](UObject* ToolProperty)
		{
			return IsValid(Cast<UMetaHumanCharacterImportSubToolBase>(ToolProperty));
		});

	return SubToolProperties ? Cast<UInteractiveToolPropertySet>(*SubToolProperties) : nullptr;
}

void SMetaHumanCharacterEditorConformToolView::MakeToolView()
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
					CreateConformToolViewWariningSection()
				]

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateConformToolViewAlignmentSection()
				]
			];
	}

	if (ToolViewMainBox.IsValid())
	{
		ToolViewMainBox->AddSlot()
			.AutoHeight()
			.Padding(-4.f)
			[
				CreateConformToolViewImportSection()
			];
	}
}

void SMetaHumanCharacterEditorConformToolView::NotifyPreChange(FProperty* PropertyAboutToChange)
{
	OnPreEditChangeProperty(PropertyAboutToChange, PropertyAboutToChange->GetName());
}

void SMetaHumanCharacterEditorConformToolView::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	const bool bIsInteractive = PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive;
	OnPostEditChangeProperty(PropertyThatChanged, bIsInteractive);
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorConformToolView::GetSeamProperties() const
{
	UInteractiveToolPropertySet* SeamProperties = nullptr;
	const UMetaHumanCharacterEditorConformTool* ConformTool = Cast<UMetaHumanCharacterEditorConformTool>(Tool);
	if (!IsValid(ConformTool))
	{
		return SeamProperties;
	}

	const TArray<UObject*> ToolProperties = ConformTool->GetToolProperties();
	UObject* const* SeamPropertiesObject = Algo::FindByPredicate(ToolProperties,
		[](UObject* ToolProperty)
		{
			return IsValid(Cast<UMetaHumanCharacterSeamManagementProperties>(ToolProperty));
		});

	if (SeamPropertiesObject)
	{
		SeamProperties = Cast<UMetaHumanCharacterSeamManagementProperties>(*SeamPropertiesObject);
	}

	return SeamProperties;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorConformToolView::CreateConformToolViewWariningSection()
{
	const TSharedRef<SWidget> WariningSectionWidget =
		SNew(SBox)
		.Padding(4.f)
		[
			SNew(SWarningOrErrorBox)
			.AutoWrapText(false)
			.MessageStyle(EMessageStyle::Warning)
			.Visibility(this, &SMetaHumanCharacterEditorConformToolView::GetSeamAlignmentWarningVisibility)
			.Message(LOCTEXT("SeamManagementWarning", "When importing data values of Neck Seam Management\n other than None can modify the vertices and joints positions.\n The originating File or Asset will be unaffected."))
		];

	return WariningSectionWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorConformToolView::CreateConformToolViewAlignmentSection()
{
	UMetaHumanCharacterSeamManagementProperties* SeamProperties = Cast<UMetaHumanCharacterSeamManagementProperties>(GetSeamProperties());
	if (!SeamProperties)
	{
		return SNullWidget::NullWidget;
	}

	FProperty* SeamAlignmentProperty = UMetaHumanCharacterSeamManagementProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterSeamManagementProperties, SeamAlignment));
	FProperty* UpdateBodyToMatchProperty = UMetaHumanCharacterSeamManagementProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterSeamManagementProperties, bUpdateBodyToMatch));

	const TSharedRef<SWidget> SeamAlignmentSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("BodyHeadAlignmentSectionLabel", "Body and Head Alignment"))
		.Content()
		[
			SNew(SVerticalBox)

			// Seam Alignment combo box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyComboBoxWidget<EMetaHumanSeamAlignment>(TEXT("Seam Alignment"), SeamProperties->SeamAlignment, SeamAlignmentProperty, SeamProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Thickness(1.f)
			]

			// Update BodyTo Match check box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyCheckBoxWidget(TEXT("Update Body to Match"), UpdateBodyToMatchProperty, SeamProperties)
			]
	];

	return SeamAlignmentSectionWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorConformToolView::CreateConformToolViewImportSection()
{
	UMetaHumanCharacterImportSubToolBase* SubToolProperties = Cast<UMetaHumanCharacterImportSubToolBase>(GetToolProperties());
	if (!Tool.IsValid() || !SubToolProperties)
	{
		return SNullWidget::NullWidget;
	}

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bUpdatesFromSelection = false;
	DetailsViewArgs.bLockable = false;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.NotifyHook = this;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->SetObject(SubToolProperties);

	Tool.Pin()->OnPropertySetsModified.AddSP(this, &SMetaHumanCharacterEditorConformToolView::OnPropertySetsModified);

	const TSharedRef<SWidget> ImportSectionWidget =
		
		SNew(SBorder)
		.BorderImage(FMetaHumanCharacterEditorStyle::Get().GetBrush("MetaHumanCharacterEditorTools.ActiveToolLabel"))
		[
			SNew(SVerticalBox)

			// SubTool properties details view section
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				DetailsView.ToSharedRef()
			]

			// Import button section
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(50.f)
				.HAlign(HAlign_Fill)
				.Padding(10.f)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "FlatButton.Success")
					.ForegroundColor(FLinearColor::White)
					.IsEnabled(this, &SMetaHumanCharacterEditorConformToolView::IsImportButtonEnabled)
					.OnClicked(this, &SMetaHumanCharacterEditorConformToolView::OnImportButtonClicked)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SMetaHumanCharacterEditorConformToolView::GetImportButtonText)
						.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					]
				]
			]
		];

	return ImportSectionWidget;
}

void SMetaHumanCharacterEditorConformToolView::OnPropertySetsModified()
{
	UMetaHumanCharacterImportSubToolBase* SubToolProperties = Cast<UMetaHumanCharacterImportSubToolBase>(GetToolProperties());
	if (DetailsView.IsValid() && IsValid(SubToolProperties))
	{
		constexpr bool bForceRefresh = true;
		DetailsView->SetObject(SubToolProperties, bForceRefresh);
	}
}

bool SMetaHumanCharacterEditorConformToolView::IsImportButtonEnabled() const
{
	UMetaHumanCharacterImportSubToolBase* SubToolProperties = Cast<UMetaHumanCharacterImportSubToolBase>(GetToolProperties());
	return IsValid(SubToolProperties) && SubToolProperties->CanImport();
}

FReply SMetaHumanCharacterEditorConformToolView::OnImportButtonClicked()
{
	UMetaHumanCharacterImportSubToolBase* SubToolProperties = Cast<UMetaHumanCharacterImportSubToolBase>(GetToolProperties());
	if (IsValid(SubToolProperties))
	{
		SubToolProperties->Import();
	}

	return FReply::Handled();
}

FText SMetaHumanCharacterEditorConformToolView::GetImportButtonText() const
{
	FText ImportButtonText = LOCTEXT("ImportButtonText", "Import");

	UMetaHumanCharacterImportSubToolBase* SubToolProperties = Cast<UMetaHumanCharacterImportSubToolBase>(GetToolProperties());
	const bool bIsIdentityOrTemplate =
		IsValid(Cast<UMetaHumanCharacterImportIdentityProperties>(SubToolProperties)) ||
		IsValid(Cast<UMetaHumanCharacterImportTemplateProperties>(SubToolProperties));
	if (bIsIdentityOrTemplate)
	{
		ImportButtonText = LOCTEXT("ConformButtonText", "Conform");
	}

	return ImportButtonText;
}

EVisibility SMetaHumanCharacterEditorConformToolView::GetSeamAlignmentWarningVisibility() const
{
	bool bIsVisible = false;
	void* SeamProperties = GetSeamProperties();
	if (SeamProperties)
	{
		FProperty* SeamAlignmentProperty = UMetaHumanCharacterSeamManagementProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterSeamManagementProperties, SeamAlignment));
		EMetaHumanSeamAlignment SeamAlignment = static_cast<EMetaHumanSeamAlignment>(GetEnumPropertyValue(SeamAlignmentProperty, SeamProperties));
		bIsVisible = SeamAlignment != EMetaHumanSeamAlignment::None;
	}

	return bIsVisible ? EVisibility::Visible : EVisibility::Collapsed;
}

#undef LOCTEXT_NAMESPACE
