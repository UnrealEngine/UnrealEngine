// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SStateTreeUXPill.h"

#include "StateTree.h"
#include "StateTreeState.h"
#include "StateTreeUXSelection.h"
#include "StateTreeViewModel.h"
#include "Styling/CoreStyle.h"
#include "Types/ISlateMetaData.h"
#include "UAFSandboxStateTreeUXDragDrop.h"
#include "UAFSandboxStateTreeUXModel.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SStateTreeUXPill"

namespace UE::UAF::StateTreeUX
{
void SelectState(FStateTreeViewModel& ViewModel, UStateTreeState* State)
{
	FStateTreeViewModel::FSelectInfo SelectInfo;
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	SelectInfo.bSkipUpdatingViewState = true;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	ViewModel.SetSelection(State, SelectInfo);
}

void CentreOnState(FStateTreeViewModel& ViewModel, UStateTreeState* State)
{
	SelectState(ViewModel, State);
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	ViewModel.SetViewState(State);
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}

FText GetPillToolTip(const UStateTreeState& State, bool bWithHint)
{
	TArray<FText> Lines;
	Lines.Add(GetStatePath(State));
	if (const FText Tag = GetStateTypeTag(State); !Tag.IsEmpty())
	{
		Lines.Add(Tag);
	}
	if (const UStateTreeState* Owner = FindAnimationOwner(State))
	{
		Lines.Add(FText::Format(LOCTEXT("PillLogicOnly", "Logic only \u2014 {0} plays the pose"), FText::FromName(Owner->Name)));
	}
	if (bWithHint)
	{
		const EStateKind Kind = GetStateKind(State);
		const FText TypeLabel = Kind == EStateKind::Root ? LOCTEXT("RootTypeLabel", "State Tree Root Node") : GetKindLabel(Kind);
		Lines.Add(FText::Format(LOCTEXT("PillOpenHint", "{0} \u2014 double-click to open it in the State Centric View"), TypeLabel));
		Lines.Add(LOCTEXT("PillKeysHint", "F2 rename \u00b7 G cycle State / Group / Conduit"));
	}
	return FText::Join(FText::FromString(TEXT("\n")), Lines);
}

void SStateTreeUXPill::Construct(const FArguments& InArgs, const TSharedRef<FStateTreeViewModel>& InViewModel, UStateTreeState* InState)
{
	WeakViewModel = InViewModel;
	WeakState = InState;
	AddMetadata(MakeShared<FTagMetaData>(*FString::Printf(TEXT("UX.Pill.%s"), *InState->Name.ToString())));

	const bool bLarge = InArgs._Size == EPillSize::Large;
	const EStateKind Kind = GetStateKind(*InState);

	switch (Kind)
	{
	case EStateKind::Root:
		BodyColor = FStyle::Color("RootPill");
		BodyHoverColor = BodyColor;
		break;
	case EStateKind::Group:
		BodyColor = FStyle::Color("Group");
		BodyHoverColor = FStyle::Color("GroupHi");
		break;
	default:
		BodyColor = FStyle::Color("StatePillBody");
		BodyHoverColor = FStyle::Color("StatePillHover");
		break;
	}

	const FSlateFontInfo NameFont = FCoreStyle::GetDefaultFontStyle("Bold", bLarge ? 10 : 9);

	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);
	if (Kind == EStateKind::State)
	{
		Content->AddSlot()
		.AutoWidth()
		[
			SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(FStyle::Color("State"))
			.Padding(0.0f)
			[
				SNew(SBox)
				.WidthOverride(bLarge ? 11.0f : 8.0f)
			]
		];
	}
	else
	{
		Content->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(6.0f, 0.0f, 0.0f, 0.0f)
		[
			MakeIcon(GetKindIconName(Kind), bLarge ? 14.0f : 12.0f, Kind == EStateKind::Root ? FStyle::Color("RootIcon") : FLinearColor::White)
		];
	}

	Content->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(Kind == EStateKind::State ? (bLarge ? 10.0f : 8.0f) : 5.0f, 0.0f, 11.0f, 0.0f)
	[
		SNew(STextBlock)
		.Text(FText::FromName(InState->Name))
		.Font(NameFont)
		.ColorAndOpacity(Kind == EStateKind::Root ? FStyle::Color("Text") : FLinearColor::White)
		.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
	];

	if (!InArgs._Interactive)
	{
		SetVisibility(EVisibility::HitTestInvisible);
	}
	SetToolTipText(GetPillToolTip(*InState, false));
	if (!InState->bEnabled)
	{
		SetColorAndOpacity(FLinearColor(1.0f, 1.0f, 1.0f, DisabledOpacity));
	}

	// The body is exactly the design's height; selection and focus rings are painted outside it (OnPaint), so they
	// never take room from the pill
	TSharedRef<SOverlay> Body = SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(this, &SStateTreeUXPill::GetBodyColor)
			.Padding(0.0f)
			[
				Content
			]
		];
	if (Kind == EStateKind::State)
	{
		Body->AddSlot()
		[
			SNew(SBorder)
			.BorderImage(FStyle::OutlineBrush("StatePillEdge"))
			.Visibility(EVisibility::HitTestInvisible)
		];
	}
	ChildSlot
	[
		SNew(SBox)
		.HeightOverride(bLarge ? 39.0f : 20.0f)
		[
			Body
		]
	];
}

FReply SStateTreeUXPill::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	if (const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin())
	{
		if (UStateTreeState* State = WeakState.Get())
		{
			SelectState(*ViewModel, State);
		}
	}
	return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
}

FReply SStateTreeUXPill::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// The Root is the tree itself and can be neither end of a transition, so it does not drag
	UStateTreeState* State = WeakState.Get();
	if (State == nullptr || GetStateKind(*State) == EStateKind::Root)
	{
		return FReply::Unhandled();
	}
	return FReply::Handled().BeginDragDrop(FStateDragDropOp::New(*State));
}

FReply SStateTreeUXPill::OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	if (const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin())
	{
		if (UStateTreeState* State = WeakState.Get())
		{
			CentreOnState(*ViewModel, State);
		}
	}
	return FReply::Handled();
}

bool SStateTreeUXPill::IsSelected() const
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	UStateTreeState* State = WeakState.Get();
	if (!ViewModel.IsValid() || State == nullptr || !ViewModel->IsSelected(State))
	{
		return false;
	}
	const UStateTree* StateTree = State->GetTypedOuter<UStateTree>();
	return StateTree == nullptr || !TransitionSelection::HasSelection(*StateTree);
}

bool SStateTreeUXPill::IsFocused() const
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	return ViewModel.IsValid() && WeakState.IsValid() && ViewModel->GetViewState() == WeakState.Get();
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}

int32 SStateTreeUXPill::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 ContentLayer = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	const bool bSelected = IsSelected();
	const bool bFocused = IsFocused();
	if (!bSelected && !bFocused)
	{
		return ContentLayer;
	}

	// Rings from the body outwards, as the design's box-shadows stack: selected is a dark separator, the blue ring and
	// a soft halo; centred is an amber ring; both together put the amber outermost
	const FVector2f Size = AllottedGeometry.GetLocalSize();
	auto DrawFrame = [&AllottedGeometry, &OutDrawElements, &Size](int32 Layer, float Inner, float Thickness, const FLinearColor& Color)
	{
		const float Outer = Inner + Thickness;
		const FVector2f Origin(-Outer, -Outer);
		const FVector2f FullSize = Size + FVector2f(Outer * 2.0f, Outer * 2.0f);
		auto Box = [&](FVector2f Position, FVector2f BoxSize)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(BoxSize, FSlateLayoutTransform(Position)), FStyle::SolidBrush(), ESlateDrawEffect::None, Color);
		};
		Box(Origin, FVector2f(FullSize.X, Thickness));
		Box(FVector2f(Origin.X, Size.Y + Inner), FVector2f(FullSize.X, Thickness));
		Box(FVector2f(Origin.X, -Inner), FVector2f(Thickness, Size.Y + Inner * 2.0f));
		Box(FVector2f(Size.X + Inner, -Inner), FVector2f(Thickness, Size.Y + Inner * 2.0f));
	};
	const int32 RingLayer = ContentLayer + 1;
	if (bSelected)
	{
		DrawFrame(RingLayer, 0.0f, 1.0f, FStyle::Color("SelectSeparator"));
		DrawFrame(RingLayer, 1.0f, 3.0f, FStyle::Color("SelectRing"));
		DrawFrame(RingLayer, 4.0f, 5.0f, bFocused ? FStyle::Color("Focus") : FStyle::Color("SelectRing").CopyWithNewOpacity(0.3f));
	}
	else
	{
		DrawFrame(RingLayer, 0.0f, 2.0f, FStyle::Color("Focus"));
	}
	return RingLayer;
}

FSlateColor SStateTreeUXPill::GetBodyColor() const
{
	return IsHovered() ? BodyHoverColor : BodyColor;
}
}

#undef LOCTEXT_NAMESPACE
