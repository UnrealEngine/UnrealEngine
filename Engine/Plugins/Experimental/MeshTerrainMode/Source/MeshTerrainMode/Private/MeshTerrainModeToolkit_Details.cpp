// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshTerrainModeToolkit.h"
#include "MeshTerrainModeStyle.h"

#include "Overlay/SDraggableBoxOverlay.h"
#include "Widgets/Layout/SBackgroundBlur.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Tools/UEdMode.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "Widgets/SSubmodePalette.h"
#include "Widgets/SSectionedDetailsViewWidget.h"

#define LOCTEXT_NAMESPACE "FMeshTerrainModeToolkit_Details"

namespace UE::MeshTerrain
{

static TAutoConsoleVariable<int32> CVarDetailsViewConstructionType(
TEXT("MeshTerrainMode.DetailsViewConstructionType"),
0,
TEXT("0 - using existing details view ; 1 - building from scratch"));

FVector2f FMeshTerrainModeToolkit::GetDetailsAlignmentOffset() const
{
	TSharedPtr<UE::ToolWidgets::SDraggableBoxOverlay> OverlayWidget;
	TSharedPtr<SWidget> PaletteWidget;
	if (SubmodeToolPanel.IsValid())
	{
		OverlayWidget = SubmodeToolPanelOverlay;
		PaletteWidget = SubmodeToolPanel;
	}
	else if (SubmodePalette.IsValid())
	{
		OverlayWidget = SubmodePaletteOverlay;
		PaletteWidget = SubmodePalette;
	}

	FVector2f AlignmentOffset = FVector2f::ZeroVector;
	if (OverlayWidget.IsValid())
	{
		AlignmentOffset = OverlayWidget->GetBoxAlignmentOffset();
		const float SubmodePaletteWidth = PaletteWidget->GetPaintSpaceGeometry().GetLocalSize().X + (2 * SubmodePalettePadding);
		AlignmentOffset.X += SubmodePaletteWidth;
	}
	return AlignmentOffset;
}

void FMeshTerrainModeToolkit::MakeDetailsOverlayWidget()
{
	if (SectionedDetailsView)
	{
		MakeSectionedDetailsOverlayWidget();
	}
	else
	{
		MakeFullDetailsOverlayWidget();
	}
}

void FMeshTerrainModeToolkit::MakeFullDetailsOverlayWidget()
{
	const FSlateBrush* OverlayBrush = FMeshTerrainModeStyle::Get()->GetBrush("MeshTerrainMode.OpaqueOverlayBrushNoOutline");
	const FSlateBrush* OverlayBackgroundBrush = FMeshTerrainModeStyle::Get()->GetBrush("MeshTerrainMode.TransparentBackgroundBrush");
	static const FSlateFontInfo TitleFont = FCoreStyle::GetDefaultFontStyle("Bold", 12);

	SAssignNew(DetailsOverlayWidget, UE::ToolWidgets::SDraggableBoxOverlay)
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.InitialAlignmentOffset(GetDetailsAlignmentOffset())
		.Visibility(EVisibility::SelfHitTestInvisible)
		.Content()
		[
			SNew(SBackgroundBlur)
			.BlurStrength(2.0f)
			.Content()
			[
				SNew(SBorder)
				.BorderImage(OverlayBackgroundBrush)
				.Padding(8.0f)
				[
					SNew(SBorder)
					.BorderImage(OverlayBrush)
					.Padding(2.f, 4.f, 2.f, 2.f)
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Bottom)
					[
						SNew(SBox)
						.WidthOverride(300.f)
						.MaxDesiredHeight(400.f)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(0.f, 0.f, 0.f, 2.f)
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.Padding(8.f, 0.f, 0.f, 4.f)
								.VAlign(VAlign_Bottom)
								[
									SNew(SImage)
									.Image_Lambda([this]()
									{
										return ActiveToolIcon;
									})
									.DesiredSizeOverride(FVector2D(16.f))
									.ColorAndOpacity(FSlateColor::UseForeground())
								]
								+ SHorizontalBox::Slot()
								.FillWidth(1.0f)
								.Padding(8.f, 0.f, 0.f, 0.f)
								.VAlign(VAlign_Bottom)
								.HAlign(HAlign_Left)
								[
									SNew(STextBlock)
									.Font(TitleFont)
									.Text_Lambda([this]()
									{
										return ActiveToolName;
									})
								]
							]
							+ SVerticalBox::Slot()
							.FillHeight(1.0f)
							[
								SNew(SScrollBox)
								.Orientation(Orient_Vertical)
								.ConsumeMouseWheel(EConsumeMouseWheel::Always)
								+ SScrollBox::Slot()
								[
									SNew(SVerticalBox)
									+ SVerticalBox::Slot()
									.AutoHeight()
									.Padding(8.f, 0.f, 0.f, 0.f)
									[
										ToolWarningArea.ToSharedRef()
									]
									+ SVerticalBox::Slot()
									.AutoHeight()
									[
										ModeDetailsView.ToSharedRef()
									]
								]
							]
						]
					]
				]
			]
		];
}

void FMeshTerrainModeToolkit::UpdateDetailsOverlayWidgetPosition() const
{
	// Offset the details panel to align it to the right of the tool palette
	if (DetailsOverlayWidget.IsValid())
	{
		const FVector2f AlignmentOffset = GetDetailsAlignmentOffset();
		DetailsOverlayWidget->SetBoxAlignmentOffset(AlignmentOffset, false);
	}
}

void FMeshTerrainModeToolkit::MakeSectionedDetailsOverlayWidget()
{
	const TSharedPtr<SWidget> CloseButton =
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SButton)
			.ContentPadding(2.f)
			.OnClicked_Lambda([this]()
			{
				GetToolkitHost()->RemoveViewportOverlayWidget(DetailsOverlayWidget.ToSharedRef());
					QuickSettingsWidget->SetShowingDetailsView(false);
				return FReply::Handled();
			})
			.ButtonStyle(&FMeshTerrainModeStyle::Get()->GetWidgetStyle<FButtonStyle>("MeshTerrainMode.DetailsViewClose"))
			[
				SNew(SImage)
				.Image(FMeshTerrainModeStyle::Get()->GetBrush("ToolShutdown.Close"))
				.DesiredSizeOverride(FVector2D(16, 16))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		];
	
	SAssignNew(DetailsOverlayWidget, UE::ToolWidgets::SDraggableBoxOverlay)
		.IsDraggable(false)
		.Cursor(EMouseCursor::Default)
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.InitialAlignmentOffset(GetDetailsAlignmentOffset())
		.Visibility(EVisibility::SelfHitTestInvisible)
		.Content()
		[
			SNew(SBorder)
			.BorderImage(FMeshTerrainModeStyle::Get()->GetBrush("MeshTerrainMode.SectionedDetailsViewHeaderBrush"))
			[
				SNew(SBox)
				// TODO : get exact max dimensions
				.WidthOverride(250.f)
				.MaxDesiredHeight(300.f)
				[
					SNew(SScrollBox)
					.Orientation(Orient_Vertical)
					.ConsumeMouseWheel(EConsumeMouseWheel::Always)
					+ SScrollBox::Slot()
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.VAlign(VAlign_Fill)
						.HAlign(HAlign_Fill)
						.AutoHeight()
						[
							SAssignNew(SectionedDetailsViewWidget, UE::MeshTerrain::SSectionedDetailsViewWidget)
							.ToolShutdownButtons(MakeToolShutdownButtons())
							.CloseDetailsViewButton(CloseButton)
						]
					]
				]
			]
		];
}

void FMeshTerrainModeToolkit::RebuildSectionedDetailsOverlayWidget()
{
	if (!bInActiveTool || !SectionedDetailsView.IsValid())
	{
		return;
	}

	// rebuild DetailsView if its valid and displayed normally OR if its valid and displayed by the Quick Settings widget
	if (SectionedDetailsViewWidget.IsValid() && (bShowDetailsOverlayWidget || QuickSettingsWidget->ShowingDetailsView()))
	{
		UInteractiveTool* Tool = GetScriptableEditorMode()->GetToolManager(EToolsContextScope::EdMode)->GetActiveTool(EToolSide::Left);
		ensure(Tool);

		(bShowQuickSettingsOverlayWidget && QuickSettingsWidget->ShowingDetailsView()) ?
			SectionedDetailsViewWidget->SetActiveTool(Tool, ActiveToolIcon, ActiveToolName, false) :
			SectionedDetailsViewWidget->SetActiveTool(Tool, ActiveToolIcon, ActiveToolName);

		if (CVarDetailsViewConstructionType.GetValueOnGameThread() == 0)
		{
			SectionedDetailsViewWidget->SetDetailsView(SectionedDetailsView);
		}
	}

	// add sectioned details overlay to viewport
	if (DetailsOverlayWidget.IsValid())
	{
		GetToolkitHost()->RemoveViewportOverlayWidget(DetailsOverlayWidget.ToSharedRef());
		if (bShowDetailsOverlayWidget || QuickSettingsWidget->ShowingDetailsView())
		{
			UpdateDetailsOverlayWidgetPosition();
			GetToolkitHost()->AddViewportOverlayWidget(DetailsOverlayWidget.ToSharedRef());
		}
	}
}
	
}

#undef LOCTEXT_NAMESPACE