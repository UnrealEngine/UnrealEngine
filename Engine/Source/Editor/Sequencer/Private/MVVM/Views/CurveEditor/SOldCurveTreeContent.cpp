// Copyright Epic Games, Inc. All Rights Reserved.

#include "SOldCurveTreeContent.h"

#include "CurveEditorSettings.h"
#include "LevelSequence.h"
#include "SelectionSyncUtils.h"
#include "Sequencer.h"
#include "SequencerSettings.h"
#include "SPopoutTabInlineContent.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Misc/TransportControlsHelper.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "Tree/SCurveEditorTree.h"
#include "Tree/SCurveEditorTreeFilterStatusBar.h"
#include "Tree/SCurveEditorTreeTextFilter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBorder.h"

#define LOCTEXT_NAMESPACE "SOldCurveTreeContent"

namespace UE::Sequencer
{
void SOldCurveTreeContent::Construct(
	const FArguments& InArgs, const TSharedRef<FSequencer> InSequencer, const TSharedRef<FCurveEditor>& InCurveEditor
	)
{
	WeakSequencer = InSequencer;
	CurveEditor = InCurveEditor;
	
	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Clipping(EWidgetClipping::ClipToBounds)
			[
				SAssignNew(CurveEditorSearchBox, SCurveEditorTreeTextFilter, InCurveEditor)
			]
		]

		+ SVerticalBox::Slot()
		[
			MakeTreeContent(InCurveEditor)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeFooter(InArgs, InSequencer)
		]
	];
}

void SOldCurveTreeContent::FocusSearchBox()
{
	FSlateApplication::Get().SetKeyboardFocus(CurveEditorSearchBox, EFocusCause::SetDirectly);
}

void SOldCurveTreeContent::FocusPlayTimeDisplay()
{
	PlayTimeDisplay->Setup(); 
	FSlateApplication::Get().SetKeyboardFocus(PlayTimeDisplay, EFocusCause::SetDirectly);
}

void SOldCurveTreeContent::SyncSelection()
{
	if (const TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin())
	{
		Sequencer::SyncSelection(
			Sequencer->GetViewModel()->GetSelection(), CurveEditor.ToSharedRef(), CurveEditorTreeView.ToSharedRef()
			);
	}
}

TSharedRef<SWidget> SOldCurveTreeContent::MakeTreeContent(const TSharedRef<FCurveEditor>& InCurveEditor)
{
	CurveEditorTreeView = SNew(SCurveEditorTree, InCurveEditor);
	return SNew(SOverlay)

		+ SOverlay::Slot()
		[
			SNew(SScrollBorder, CurveEditorTreeView.ToSharedRef())
			[
				CurveEditorTreeView.ToSharedRef()
			]
		]

		+ SOverlay::Slot()
		.VAlign(VAlign_Bottom)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SAssignNew(CurveEditorTreeFilterStatusBar, SCurveEditorTreeFilterStatusBar, InCurveEditor)
				.Visibility(EVisibility::Hidden) // Initially hidden, visible on hover of the info button
			]
		];
}

TSharedRef<SWidget> SOldCurveTreeContent::MakeFooter(const FArguments& InArgs, const TSharedRef<FSequencer> InSequencer)
{
	PlayTimeDisplay = InSequencer->MakePlayTimeDisplay();
	
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Clipping(EWidgetClipping::ClipToBounds)
		.Visibility(this, &SOldCurveTreeContent::GetPopoutTransportControlsVisibility)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			[
				SNew(SButton)
				.VAlign(EVerticalAlignment::VAlign_Center)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText_Lambda([this] { return LOCTEXT("ShowStatus", "Show Status"); })
				.ContentPadding(FMargin(1, 0))
				.OnHovered_Lambda([this] { CurveEditorTreeFilterStatusBar->ShowStatusBar(); })
				.OnUnhovered_Lambda([this] { CurveEditorTreeFilterStatusBar->FadeOutStatusBar(); })
				.OnClicked_Lambda([this] { CurveEditorTreeFilterStatusBar->HideStatusBar(); return FReply::Handled(); })
				[
					SNew(SImage)
					.ColorAndOpacity(FSlateColor::UseForeground())
					.Image(FAppStyle::Get().GetBrush("Icons.Info.Small"))
				]
			]

			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Fill)
			[
				MakePopoutTransportControls(InSequencer, InArgs._TabManager)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Right)
			[
				SNew(SButton)
				.VAlign(EVerticalAlignment::VAlign_Center)
				.ButtonStyle(FAppStyle::Get(), "NoBorder")
				.ContentPadding(FMargin(1, 0))
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Right)
					.Padding(FMargin(3.f, 0.f, 0.f, 0.f))
					[
						SNew(SBorder)
						.BorderImage(nullptr)
						[
							PlayTimeDisplay.ToSharedRef()
						]
					]
				]
			]
		];
}

USequencerSettings* SOldCurveTreeContent::GetSequencerSettings() const
{
	const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
	return Sequencer.IsValid() ? Sequencer->GetSequencerSettings() : nullptr;
}

EVisibility SOldCurveTreeContent::GetPopoutTransportControlsVisibility() const
{
	const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
	if (!Sequencer.IsValid())
	{
		return EVisibility::Collapsed;
	}
	const UMovieSceneSequence* const RootSequence = Sequencer->GetRootMovieSceneSequence();
	if (!RootSequence || !RootSequence->IsA<ULevelSequence>())
	{
		return EVisibility::Visible;
	}
	const USequencerSettings* const SequencerSettings = Sequencer->GetSequencerSettings();
	if (!SequencerSettings)
	{
		return EVisibility::Visible;
	}
	const bool bShowTransportControls = GetDefault<UCurveEditorSettings>()->GetShowTransportControls();
	const bool bTransportControlsPoppedOut = SequencerSettings->AreTransportControlsPoppedOut();
	return (!bShowTransportControls || bTransportControlsPoppedOut) ? EVisibility::Collapsed : EVisibility::Visible;
}
} // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE