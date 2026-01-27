// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorMeshImportToolView.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "IDetailsView.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Tools/MetaHumanCharacterEditorMeshImportTool.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorMeshImportToolView"

void SMetaHumanCharacterEditorMeshImportToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshImportTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorMeshImportToolView::GetToolProperties() const
{
	const UMetaHumanCharacterEditorMeshImportTool* MeshImportTool = Cast<UMetaHumanCharacterEditorMeshImportTool>(Tool);
	return IsValid(MeshImportTool) ? MeshImportTool->GetMeshImportProperties() : nullptr;
}

void SMetaHumanCharacterEditorMeshImportToolView::MakeToolView()
{
	if (ToolViewScrollBox.IsValid())
	{
		ToolViewScrollBox->AddSlot()
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.Padding(4.f, 10.f)
				.AutoHeight()
				[
					CreateMeshImportToolViewImportSection()
				]
			];
	}
}

void SMetaHumanCharacterEditorMeshImportToolView::NotifyPreChange(FProperty* PropertyAboutToChange)
{
	OnPreEditChangeProperty(PropertyAboutToChange, (PropertyAboutToChange) ? PropertyAboutToChange->GetName() : "");
}

void SMetaHumanCharacterEditorMeshImportToolView::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	const bool bIsInteractive = PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive;
	OnPostEditChangeProperty(PropertyThatChanged, bIsInteractive);
}

TSharedRef<SWidget> SMetaHumanCharacterEditorMeshImportToolView::CreateMeshImportToolViewImportSection()
{
	UMetaHumanCharacterEditorMeshImportToolProperties* Properties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties());
	if (!Properties)
	{
		return SNullWidget::NullWidget;
	}

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(FName("PropertyEditor"));
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bUpdatesFromSelection = false;
	DetailsViewArgs.bLockable = false;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.NotifyHook = this;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->SetObject(Properties);
	//return DetailsView.ToSharedRef();

	const TSharedRef<SWidget> ImportSectionWidget =
		SNew(SBorder)
		.Padding(-4.f)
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
					.IsEnabled(this, &SMetaHumanCharacterEditorMeshImportToolView::IsImportButtonEnabled)
					.OnClicked(this, &SMetaHumanCharacterEditorMeshImportToolView::OnImportButtonClicked)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SMetaHumanCharacterEditorMeshImportToolView::GetImportButtonText)
						.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					]
				]
			]

			// Track face button face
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
					.IsEnabled(this, &SMetaHumanCharacterEditorMeshImportToolView::IsTrackFaceButtonEnabled)
					.OnClicked(this, &SMetaHumanCharacterEditorMeshImportToolView::OnTrackFaceButtonClicked)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SMetaHumanCharacterEditorMeshImportToolView::GetTrackFaceButtonText)
						.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					]
				]
			]
		];

	return ImportSectionWidget;
}


bool SMetaHumanCharacterEditorMeshImportToolView::IsImportButtonEnabled() const
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		return MeshImportProperties->CanStartMeshConform();
	}

	return false;
}

FReply SMetaHumanCharacterEditorMeshImportToolView::OnImportButtonClicked()
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		MeshImportProperties->StartMeshConform();
	}

	return FReply::Handled();
}

FText SMetaHumanCharacterEditorMeshImportToolView::GetImportButtonText() const
{
	FText ImportButtonText = LOCTEXT("ImportButtonText", "Import");
	return ImportButtonText;
}

/** True if the Track face button is enabled. */
bool SMetaHumanCharacterEditorMeshImportToolView::IsTrackFaceButtonEnabled() const
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		return MeshImportProperties->CanTrackFace();
	}

	return false;
}

FReply SMetaHumanCharacterEditorMeshImportToolView::OnTrackFaceButtonClicked()
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		MeshImportProperties->TrackFace();
	}

	return FReply::Handled();
}

FText SMetaHumanCharacterEditorMeshImportToolView::GetTrackFaceButtonText() const
{
	FText TrackFaceButtonText = LOCTEXT("TrackFaceButtonText", "Track Face");
	return TrackFaceButtonText;
}


#undef LOCTEXT_NAMESPACE
