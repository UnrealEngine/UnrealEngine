// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SStateTreeUXNodeRow.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "SStateTreeUXPill.h"
#include "StateTree.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorNode.h"
#include "StateTreeState.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Types/ISlateMetaData.h"
#include "UAFSandboxStateTreeUXDragDrop.h"
#include "UAFSandboxStateTreeUXEdits.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SStateTreeUXNodeRow"

namespace UE::UAF::StateTreeUX
{
void SStateTreeUXNodeRow::Construct(const FArguments& InArgs, UStateTreeState& InState)
{
	WeakState = &InState;
	Kind = InArgs._Kind;
	NodeID = InArgs._NodeID;
	ModifierIndex = InArgs._ModifierIndex;
	Phase = InArgs._Phase;
	bCanChangePhase = InArgs._CanChangePhase;
	Label = InArgs._Label;
	AddMetadata(MakeShared<FTagMetaData>(Kind == ENodeRowKind::Task ? FName("UX.TaskRow") : FName("UX.NodeRow")));
	SetColorAndOpacity(TAttribute<FLinearColor>::CreateSP(this, &SStateTreeUXNodeRow::GetRowColorAndOpacity));
	ChildSlot[InArgs._Content.Widget];
}

bool SStateTreeUXNodeRow::IsLifted() const
{
	if (!FSlateApplication::Get().IsDragDropping())
	{
		return false;
	}
	const TSharedPtr<FDragDropOperation> Content = FSlateApplication::Get().GetDragDroppingContent();
	if (!Content.IsValid() || !Content->IsOfType<FNodeDragDropOp>())
	{
		return false;
	}
	const FNodeDragDropOp& Operation = static_cast<const FNodeDragDropOp&>(*Content);
	if (Operation.OwnerState != WeakState || Operation.Kind != static_cast<uint8>(Kind))
	{
		return false;
	}
	return Kind == ENodeRowKind::Modifier ? Operation.ModifierIndex == ModifierIndex : Operation.NodeID == NodeID;
}

FLinearColor SStateTreeUXNodeRow::GetRowColorAndOpacity() const
{
	return FLinearColor(1.0f, 1.0f, 1.0f, IsLifted() ? 0.35f : 1.0f);
}

FReply SStateTreeUXNodeRow::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		ShowRowMenu();
		return FReply::Handled();
	}
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		// The row takes the press so it can drag; like the rest of the card it leaves the selection alone
		return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
	}
	return FReply::Unhandled();
}

FReply SStateTreeUXNodeRow::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UStateTreeState* State = WeakState.Get();
	if (State == nullptr)
	{
		return FReply::Unhandled();
	}

	TSharedRef<FNodeDragDropOp> Operation = FNodeDragDropOp::New(*State, NodeID, Label);
	Operation->Kind = static_cast<uint8>(Kind);
	Operation->ModifierIndex = ModifierIndex;
	Operation->bCanChangePhase = bCanChangePhase;
	return FReply::Handled().BeginDragDrop(Operation);
}

void SStateTreeUXNodeRow::OnDragLeave(const FDragDropEvent& DragDropEvent)
{
	DropZone = EDropZone::None;
}

FReply SStateTreeUXNodeRow::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	DropZone = GetDropZone(MyGeometry, DragDropEvent);
	return DropZone == EDropZone::None ? FReply::Unhandled() : FReply::Handled();
}

FReply SStateTreeUXNodeRow::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	const EDropZone Zone = GetDropZone(MyGeometry, DragDropEvent);
	DropZone = EDropZone::None;

	UStateTreeState* State = WeakState.Get();
	const TSharedPtr<FNodeDragDropOp> Operation = DragDropEvent.GetOperationAs<FNodeDragDropOp>();
	if (State == nullptr || Zone == EDropZone::None || !Operation.IsValid())
	{
		return FReply::Unhandled();
	}

	const bool bAfter = Zone == EDropZone::Below;
	if (Kind == ENodeRowKind::Modifier)
	{
		const int32 AnchorAfterRemove = ModifierIndex > Operation->ModifierIndex ? ModifierIndex - 1 : ModifierIndex;
		Edits::MoveModifier(*State, Operation->ModifierIndex, bAfter ? AnchorAfterRemove + 1 : AnchorAfterRemove);
		return FReply::Handled();
	}

	TOptional<ETaskPhase> NewPhase;
	if (Kind == ENodeRowKind::Task && Phase != ETaskPhase::EveryPhase)
	{
		NewPhase = Phase;
	}
	if (Edits::MoveNode(*State, Operation->NodeID, NodeID, bAfter, NewPhase))
	{
		ShowReorderToast(*State, Operation->NodeID, Operation->Label);
	}
	return FReply::Handled();
}

int32 SStateTreeUXNodeRow::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	int32 MaxLayer = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	if (DropZone != EDropZone::None)
	{
		// The amber insertion line marks where the dragged row will land
		const FVector2f Size = AllottedGeometry.GetLocalSize();
		const float LineY = DropZone == EDropZone::Above ? 1.0f : Size.Y - 1.0f;
		FSlateDrawElement::MakeLines(OutDrawElements, ++MaxLayer, AllottedGeometry.ToPaintGeometry(), { FVector2f(0.0f, LineY), FVector2f(Size.X, LineY) }, ESlateDrawEffect::None, FStyle::Color("Focus"), true, 2.0f);
	}
	return MaxLayer;
}

SStateTreeUXNodeRow::EDropZone SStateTreeUXNodeRow::GetDropZone(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) const
{
	const TSharedPtr<FNodeDragDropOp> Operation = DragDropEvent.GetOperationAs<FNodeDragDropOp>();
	if (!Operation.IsValid() || Operation->OwnerState != WeakState || Operation->Kind != static_cast<uint8>(Kind))
	{
		return EDropZone::None;
	}
	if (Kind == ENodeRowKind::Modifier ? Operation->ModifierIndex == ModifierIndex : Operation->NodeID == NodeID)
	{
		return EDropZone::None;
	}

	// A task without a phase choice can only reorder inside its own box
	if (Kind == ENodeRowKind::Task && !Operation->bCanChangePhase)
	{
		const UStateTreeState* State = WeakState.Get();
		const bool bSamePhase = State && GetLogicalTasks(*State).ContainsByPredicate([&Operation, this](const FLogicalTask& Task)
		{
			return Task.Node->ID == Operation->NodeID && Task.Phase == Phase;
		});
		if (!bSamePhase)
		{
			return EDropZone::None;
		}
	}

	const float LocalY = MyGeometry.AbsoluteToLocal(DragDropEvent.GetScreenSpacePosition()).Y;
	return LocalY < MyGeometry.GetLocalSize().Y * 0.5f ? EDropZone::Above : EDropZone::Below;
}

void SStateTreeUXNodeRow::ShowRowMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);
	if (Kind == ENodeRowKind::Task)
	{
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("RunIn", "Run In"));
		for (const ETaskPhase MenuPhase : { ETaskPhase::OnEnter, ETaskPhase::OnUpdate, ETaskPhase::OnCompleted, ETaskPhase::OnExit })
		{
			MenuBuilder.AddMenuEntry(GetPhaseLabel(MenuPhase), FText::GetEmpty(), FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([WeakState = WeakState, NodeID = NodeID, MenuPhase]()
					{
						if (UStateTreeState* State = WeakState.Get())
						{
							Edits::SetTaskPhase(*State, NodeID, MenuPhase);
						}
					}),
					FCanExecuteAction::CreateLambda([bCanChange = bCanChangePhase]() { return bCanChange; })));
		}
		MenuBuilder.EndSection();
	}
	MenuBuilder.BeginSection(NAME_None);
	MenuBuilder.AddMenuEntry(LOCTEXT("DeleteRow", "Delete"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([WeakState = WeakState, NodeID = NodeID, RowKind = Kind, RowModifier = ModifierIndex]()
	{
		UStateTreeState* State = WeakState.Get();
		UStateTreeEditingSubsystem* EditingSubsystem = GEditor ? GEditor->GetEditorSubsystem<UStateTreeEditingSubsystem>() : nullptr;
		const UStateTree* StateTree = State ? State->GetTypedOuter<UStateTree>() : nullptr;
		if (State == nullptr)
		{
			return;
		}
		if (RowKind == ENodeRowKind::Modifier)
		{
			Edits::RemoveModifier(*State, RowModifier);
		}
		else if (EditingSubsystem && StateTree)
		{
			if (const TSharedPtr<FStateTreeViewModel> ViewModel = EditingSubsystem->FindOrAddViewModel(const_cast<UStateTree*>(StateTree)))
			{
				Edits::DeleteNode(*ViewModel, *State, NodeID);
			}
		}
	})));
	MenuBuilder.EndSection();
	ShowMenuAtCursor(SharedThis(this), MenuBuilder.MakeWidget());
}

FName GetConditionKindIconName(EConditionKind Kind)
{
	switch (Kind)
	{
	case EConditionKind::Function:
		return "fx";
	case EConditionKind::BranchWindow:
		return "condBranch";
	default:
		return "condVar";
	}
}

FLinearColor GetConditionMarkColor(const FStateTreeEditorNode& Condition)
{
	// A variable test takes its variable type's colour, as the design's Variables panel shows it
	if (const TOptional<Edits::FCompareInfo> Compare = Edits::GetCompareInfo(Condition))
	{
		switch (Compare->Kind)
		{
		case Edits::ECompareKind::Bool:
			return FStyle::Color("TypeBool");
		case Edits::ECompareKind::Float:
			return FStyle::Color("TypeFloat");
		case Edits::ECompareKind::Integer:
			return FStyle::Color("TypeInt");
		case Edits::ECompareKind::Enum:
			return FStyle::Color("TypeEnum");
		}
	}
	return GetConditionKindColor(GetConditionKind(Condition));
}

TSharedRef<SWidget> MakeConditionMarks(UStateTreeState& State, const FStateTreeEditorNode& Condition, int32 Index)
{
	const bool bInverted = IsConditionInverted(Condition);
	const bool bCanFlip = Edits::CanInvertCondition(Condition);

	TSharedRef<SHorizontalBox> Marks = SNew(SHorizontalBox);
	// Unreal groups conditions by indent, so A AND (B OR C) keeps B and C one step in, each step a bracket line
	for (int32 Level = 0; Level < Condition.ExpressionIndent; ++Level)
	{
		Marks->AddSlot()
		.AutoWidth()
		.Padding(0.0f, 0.0f, 7.0f, 0.0f)
		[
			SNew(SBox)
			.WidthOverride(1.0f)
			.HeightOverride(18.0f)
			.ToolTipText(LOCTEXT("ConditionIndentTip", "Grouped with the conditions beside it at this indent"))
			[
				SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(FStyle::Color("Cond").CopyWithNewOpacity(0.6f))
			]
		];
	}

	// Unreal joins conditions with And/Or; the design has no operator, so only the non-default Or is shown
	if (Index > 0 && Condition.ExpressionOperand == EStateTreeExpressionOperand::Or)
	{
		Marks->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("OrOperand", "OR"))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 7))
			.ColorAndOpacity(FStyle::Color("Cond"))
		];
	}

	Marks->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		SNew(SButton)
		.AddMetaData<FTagMetaData>(FTagMetaData("UX.Tick"))
		.ButtonStyle(FAppStyle::Get(), "NoBorder")
		.ContentPadding(0.0f)
		.IsEnabled(bCanFlip)
		.ToolTipText(bCanFlip
			? (bInverted ? LOCTEXT("MustBeFalseFlip", "Must be false \u2014 click to flip") : LOCTEXT("MustBeTrueFlip", "Must be true \u2014 click to flip"))
			: LOCTEXT("NoFlip", "This condition has no true / false switch; set its test on the row"))
		.OnClicked_Lambda([WeakState = TWeakObjectPtr<UStateTreeState>(&State), NodeID = Condition.ID]()
		{
			if (UStateTreeState* EditedState = WeakState.Get())
			{
				Edits::ToggleConditionInverted(*EditedState, NodeID);
			}
			return FReply::Handled();
		})
		[
			MakeIcon(bInverted ? "tickNo" : "tickOk", 14.0f, FStyle::Color(bInverted ? "TickFalse" : "TickTrue"))
		]
	];

	Marks->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(6.0f, 0.0f, 0.0f, 0.0f)
	[
		MakeIcon(GetConditionKindIconName(GetConditionKind(Condition)), 12.0f, GetConditionMarkColor(Condition))
	];
	return Marks;
}
}

#undef LOCTEXT_NAMESPACE
