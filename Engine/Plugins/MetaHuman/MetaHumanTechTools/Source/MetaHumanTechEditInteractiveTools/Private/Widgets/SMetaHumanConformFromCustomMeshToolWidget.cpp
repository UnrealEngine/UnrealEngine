// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SMetaHumanConformFromCustomMeshToolWidget.h"

#include "Engine/Texture2D.h"
#include "IDetailsView.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "RHI.h"
#include "Styling/AppStyle.h"
#include "Tools/MetaHumanConformFromCustomMeshInteractiveTool.h"
#include "Tools/MetaHumanCustomMeshContourMechanic.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SMHTechTrackingViewer.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMetaHumanConformFromCustomMeshToolWidget"

void SMetaHumanConformFromCustomMeshToolWidget::Construct(const FArguments&, TNotNull<UMetaHumanConformFromCustomMeshInteractiveTool*> InTool)
{
	ToolWeak = InTool;
	FDetailsViewArgs Args;
	Args.bUpdatesFromSelection = false;
	Args.bLockable = false;
	Args.bAllowSearch = false;
	Args.bHideSelectionTip = true;
	Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	Args.NotifyHook = this;
	DetailsView = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).CreateDetailView(Args);
	DetailsView->SetObject(InTool->Properties);
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4)
		[
			SNew(SBox)
			.HAlign(HAlign_Left)
			.Visibility_Lambda([this]()
			{
				return ToolWeak.IsValid() && ToolWeak->IsTargetPreviewBusy() ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				SNew(SButton)
				.Text(LOCTEXT("Cancel", "Cancel Loading"))
				.OnClicked_Lambda([this]()
				{
					if (ToolWeak.IsValid())
					{
						ToolWeak->CancelTargetPreview();
					}
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot()
		.FillHeight(1)
		[
			DetailsView.ToSharedRef()
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(CurveEditorMount, SBox)
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("ToolPanel.GroupBorder")))
			[
				SNew(SBox)
				.HeightOverride(50.0f)
				.HAlign(HAlign_Fill)
				.Padding(10.0f)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), TEXT("FlatButton.Success"))
					.ForegroundColor(FLinearColor::White)
					.OnClicked_Lambda([]()
					{
						// TODO: Run custom mesh conform when the conform API is available.
						return FReply::Handled();
					})
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ConformButton", "Conform"))
						.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					]
				]
			]
		]
	];
	InTool->OnPropertyModifiedDirectlyByTool.AddSP(this, &SMetaHumanConformFromCustomMeshToolWidget::RefreshProperties);
	InTool->OnContourMechanicChanged.AddSP(this, &SMetaHumanConformFromCustomMeshToolWidget::RefreshCurveEditor);
	InTool->Properties->GetOnModified().AddSPLambda(this, [this](UObject*, FProperty*)
	{
		RefreshTrackingAppearance();
	});
	RefreshCurveEditor();
}

SMetaHumanConformFromCustomMeshToolWidget::~SMetaHumanConformFromCustomMeshToolWidget()
{
	if (Viewer)
	{
		Viewer->OnEditCompleted.Unbind();
		Viewer->CancelEditing();
	}
	if (ContourMechanicWeak.IsValid())
	{
		ContourMechanicWeak->OnPresentationChanged.RemoveAll(this);
	}
	if (ToolWeak.IsValid())
	{
		if (ToolWeak->Properties)
		{
			ToolWeak->Properties->GetOnModified().RemoveAll(this);
		}
		ToolWeak->OnPropertyModifiedDirectlyByTool.RemoveAll(this);
		ToolWeak->OnContourMechanicChanged.RemoveAll(this);
	}
}

void SMetaHumanConformFromCustomMeshToolWidget::NotifyPostChange(const FPropertyChangedEvent& Event, FProperty* Property)
{
	if (ToolWeak.IsValid())
	{
		ToolWeak->OnPropertyModified(ToolWeak->Properties, Event.MemberProperty ? Event.MemberProperty : Property);
	}
}

void SMetaHumanConformFromCustomMeshToolWidget::RefreshProperties(UObject*)
{
	RefreshTrackingAppearance();
	if (DetailsView)
	{
		DetailsView->ForceRefresh();
	}
}

void SMetaHumanConformFromCustomMeshToolWidget::RefreshCurveEditor()
{
	if (Viewer)
	{
		Viewer->OnEditCompleted.Unbind();
		Viewer->CancelEditing();
	}
	if (ContourMechanicWeak.IsValid())
	{
		ContourMechanicWeak->OnPresentationChanged.RemoveAll(this);
	}
	Viewer.Reset();
	ContourMechanicWeak = ToolWeak.IsValid() ? ToolWeak->GetContourMechanic() : nullptr;
	if (!ContourMechanicWeak.IsValid())
	{
		CurveEditorMount->SetContent(SNullWidget::NullWidget);
		CurveEditorMount->SetVisibility(EVisibility::Collapsed);
		return;
	}
	ContourMechanicWeak->OnPresentationChanged.AddSP(this, &SMetaHumanConformFromCustomMeshToolWidget::RefreshTrackingImage);
	constexpr bool bShowCurves = true;
	ContourMechanicWeak->SetShowCurves(bShowCurves);
	CurveEditorMount->SetContent(CreateCurveEditor());
	CurveEditorMount->SetVisibility(EVisibility::Visible);
	RefreshTrackingImage();
}

TSharedRef<SWidget> SMetaHumanConformFromCustomMeshToolWidget::CreateCurveEditor()
{
	if (!FApp::CanEverRender() || GUsingNullRHI)
	{
		return SNew(STextBlock).Text(LOCTEXT("NoRenderer", "Tracking requires a rendering-enabled editor."));
	}
	TSharedRef<SMHTechTrackingViewer> TrackingViewer = SNew(SMHTechTrackingViewer)
		.Visibility_Lambda([this]
		{
			return ContourMechanicWeak.IsValid() && ContourMechanicWeak->GetTrackingTexture()
				? EVisibility::Visible : EVisibility::Hidden;
		});
	TrackingViewer->OnEditCompleted.BindSP(this, &SMetaHumanConformFromCustomMeshToolWidget::OnCurvesEdited);
	Viewer = TrackingViewer;
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("TrackView", "Track Current View"))
				.IsEnabled_Lambda([this]
				{
					return ContourMechanicWeak.IsValid() && ContourMechanicWeak->CanTrack();
				})
				.OnClicked_Lambda([this]
				{
					if (ContourMechanicWeak.IsValid())
					{
						constexpr bool bAutoFrame = false;
						ContourMechanicWeak->Track(bAutoFrame);
					}
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("TrackAuto", "Auto Frame and Track"))
				.IsEnabled_Lambda([this]
				{
					return ContourMechanicWeak.IsValid() && ContourMechanicWeak->CanTrack();
				})
				.OnClicked_Lambda([this]
				{
					if (ContourMechanicWeak.IsValid())
					{
						constexpr bool bAutoFrame = true;
						ContourMechanicWeak->Track(bAutoFrame);
					}
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("ClearCurves", "Clear Curves"))
				.IsEnabled_Lambda([this]
				{
					return ContourMechanicWeak.IsValid() && ContourMechanicWeak->HasObservation();
				})
				.OnClicked_Lambda([this]
				{
					if (ContourMechanicWeak.IsValid())
					{
						ContourMechanicWeak->ClearObservation();
					}
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			// Captures are square. Keep the texture and contour projection at the same aspect ratio.
			SNew(SBox)
			.HeightOverride(400)
			.MinAspectRatio(1.0f)
			.MaxAspectRatio(1.0f)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SNew(SColorBlock)
					.Color(FLinearColor(0.025f, 0.025f, 0.025f, 1.0f))
				]
				+ SOverlay::Slot()
				[
					Viewer.ToSharedRef()
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Text_Lambda([this]
			{
				return ContourMechanicWeak.IsValid() ? ContourMechanicWeak->GetTrackingStatus() : FText::GetEmpty();
			})
		];
}

void SMetaHumanConformFromCustomMeshToolWidget::RefreshTrackingImage()
{
	if (!Viewer)
	{
		return;
	}
	Viewer->CancelEditing();
	const UMetaHumanCustomMeshContourMechanic* Mechanic = ContourMechanicWeak.Get();
	Viewer->SetDataControllerForCurrentFrame(nullptr);
	Viewer->SetTexture(Mechanic ? Mechanic->GetTrackingTexture() : nullptr);
	if (Mechanic && Mechanic->HasObservation())
	{
		// Refreshing restored curves must preserve the viewer's zoom and pan through undo/redo.
		Viewer->SetTrackerImageSize(Mechanic->GetTrackingImageSize());
	}
	Viewer->SetDataControllerForCurrentFrame(Mechanic ? Mechanic->GetCurveDataController() : nullptr);
	RefreshTrackingAppearance();
	UpdateViewer();
}

void SMetaHumanConformFromCustomMeshToolWidget::UpdateViewer()
{
	if (Viewer)
	{
		Viewer->SetEditCurvesAndPointsEnabled(ContourMechanicWeak.IsValid() && ContourMechanicWeak->HasObservation());
	}
}

void SMetaHumanConformFromCustomMeshToolWidget::OnCurvesEdited()
{
	if (ContourMechanicWeak.IsValid())
	{
		ContourMechanicWeak->OnCurvesEdited();
	}
}

void SMetaHumanConformFromCustomMeshToolWidget::RefreshTrackingAppearance()
{
	const UMetaHumanConformFromCustomMeshInteractiveToolProperties* Properties = ToolWeak.IsValid() ? ToolWeak->Properties.Get() : nullptr;
	if (!Properties)
	{
		return;
	}
	if (Viewer)
	{
		Viewer->SetCurvesColor(Properties->CurvesColor);
		Viewer->SetPointsColor(Properties->PointsColor);
		Viewer->SetControlSize(Properties->PointsSize);
	}
	if (ContourMechanicWeak.IsValid())
	{
		ContourMechanicWeak->SetCurveColor(Properties->CurvesColor);
	}
}

#undef LOCTEXT_NAMESPACE
