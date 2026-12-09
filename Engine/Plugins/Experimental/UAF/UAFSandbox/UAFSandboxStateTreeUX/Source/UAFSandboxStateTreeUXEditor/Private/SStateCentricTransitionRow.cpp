// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SStateCentricTransitionRow.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "SDropTarget.h"
#include "SStateTreeUXNodeRow.h"
#include "SStateTreeUXPill.h"
#include "StateTree.h"
#include "StateTreeState.h"
#include "StateTreeUXSelection.h"
#include "StateTreeViewModel.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Types/ISlateMetaData.h"
#include "UAFSandboxStateTreeUXDragDrop.h"
#include "UAFSandboxStateTreeUXEdits.h"
#include "UAFSandboxStateTreeUXLibrary.h"
#include "UAFSandboxStateTreeUXModel.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXValueEditors.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SStateCentricTransitionRow"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	constexpr float TrackHeight = 28.0f;
	constexpr float BodyLabelWidth = 92.0f;

	TSharedRef<SWidget> MakeConditionMark(const FStateTreeViewModel& ViewModel, const FStateTreeTransition& Transition)
	{
		TArray<FText> Lines;
		for (const FStateTreeEditorNode& Condition : Transition.Conditions)
		{
			Lines.Add(FText::Format(LOCTEXT("ConditionTipLine", "- {0}"), GetNodeText(ViewModel, Condition)));
		}

		return SNew(SBox)
			.WidthOverride(16.0f)
			.HeightOverride(16.0f)
			.ToolTipText(FText::Format(LOCTEXT("ConditionTip", "{0} {0}|plural(one=condition,other=conditions)\n{1}"), Transition.Conditions.Num(), FText::Join(FText::FromString(TEXT("\n")), Lines)))
			[
				SNew(SBorder)
				.BorderImage(FStyle::RoundedOutlineBrush(8.0f, FStyle::Color("Cond"), 1.0f))
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.Padding(0.0f)
				[
					MakeIcon("condC", 10.0f, FStyle::Color("Cond"))
				]
			];
	}

	TSharedRef<SWidget> MakePriorityBadge(int32 PriorityNumber, bool bFirst, const FText& ToolTip)
	{
		const FLinearColor Ring = FStyle::Color(bFirst ? "P1BadgeText" : "PBadgeRing");
		return SNew(SBox)
			.MinDesiredWidth(23.0f)
			.HeightOverride(16.0f)
			.ToolTipText(ToolTip)
			[
				SNew(SBorder)
				.BorderImage(FStyle::RoundedOutlineBrush(0.0f, Ring, 1.0f))
				.BorderBackgroundColor(FLinearColor::White)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.Padding(FMargin(4.0f, 0.0f))
				[
					SNew(SBorder)
					.BorderImage(FStyle::SolidBrush())
					.BorderBackgroundColor(FLinearColor::Transparent)
					.Padding(0.0f)
					[
						SNew(STextBlock)
						.Text(FText::Format(LOCTEXT("PBadge", "P{0}"), PriorityNumber))
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 7))
						.ColorAndOpacity(FStyle::Color(bFirst ? "P1BadgeText" : "PBadgeText"))
					]
				]
			];
	}

	TSharedRef<SWidget> MakeIconBadge(FName IconName, const FText& ToolTip)
	{
		return SNew(SBox)
			.WidthOverride(16.0f)
			.HeightOverride(16.0f)
			.ToolTipText(ToolTip)
			[
				SNew(SBorder)
				.BorderImage(FStyle::SolidBrush())
				.BorderBackgroundColor(FStyle::Color("PBadge"))
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.Padding(0.0f)
				[
					MakeIcon(IconName, 11.0f, FStyle::Color("PBadgeText"))
				]
			];
	}

	TSharedRef<SWidget> MakeBadge(const FText& Text, const FLinearColor& Fill, const FLinearColor& TextColor, const FText& ToolTip)
	{
		return SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(Fill)
			.Padding(FMargin(5.0f, 1.0f))
			.VAlign(VAlign_Center)
			.ToolTipText(ToolTip)
			[
				SNew(STextBlock)
				.Text(Text)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 7))
				.ColorAndOpacity(TextColor)
			];
	}

	TSharedRef<SWidget> MakeBodyRow(const FText& Label, const TSharedRef<SWidget>& Value, const FText& ToolTip = FText(), bool bInLane = false, float Indent = 48.0f)
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(1.0f)
				[
					SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(FStyle::Color("BodyRowLine"))
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
		SNew(SBox)
		.MinDesiredHeight(24.0f)
		[
		SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(FStyle::Color("BodyRow"))
			.Padding(bInLane ? FMargin(6.0f, 2.0f, Indent, 2.0f) : FMargin(Indent, 2.0f, 6.0f, 2.0f))
			.VAlign(VAlign_Center)
			.ToolTipText(ToolTip)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.WidthOverride(BodyLabelWidth)
					[
						SNew(STextBlock)
						.Text(Label)
						.ColorAndOpacity(FStyle::Color("TextDim"))
					]
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					Value
				]
			]
		]
			];
	}

	FText GetTriggerLabel(EStateTreeTransitionTrigger Trigger)
	{
		return StaticEnum<EStateTreeTransitionTrigger>()->GetDisplayNameTextByValue(static_cast<int64>(Trigger));
	}
}

void SStateCentricTransitionRow::Construct(const FArguments& InArgs, const TSharedRef<FStateTreeViewModel>& InViewModel, UStateTreeState* InOwnerState, const FGuid& InTransitionID)
{
	WeakViewModel = InViewModel;
	WeakOwnerState = InOwnerState;
	TransitionID = InTransitionID;
	Lane = InArgs._Lane;
	bIsExpanded = InArgs._IsExpanded;
	OnToggleExpanded = InArgs._OnToggleExpanded;
	WeakWorkspaceEditor = InArgs._WorkspaceEditor;
	AddMetadata(MakeShared<FTagMetaData>(Lane == ETransitionLane::In ? FName("UX.InRow") : FName("UX.OutRow")));
	if (const FStateTreeTransition* Transition = InOwnerState->Transitions.FindByPredicate([&InTransitionID](const FStateTreeTransition& Candidate) { return Candidate.ID == InTransitionID; }))
	{
		if (!Transition->bTransitionEnabled)
		{
			SetColorAndOpacity(FLinearColor(1.0f, 1.0f, 1.0f, DisabledOpacity));
			SetToolTipText(LOCTEXT("DisabledTransition", "This transition is disabled."));
		}
	}

	TSharedRef<SWidget> Track = MakeTrack(InArgs, *InOwnerState);
	TSharedRef<SWidget> FarEnd = MakeFarEnd(*InOwnerState);

	TSharedRef<SHorizontalBox> Line = SNew(SHorizontalBox);
	if (Lane == ETransitionLane::In)
	{
		Line->AddSlot().AutoWidth().VAlign(VAlign_Center)[FarEnd];
		Line->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center)[Track];
	}
	else
	{
		Line->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center)[Track];
		Line->AddSlot().AutoWidth().VAlign(VAlign_Center)[FarEnd];

		// Priority belongs to the owner's list, so only OUT rows can be deleted from here
		Line->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			MakeRemoveButton(LOCTEXT("DeleteTransition", "Delete Transition"),
				FOnClicked::CreateSP(this, &SStateCentricTransitionRow::HandleDeleteClicked),
				TAttribute<EVisibility>::CreateSP(this, &SStateCentricTransitionRow::GetHoverOnlyVisibility))
		];
	}

	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			Line
		];

	if (bIsExpanded)
	{
		const bool bInLane = Lane == ETransitionLane::In;
		Rows->AddSlot()
		.AutoHeight()
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				MakeExpandedBody(*InOwnerState)
			]
			+ SOverlay::Slot()
			.HAlign(bInLane ? HAlign_Right : HAlign_Left)
			.Padding(bInLane ? FMargin(0.0f, 0.0f, 24.0f, 0.0f) : FMargin(24.0f, 0.0f, 0.0f, 0.0f))
			[
				SNew(SBox)
				.WidthOverride(18.0f)
				.Visibility(EVisibility::HitTestInvisible)
				[
					SNew(SBorder)
					.BorderImage(FStyle::SolidBrush())
					.BorderBackgroundColor_Lambda([this]() { return FSlateColor(IsTransitionSelected() ? FStyle::Color("SelectRing") : FStyle::Color("SpineEdge")); })
					.Padding(FMargin(1.0f, 0.0f))
					[
						SNew(SBorder)
						.BorderImage(FStyle::SolidBrush())
						.BorderBackgroundColor_Lambda([this]() { return FSlateColor(IsTransitionSelected() ? FStyle::Color("TrackSelected") : FStyle::Color("Spine")); })
					]
				]
			]
		];
	}

	if (Lane == ETransitionLane::Out)
	{
		SetToolTipText(FText::Format(LOCTEXT("OutRowTip", "Priority {0} \u2014 drag to reorder; higher in the list wins"), InArgs._PriorityNumber));
	}

	ChildSlot
	.Padding(0.0f, 4.0f)
	[
		Rows
	];
}

TSharedRef<SWidget> SStateCentricTransitionRow::MakeTrack(const FArguments& InArgs, UStateTreeState& OwnerState)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	const FStateTreeTransition* Transition = ViewModel->GetTransitionByID(TransitionID);
	check(Transition);

	const FLinearColor GlyphColor = FStyle::Color("TrackGlyph");

	// One caret for both lanes: right when closed, down when open; it brightens with the track and lights up on hover
	TSharedRef<SWidget> Caret = SNew(SBox)
		.WidthOverride(14.0f)
		.HeightOverride(18.0f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ContentPadding(0.0f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ToolTipText(bIsExpanded ? LOCTEXT("CollapseTip", "Collapse this transition") : LOCTEXT("ExpandTip", "Expand this transition"))
			.OnClicked(this, &SStateCentricTransitionRow::HandleCaretClicked)
			[
				SNew(SImage)
				.Image(FStyle::Icon(bIsExpanded ? "caretD" : "caretR"))
				.ColorAndOpacity_Lambda([this, GlyphColor]() { return FSlateColor(TrackWidget.IsValid() && TrackWidget->IsHovered() ? FLinearColor::White : GlyphColor); })
				.DesiredSizeOverride(FVector2D(11.0f, 11.0f))
			]
		];

	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);
	auto AddAuto = [&Content](const TSharedRef<SWidget>& Widget, float LeftPadding)
	{
		Content->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(LeftPadding, 0.0f, 0.0f, 0.0f)
		[
			Widget
		];
	};

	if (Lane == ETransitionLane::Out)
	{
		AddAuto(Caret, 11.0f);
	}

	if (!Transition->Conditions.IsEmpty())
	{
		AddAuto(Private::MakeConditionMark(*ViewModel, *Transition), 6.0f);
	}

	Content->AddSlot().FillWidth(1.0f);

	if (Transition->Trigger != EStateTreeTransitionTrigger::OnTick)
	{
		AddAuto(Private::MakeIconBadge("bolt", FText::Format(LOCTEXT("TriggerBadgeTip", "Trigger: {0}. UAF tasks never complete, so most UAF transitions use On Tick; this one does not."), Private::GetTriggerLabel(Transition->Trigger))), 4.0f);
	}

	AddAuto(MakeIcon(Lane == ETransitionLane::Out ? "state" : "dotEnd", 12.0f, GlyphColor), 6.0f);

	if (Lane == ETransitionLane::Out)
	{
		if (Transition->Priority != EStateTreeTransitionPriority::Normal)
		{
			const FText PriorityName = StaticEnum<EStateTreeTransitionPriority>()->GetDisplayNameTextByValue(static_cast<int64>(Transition->Priority));
			AddAuto(Private::MakeIconBadge("label", FText::Format(LOCTEXT("PriorityEnumBadgeTip", "Priority: {0}. Transitions with a higher priority are evaluated before every Normal one."), PriorityName)), 6.0f);
		}

		const bool bFirst = InArgs._PriorityNumber == 1;
		AddAuto(Private::MakePriorityBadge(InArgs._PriorityNumber, bFirst,
			FText::Format(LOCTEXT("PBadgeTip", "Priority {0}{1}"), InArgs._PriorityNumber, bFirst ? LOCTEXT("EvaluatedFirst", " \u2014 evaluated first") : FText::GetEmpty())), 6.0f);
	}
	else
	{
		AddAuto(Caret, 4.0f);
		Content->AddSlot().AutoWidth().Padding(11.0f, 0.0f, 0.0f, 0.0f);
	}

	return SNew(SBox)
		.HeightOverride(Private::TrackHeight)
		[
			SAssignNew(TrackWidget, SBorder)
			.AddMetaData<FTagMetaData>(FTagMetaData("UX.Track"))
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(this, &SStateCentricTransitionRow::GetTrackColor)
			.Padding(0.0f)
			.ToolTipText(bIsExpanded
				? LOCTEXT("TrackTipOpen", "Default blend\nThe transition \u2014 click to select it, double-click to collapse")
				: LOCTEXT("TrackTipClosed", "Default blend\nThe transition \u2014 click to select it, double-click to expand"))
			.OnMouseButtonDown(this, &SStateCentricTransitionRow::HandleTrackMouseDown)
			.OnMouseDoubleClick(this, &SStateCentricTransitionRow::HandleTrackDoubleClick)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					Content
				]
				+ SOverlay::Slot()
				[
					SNew(SBorder)
					.BorderImage(FStyle::OutlineBrush("SelectRing"))
					.Visibility_Lambda([this]() { return IsTransitionSelected() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				]
			]
		];
}

bool SStateCentricTransitionRow::IsTransitionSelected() const
{
	const UStateTreeState* OwnerState = WeakOwnerState.Get();
	const UStateTree* StateTree = OwnerState ? OwnerState->GetTypedOuter<UStateTree>() : nullptr;
	return StateTree && TransitionSelection::IsSelected(*StateTree, TransitionID);
}

TSharedRef<SWidget> SStateCentricTransitionRow::MakeFarEnd(UStateTreeState& OwnerState)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	const FStateTreeTransition* Transition = ViewModel->GetTransitionByID(TransitionID);

	UStateTreeState* FarState = nullptr;
	if (Lane == ETransitionLane::In)
	{
		FarState = &OwnerState;
	}
	else if (Transition->State.LinkType == EStateTreeTransitionType::GotoState)
	{
		FarState = ViewModel->GetMutableStateByID(Transition->State.ID);
	}

	TSharedRef<SWidget> Content = FarState
		? StaticCastSharedRef<SWidget>(SNew(SStateTreeUXPill, ViewModel.ToSharedRef(), FarState))
		: StaticCastSharedRef<SWidget>(SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(FStyle::Color("StatePillBody"))
			.VAlign(VAlign_Center)
			.Padding(FMargin(10.0f, 0.0f))
			[
				SNew(STextBlock)
				.Text(GetTransitionTargetLabel(*Transition))
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 10))
				.ColorAndOpacity(FStyle::Color("TextDim"))
			]);

	return SNew(SBox)
		.WidthOverride_Lambda([this]()
		{
			const float RowWidth = GetTickSpaceGeometry().GetLocalSize().X;
			return FOptionalSize(FMath::Clamp(RowWidth * 0.46f, 120.0f, 210.0f));
		})
		.HeightOverride(39.0f)
		[
			Content
		];
}

TSharedRef<SWidget> SStateCentricTransitionRow::MakeExpandedBody(UStateTreeState& OwnerState)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	const FStateTreeTransition* Transition = ViewModel->GetTransitionByID(TransitionID);

	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
	const bool bInLane = Lane == ETransitionLane::In;

	Body->AddSlot().AutoHeight()
	[
		Private::MakeBodyRow(LOCTEXT("TriggerLabel", "Trigger"), SNew(STextBlock).Text(Private::GetTriggerLabel(Transition->Trigger)), FText(), bInLane)
	];

	// Per-transition blend overrides are part of the design but UAF has no data for them; shown greyed for review
	const FText BlendWhy = LOCTEXT("BlendNotInUAFWhy", "a transition cannot override its blend. UAF blends with the target state's Default Transition Blend.");
	Body->AddSlot().AutoHeight()
	[
		MakeNotInUAF(Private::MakeBodyRow(LOCTEXT("BlendLabel", "Blend"),
			SNew(SBox)
			.WidthOverride(150.0f)
			[
				SNew(SComboButton)
				.ButtonContent()
				[
					SNew(STextBlock).Text(LOCTEXT("DefaultBlend", "Default Blend"))
				]
			], FText(), bInLane), BlendWhy)
	];
	const FText BlendSubRows[] = { LOCTEXT("BlendProfile", "Blend Profile"), LOCTEXT("BlendDuration", "Duration"), LOCTEXT("BlendOption", "Blend Option"), LOCTEXT("BlendPhaseSync", "Phase Sync") };
	for (const FText& SubRow : BlendSubRows)
	{
		Body->AddSlot().AutoHeight()
		[
			MakeNotInUAF(Private::MakeBodyRow(SubRow, SNew(STextBlock).Text(MakeGlyph(0x2014)).ColorAndOpacity(FStyle::Color("TextFaint")), FText(), bInLane, 54.0f), BlendWhy)
		];
	}

	if (Transition->bDelayTransition)
	{
		Body->AddSlot().AutoHeight()
		[
			Private::MakeBodyRow(LOCTEXT("DelayLabel", "Delay"),
				SNew(STextBlock).Text(FText::Format(LOCTEXT("DelayValue", "{0}s"), FText::AsNumber(Transition->DelayDuration))),
				LOCTEXT("DelayTip", "Unreal fires the transition after the delay without testing its conditions again."), bInLane)
		];
	}

	// Conditions: the count with "+", then one editable row per condition, each with the transition's yellow edge.
	// Variables and functions dragged from the UAF panels onto this row become conditions of the transition.
	Body->AddSlot().AutoHeight()
	[
		SNew(SDropTarget)
		.ValidColor(FStyle::Color("Drop"))
		.InvalidColor(FStyle::Color("DropRefuse"))
		.BackgroundImage(FStyle::DropOutlineBrush())
		.VerticalImage(FAppStyle::GetNoBrush())
		.HorizontalImage(FAppStyle::GetNoBrush())
		.OnAllowDrop_Lambda([this](TSharedPtr<FDragDropOperation> Operation) { return Operation.IsValid() && CanDropLibraryItemAsCondition(*Operation, WeakWorkspaceEditor.Pin()); })
		.OnIsRecognized_Lambda([](TSharedPtr<FDragDropOperation> Operation) { return Operation.IsValid() && Library::IsLibraryDrag(*Operation); })
		.OnDropped_Lambda([this](const FGeometry&, const FDragDropEvent& DragDropEvent)
		{
			UStateTreeState* EditedOwner = WeakOwnerState.Get();
			if (EditedOwner && DragDropEvent.GetOperation().IsValid())
			{
				DropLibraryItemOnConditions(*EditedOwner, TransitionID, *DragDropEvent.GetOperation(), WeakWorkspaceEditor.Pin());
			}
			return FReply::Handled();
		})
		[
		Private::MakeBodyRow(LOCTEXT("ConditionsLabel", "Conditions"),
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::AsNumber(Transition->Conditions.Num()))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SBox)
				.AddMetaData<FTagMetaData>(FTagMetaData("UX.AddTransitionCondition"))
				[
					MakeAddButton(LOCTEXT("AddTransitionCondition", "Add Condition"), FOnClicked::CreateSP(this, &SStateCentricTransitionRow::HandleAddConditionClicked))
				]
			], FText(), bInLane)
		]
	];

	for (int32 Index = 0; Index < Transition->Conditions.Num(); ++Index)
	{
		const FStateTreeEditorNode& Condition = Transition->Conditions[Index];
		const FText ConditionText = GetConditionRowText(*ViewModel, Condition);
		Body->AddSlot()
		.AutoHeight()
		.Padding(bInLane ? FMargin(6.0f, 3.0f, 54.0f, 0.0f) : FMargin(54.0f, 3.0f, 6.0f, 0.0f))
		[
			SNew(SBorder)
			.BorderImage(FStyle::OutlineBrush("CondItemEdge"))
			.Padding(1.0f)
			[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(3.0f)
				[
					SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(FStyle::Color("Cond"))
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(SBorder)
				.BorderImage(FStyle::SolidBrush())
				.BorderBackgroundColor(FStyle::Color("CondItem"))
				.Padding(0.0f)
				[
					SNew(SStateTreeUXNodeRow, OwnerState)
					.Kind(ENodeRowKind::TransitionCondition)
					.NodeID(Condition.ID)
					.Label(ConditionText)
					[
						MakeListRow(Index + 1, MakeConditionMarks(OwnerState, Condition, Index), ConditionText,
							FText::Format(LOCTEXT("TransitionConditionTip", "Evaluated {0} of {1} \u2014 drag to reorder"), Index + 1, Transition->Conditions.Num()),
							FOnClicked::CreateSPLambda(this, [this, NodeID = Condition.ID]()
							{
								const TSharedPtr<FStateTreeViewModel> EditViewModel = WeakViewModel.Pin();
								UStateTreeState* EditedOwner = WeakOwnerState.Get();
								if (EditViewModel.IsValid() && EditedOwner)
								{
									Edits::DeleteNode(*EditViewModel, *EditedOwner, NodeID);
								}
								return FReply::Handled();
							}),
							LOCTEXT("RemoveTransitionCondition", "Remove this condition"),
							MakeConditionValueEditor(OwnerState, Condition))
					]
				]
			]
			]
		];
	}

	return Body;
}

FReply SStateCentricTransitionRow::HandleTrackMouseDown(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		// Selected first, so the menu's Del hint is true: the Delete key now removes this transition
		const TSharedPtr<FStateTreeViewModel> MenuViewModel = WeakViewModel.Pin();
		if (UStateTreeState* MenuOwner = WeakOwnerState.Get(); MenuViewModel.IsValid() && MenuOwner)
		{
			TransitionSelection::Select(*MenuViewModel, *MenuOwner, TransitionID);
		}
		ShowContextMenu();
		return FReply::Handled();
	}
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	// The transition itself is selected; its owner is selected underneath so Details show the transition's state
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	if (UStateTreeState* OwnerState = WeakOwnerState.Get(); ViewModel.IsValid() && OwnerState)
	{
		TransitionSelection::Select(*ViewModel, *OwnerState, TransitionID);
	}
	return Lane == ETransitionLane::Out ? FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton) : FReply::Handled();
}

FSlateColor SStateCentricTransitionRow::GetTrackColor() const
{
	const bool bHovered = TrackWidget.IsValid() && TrackWidget->IsHovered();
	if (IsTransitionSelected())
	{
		return FStyle::Color(bHovered ? "TrackSelectedHover" : "TrackSelected");
	}
	return FStyle::Color(bHovered ? "TrackHover" : "Track");
}

FReply SStateCentricTransitionRow::HandleTrackDoubleClick(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
{
	OnToggleExpanded.ExecuteIfBound(TransitionID);
	return FReply::Handled();
}

FReply SStateCentricTransitionRow::HandleCaretClicked()
{
	OnToggleExpanded.ExecuteIfBound(TransitionID);
	return FReply::Handled();
}

FReply SStateCentricTransitionRow::HandleDeleteClicked()
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	UStateTreeState* OwnerState = WeakOwnerState.Get();
	if (ViewModel.IsValid() && OwnerState)
	{
		Edits::RemoveTransition(*ViewModel, *OwnerState, TransitionID);
	}
	return FReply::Handled();
}

EVisibility SStateCentricTransitionRow::GetHoverOnlyVisibility() const
{
	return IsHovered() || IsTransitionSelected() ? EVisibility::Visible : EVisibility::Hidden;
}

void SStateCentricTransitionRow::ShowContextMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);
	if (Lane == ETransitionLane::Out)
	{
		MenuBuilder.AddSubMenu(LOCTEXT("RetargetMenu", "Retarget To"), LOCTEXT("RetargetMenuTip", "Point this transition at another state"),
			FNewMenuDelegate::CreateSP(this, &SStateCentricTransitionRow::FillRetargetMenu));
	}
	MenuBuilder.AddMenuEntry(LOCTEXT("DeleteTransitionDel", "Delete Transition  (Del)"), FText::GetEmpty(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSPLambda(this, [this]()
		{
			HandleDeleteClicked();
		})));
	ShowMenuAtCursor(SharedThis(this), MenuBuilder.MakeWidget());
}

void SStateCentricTransitionRow::FillRetargetMenu(FMenuBuilder& MenuBuilder)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	if (!ViewModel.IsValid())
	{
		return;
	}

	MenuBuilder.AddWidget(Edits::MakeStatePickerMenu(*ViewModel, LOCTEXT("NewTarget", "New target"), false,
		[WeakOwnerState = WeakOwnerState, TransitionID = TransitionID](UStateTreeState* NewTarget)
		{
			UStateTreeState* OwnerState = WeakOwnerState.Get();
			if (OwnerState && NewTarget)
			{
				Edits::RetargetTransition(*OwnerState, TransitionID, *NewTarget);
			}
		}), FText::GetEmpty(), true);
}

FReply SStateCentricTransitionRow::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UStateTreeState* OwnerState = WeakOwnerState.Get();
	if (OwnerState == nullptr || Lane != ETransitionLane::Out)
	{
		return FReply::Unhandled();
	}
	return FReply::Handled().BeginDragDrop(FTransitionDragDropOp::New(*OwnerState, TransitionID, LOCTEXT("ReorderHover", "Reorder transition")));
}

void SStateCentricTransitionRow::OnDragLeave(const FDragDropEvent& DragDropEvent)
{
	DropZone = EDropZone::None;
}

FReply SStateCentricTransitionRow::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	DropZone = GetDropZone(MyGeometry, DragDropEvent);
	return DropZone == EDropZone::None ? FReply::Unhandled() : FReply::Handled();
}

FReply SStateCentricTransitionRow::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	const EDropZone Zone = GetDropZone(MyGeometry, DragDropEvent);
	DropZone = EDropZone::None;

	UStateTreeState* OwnerState = WeakOwnerState.Get();
	if (OwnerState == nullptr || Zone == EDropZone::None)
	{
		return FReply::Unhandled();
	}

	if (Zone == EDropZone::Retarget)
	{
		const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
		const UStateTreeState* NewTarget = ViewModel.IsValid() ? GetDraggedState(*DragDropEvent.GetOperation(), *ViewModel) : nullptr;
		if (NewTarget && GetStateKind(*NewTarget) != EStateKind::Root)
		{
			Edits::RetargetTransition(*OwnerState, TransitionID, *NewTarget);
			ShowToast(FText::Format(LOCTEXT("RetargetedToast", "Retargeted: {0} \u2192 {1}"), FText::FromName(OwnerState->Name), FText::FromName(NewTarget->Name)));
		}
		return FReply::Handled();
	}

	const TSharedPtr<FTransitionDragDropOp> TransitionOp = DragDropEvent.GetOperationAs<FTransitionDragDropOp>();
	if (!TransitionOp.IsValid())
	{
		return FReply::Unhandled();
	}
	if (!Edits::MoveTransition(*OwnerState, TransitionOp->TransitionID, TransitionID, Zone == EDropZone::Below))
	{
		ShowToast(LOCTEXT("PriorityRefusal", "List order only decides between transitions of the same priority. Change the priority in Details to move it past this one."));
	}
	return FReply::Handled();
}

int32 SStateCentricTransitionRow::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	int32 MaxLayer = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	if (DropZone == EDropZone::None)
	{
		return MaxLayer;
	}

	++MaxLayer;
	const FVector2f Size = AllottedGeometry.GetLocalSize();
	if (DropZone == EDropZone::Retarget)
	{
		FStyle::PaintInsetFrame(OutDrawElements, MaxLayer, AllottedGeometry, 1.0f, FStyle::Color("Drop"));
	}
	else
	{
		// The amber insertion line marks where the dragged transition will land
		const float LineY = DropZone == EDropZone::Above ? 1.0f : Size.Y - 1.0f;
		FSlateDrawElement::MakeLines(OutDrawElements, MaxLayer, AllottedGeometry.ToPaintGeometry(), { FVector2f(0.0f, LineY), FVector2f(Size.X, LineY) }, ESlateDrawEffect::None, FStyle::Color("Focus"), true, 2.0f);
	}
	return MaxLayer;
}

SStateCentricTransitionRow::EDropZone SStateCentricTransitionRow::GetDropZone(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) const
{
	if (Lane != ETransitionLane::Out)
	{
		return EDropZone::None;
	}

	if (DragDropEvent.GetOperation().IsValid() && IsStateDrag(*DragDropEvent.GetOperation()))
	{
		return EDropZone::Retarget;
	}

	const TSharedPtr<FTransitionDragDropOp> TransitionOp = DragDropEvent.GetOperationAs<FTransitionDragDropOp>();
	if (TransitionOp.IsValid() && TransitionOp->OwnerState == WeakOwnerState && TransitionOp->TransitionID != TransitionID)
	{
		const float LocalY = MyGeometry.AbsoluteToLocal(DragDropEvent.GetScreenSpacePosition()).Y;
		return LocalY < MyGeometry.GetLocalSize().Y * 0.5f ? EDropZone::Above : EDropZone::Below;
	}
	return EDropZone::None;
}

FReply SStateCentricTransitionRow::HandleAddConditionClicked()
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	if (!ViewModel.IsValid())
	{
		return FReply::Handled();
	}

	if (UStateTreeState* OwnerState = WeakOwnerState.Get())
	{
		ShowMenuAtCursor(SharedThis(this), MakeConditionPickerMenu(*ViewModel, *OwnerState, TransitionID));
	}
	return FReply::Handled();
}
}

#undef LOCTEXT_NAMESPACE
