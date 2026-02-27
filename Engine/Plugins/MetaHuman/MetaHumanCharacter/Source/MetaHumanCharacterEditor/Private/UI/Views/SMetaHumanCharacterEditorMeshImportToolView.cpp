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

			// Auto Solve Face button section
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
					.IsEnabled(this, &SMetaHumanCharacterEditorMeshImportToolView::IsAutoSolveButtonEnabled)
					.OnClicked(this, &SMetaHumanCharacterEditorMeshImportToolView::OnAutoSolveButtonClicked)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SMetaHumanCharacterEditorMeshImportToolView::GetAutoSolveButtonText)
						.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					]
				]
			]

			// Solve Body Step button section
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
					.IsEnabled(this, &SMetaHumanCharacterEditorMeshImportToolView::IsBodySolveStepButtonEnabled)
					.OnClicked(this, &SMetaHumanCharacterEditorMeshImportToolView::OnBodySolveStepButtonClicked)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SMetaHumanCharacterEditorMeshImportToolView::GetBodySolveStepButtonText)
						.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					]
				]
			]

			// Solve Face Step button section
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
					.IsEnabled(this, &SMetaHumanCharacterEditorMeshImportToolView::IsFaceSolveStepButtonEnabled)
					.OnClicked(this, &SMetaHumanCharacterEditorMeshImportToolView::OnFaceSolveStepButtonClicked)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SMetaHumanCharacterEditorMeshImportToolView::GetFaceSolveStepButtonText)
						.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					]
				]
			]

			// Refine Vertices button section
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
					.IsEnabled(this, &SMetaHumanCharacterEditorMeshImportToolView::IsRefineVerticesButtonEnabled)
					.OnClicked(this, &SMetaHumanCharacterEditorMeshImportToolView::OnRefineVerticesButtonClicked)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SMetaHumanCharacterEditorMeshImportToolView::GetRefineVerticesButtonText)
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

			// Reset button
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
					.OnClicked(this, &SMetaHumanCharacterEditorMeshImportToolView::OnResetButtonClicked)					
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SMetaHumanCharacterEditorMeshImportToolView::GetResetButtonText)
						.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					]
				]
			]
		];

	return ImportSectionWidget;
}


bool SMetaHumanCharacterEditorMeshImportToolView::IsBodySolveStepButtonEnabled() const
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		return MeshImportProperties->CanStartMeshConform();
	}

	return false;
}

FReply SMetaHumanCharacterEditorMeshImportToolView::OnBodySolveStepButtonClicked()
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		MeshImportProperties->StartBodyStepMeshConform();
	}

	return FReply::Handled();
}

FText SMetaHumanCharacterEditorMeshImportToolView::GetBodySolveStepButtonText() const
{
	FText SolveButtonText = LOCTEXT("BodySolveStepButtonText", "Body Solve Step");
	return SolveButtonText;
}

bool SMetaHumanCharacterEditorMeshImportToolView::IsFaceSolveStepButtonEnabled() const
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		return MeshImportProperties->CanStartMeshConform();
	}

	return false;
}

FReply SMetaHumanCharacterEditorMeshImportToolView::OnFaceSolveStepButtonClicked()
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		MeshImportProperties->StartFaceStepMeshConform();
	}

	return FReply::Handled();
}

FText SMetaHumanCharacterEditorMeshImportToolView::GetFaceSolveStepButtonText() const
{
	FText SolveButtonText = LOCTEXT("FaceSolveStepButtonText", "Face Solve Step");
	return SolveButtonText;
}

bool SMetaHumanCharacterEditorMeshImportToolView::IsAutoSolveButtonEnabled() const
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		return MeshImportProperties->CanStartMeshConform();
	}

	return false;
}

FReply SMetaHumanCharacterEditorMeshImportToolView::OnAutoSolveButtonClicked()
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		MeshImportProperties->StartAutoMeshConform();
	}

	return FReply::Handled();
}

FText SMetaHumanCharacterEditorMeshImportToolView::GetAutoSolveButtonText() const
{
	FText SolveButtonText = LOCTEXT("SolveStepButtonText", "Auto Solve");
	return SolveButtonText;
}

bool SMetaHumanCharacterEditorMeshImportToolView::IsRefineVerticesButtonEnabled() const
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		return MeshImportProperties->CanStartMeshConform();
	}

	return false;
}

FReply SMetaHumanCharacterEditorMeshImportToolView::OnRefineVerticesButtonClicked()
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		MeshImportProperties->RefineVertices();
	}

	return FReply::Handled();
}

FText SMetaHumanCharacterEditorMeshImportToolView::GetRefineVerticesButtonText() const
{
	FText RefineVerticesButtonText = LOCTEXT("RefineVerticesButtonText", "Refine Vertices");
	return RefineVerticesButtonText;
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

FReply SMetaHumanCharacterEditorMeshImportToolView::OnResetButtonClicked()
{
	if (UMetaHumanCharacterEditorMeshImportToolProperties* MeshImportProperties = Cast<UMetaHumanCharacterEditorMeshImportToolProperties>(GetToolProperties()))
	{
		MeshImportProperties->ResetBodyAndHead();
	}

	return FReply::Handled();
}

FText SMetaHumanCharacterEditorMeshImportToolView::GetResetButtonText() const
{
	FText TrackFaceButtonText = LOCTEXT("ResetButtonText", "Reset");
	return TrackFaceButtonText;
}

#undef LOCTEXT_NAMESPACE
