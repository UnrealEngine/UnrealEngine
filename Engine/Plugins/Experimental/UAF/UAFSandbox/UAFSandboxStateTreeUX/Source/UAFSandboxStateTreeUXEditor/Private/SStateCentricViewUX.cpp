// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SStateCentricViewUX.h"

#include "Algo/Reverse.h"
#include "AnimNextStateTree.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/ITextDecorator.h"
#include "Framework/Text/SlateTextRun.h"
#include "Logging/TokenizedMessage.h"
#include "IWorkspaceEditor.h"
#include "IWorkspaceEditorModule.h"
#include "SDropTarget.h"
#include "SStateCentricHubCard.h"
#include "SStateCentricTransitionRow.h"
#include "SStateTreeUXPill.h"
#include "StateTree.h"
#include "StateTreeCompilerLog.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeState.h"
#include "StateTreeUXBinding.h"
#include "StateTreeUXCommands.h"
#include "StateTreeUXSelection.h"
#include "StateTreeViewModel.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Types/ISlateMetaData.h"
#include "UAFSandboxStateTreeUXDragDrop.h"
#include "UAFSandboxStateTreeUXEdits.h"
#include "UAFSandboxStateTreeUXModel.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/NumericTypeInterface.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SStateCentricViewUX"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	/** The lane header's own +: a 20px boxed white button, unlike the grey circled + inside the card. */
	TSharedRef<SWidget> MakeLaneAddButton(const FText& ToolTip, FOnClicked OnClicked)
	{
		const TSharedRef<TWeakPtr<SButton>> ButtonHolder = MakeShared<TWeakPtr<SButton>>();
		auto IsHot = [ButtonHolder]()
		{
			const TSharedPtr<SButton> Pinned = ButtonHolder->Pin();
			return Pinned.IsValid() && Pinned->IsHovered();
		};
		TSharedRef<SButton> Button = SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "NoBorder")
			.ContentPadding(0.0f)
			.ToolTipText(ToolTip)
			.OnClicked(OnClicked)
			[
				SNew(SBox)
				.WidthOverride(20.0f)
				.HeightOverride(20.0f)
				[
					SNew(SBorder)
					.BorderImage(FStyle::SolidBrush())
					.BorderBackgroundColor_Lambda([IsHot]() { return FSlateColor(FLinearColor(1.0f, 1.0f, 1.0f, IsHot() ? 1.0f : 0.22f)); })
					.Padding(1.0f)
					[
						SNew(SBorder)
						.BorderImage(FStyle::SolidBrush())
						.BorderBackgroundColor_Lambda([IsHot]() { return FSlateColor(FLinearColor(0.0f, 0.0f, 0.0f, IsHot() ? 0.45f : 0.25f)); })
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						.Padding(0.0f)
						[
							MakeIcon("plus", 12.0f, FLinearColor::White)
						]
					]
				]
			];
		*ButtonHolder = Button;
		return Button;
	}

	const FTextBlockStyle& GetGettingStartedTextStyle(bool bBold)
	{
		static const FTextBlockStyle Regular = FTextBlockStyle(FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText")).SetColorAndOpacity(FStyle::Color("TextDim"));
		static const FTextBlockStyle Bold = FTextBlockStyle(Regular).SetFont(FCoreStyle::GetDefaultFontStyle("Bold", 9)).SetColorAndOpacity(FStyle::Color("Text"));
		return bBold ? Bold : Regular;
	}

	/** <b>...</> in the Getting started text, set in bold. */
	class FBoldDecorator : public ITextDecorator
	{
	public:
		static TSharedRef<FBoldDecorator> Create()
		{
			return MakeShareable(new FBoldDecorator());
		}

		virtual bool Supports(const FTextRunParseResults& RunParseResult, const FString& Text) const override
		{
			return RunParseResult.Name == TEXT("b");
		}

		virtual TSharedRef<ISlateRun> Create(const TSharedRef<FTextLayout>& TextLayout, const FTextRunParseResults& RunParseResult, const FString& OriginalText, const TSharedRef<FString>& InOutModelText, const ISlateStyle* Style) override
		{
			FRunInfo RunInfo(RunParseResult.Name);
			const FTextRange ModelRange(InOutModelText->Len(), InOutModelText->Len() + RunParseResult.ContentRange.Len());
			InOutModelText->Append(OriginalText.Mid(RunParseResult.ContentRange.BeginIndex, RunParseResult.ContentRange.Len()));
			return FSlateTextRun::Create(RunInfo, InOutModelText, GetGettingStartedTextStyle(true), ModelRange);
		}
	};

	constexpr float HubWidth = 346.0f;
	constexpr float CollapsedLaneWidth = 46.0f;
	constexpr float LaneBuffer = 42.0f;
	constexpr float LaneOuterMargin = 10.0f;
	constexpr float LaneMinGap = 14.0f;

	/** Lane header band whose type tint fades out away from the card, so it points at it. */
	class SLaneHeaderBand : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SLaneHeaderBand) {}
			SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, ETransitionLane InLane, const FLinearColor& InColor)
		{
			Lane = InLane;
			Color = InColor;
			ChildSlot[InArgs._Content.Widget];
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			const float Width = AllottedGeometry.GetLocalSize().X;
			const FLinearColor Clear = Color.CopyWithNewOpacity(0.0f);
			TArray<FSlateGradientStop> Stops;
			if (Lane == ETransitionLane::In)
			{
				Stops.Emplace(FVector2D(0.0f, 0.0f), Color);
				Stops.Emplace(FVector2D(Width * 0.8f, 0.0f), Clear);
			}
			else
			{
				Stops.Emplace(FVector2D(Width * 0.2f, 0.0f), Clear);
				Stops.Emplace(FVector2D(Width, 0.0f), Color);
			}
			FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), MoveTemp(Stops), Orient_Vertical);
			return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 1, InWidgetStyle, bParentEnabled);
		}

	private:
		ETransitionLane Lane = ETransitionLane::In;
		FLinearColor Color;
	};

	TSharedRef<SWidget> MakeFaintMessage(const FText& Text)
	{
		return SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Text)
				.Justification(ETextJustify::Center)
				.LineHeightPercentage(1.3f)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
				.ColorAndOpacity(FStyle::Color("TextFaint"))
				.AutoWrapText(true)
			];
	}

	/** Lays rows out like the design: one centred on the card, two spaced around, three or more spread to its full height. */
	TSharedRef<SWidget> SpreadRows(const TArray<TSharedRef<SWidget>>& Rows)
	{
		TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		auto AddGap = [&Box](float Weight)
		{
			Box->AddSlot()
			.FillHeight(Weight)
			[
				SNew(SSpacer)
				.Size(FVector2D(0.0f, LaneMinGap))
			];
		};

		if (Rows.Num() <= 2)
		{
			AddGap(Rows.Num() == 1 ? 1.0f : 0.5f);
			for (int32 Index = 0; Index < Rows.Num(); ++Index)
			{
				Box->AddSlot().AutoHeight()[Rows[Index]];
				AddGap(Index == Rows.Num() - 1 ? (Rows.Num() == 1 ? 1.0f : 0.5f) : 1.0f);
			}
		}
		else
		{
			for (int32 Index = 0; Index < Rows.Num(); ++Index)
			{
				if (Index > 0)
				{
					AddGap(1.0f);
				}
				Box->AddSlot().AutoHeight()[Rows[Index]];
			}
		}
		return Box;
	}

	FText MakeTransitionListTip(const FText& Heading, const FStateTreeViewModel& ViewModel, const TArray<FStateTreeTransition*>& Transitions)
	{
		TArray<FText> Lines;
		Lines.Add(Heading);
		for (const FStateTreeTransition* Transition : Transitions)
		{
			const UStateTreeState* Source = ViewModel.GetSourceStateFromTransition(Transition);
			Lines.Add(FText::Format(LOCTEXT("TransitionListLine", "- {0} \u2192 {1}"),
				Source ? FText::FromName(Source->Name) : LOCTEXT("NoSource", "- no source -"),
				GetTransitionTargetLabel(*Transition)));
		}
		return FText::Join(FText::FromString(TEXT("\n")), Lines);
	}
}

void SStateCentricViewUX::Construct(const FArguments& InArgs, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InWorkspaceEditor)
{
	Binding = MakeShared<FStateTreeUXBinding>();
	FStateTreeUXBinding::FCallbacks Callbacks;
	Callbacks.OnStateTreeChanged = FSimpleDelegate::CreateSPLambda(this, [this]()
	{
		ExpandedTransitions.Reset();
		// The last compile result belongs to the previous tree
		CompileSummary = FText::GetEmpty();
		CompileDetails = FText::GetEmpty();
		bCompileClean = false;
		bCompileStale = false;
		Rebuild();
	});
	Callbacks.OnContentChanged = FSimpleDelegate::CreateSPLambda(this, [this]()
	{
		// A result from before an edit says nothing about the tree now
		if (!CompileSummary.IsEmpty() && !bCompiling)
		{
			CompileSummary = LOCTEXT("CompileStale", "Not compiled since the last edit");
			CompileDetails = LOCTEXT("CompileStaleTip", "Press Compile to check the tree as it is now.");
			bCompileStale = true;
		}
		RequestRebuild();
	});
	// Num Parents Shown is kept as you move around; Rebuild clamps it to what the new state has
	Callbacks.OnViewStateChanged = FSimpleDelegate::CreateSP(this, &SStateCentricViewUX::RequestRebuild);
	Binding->Initialize(InWorkspaceEditor, MoveTemp(Callbacks));
	if (!InWorkspaceEditor.IsValid())
	{
		Rebuild();
	}
}

void SStateCentricViewUX::ShowStateTree(UStateTree* InStateTree)
{
	Binding->ShowStateTree(InStateTree);
}

void SStateCentricViewUX::RequestRebuild()
{
	// Edits arrive as bursts of notifications; rebuild once on the next frame
	if (bRebuildPending)
	{
		return;
	}
	bRebuildPending = true;
	RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSPLambda(this, [this](double, float)
	{
		bRebuildPending = false;
		Rebuild();
		return EActiveTimerReturnType::Stop;
	}));
}

void SStateCentricViewUX::Rebuild()
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	UStateTreeState* ViewState = ViewModel.IsValid() ? ViewModel->GetViewState() : nullptr;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	if (ViewState == nullptr)
	{
		ChildSlot
		[
			Private::MakeFaintMessage(Binding->GetStateTree() != nullptr
				? LOCTEXT("EmptyTree", "This State Tree has no states yet.")
				: LOCTEXT("NoStateTree", "Open a State Tree in this workspace to see it here."))
		];
		return;
	}

	NumParentsShown = FMath::Clamp(NumParentsShown, 0, GetNumParentsAvailable(*ViewState));

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeToolbar(*ViewState)
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(FStyle::Color("Panel"))
			.Padding(8.0f)
			.AddMetaData<FTagMetaData>(FTagMetaData("UX.Background"))
			.OnMouseButtonDown(this, &SStateCentricViewUX::HandleBackgroundClicked)
			[
				SNew(SScrollBox)
				+ SScrollBox::Slot()
				[
					MakeStage(*ViewState)
				]
			]
		]
	];
}

TSharedRef<SWidget> SStateCentricViewUX::MakeToolbar(UStateTreeState& ViewState)
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
		.Padding(FMargin(8.0f, 6.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("NumParentsShown", "Num Parents Shown:"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(96.0f)
				[
					SNew(SNumericEntryBox<int32>)
					.AllowSpin(false)
					.MinValue(0)
					.MaxValue(GetNumParentsAvailable(ViewState))
					.Value_Lambda([this]() { return TOptional<int32>(NumParentsShown); })
					.OnValueCommitted_Lambda([this, Available = GetNumParentsAvailable(ViewState)](int32 NewValue, ETextCommit::Type)
					{
						NewValue = FMath::Clamp(NewValue, 0, Available);
						if (NewValue != NumParentsShown)
						{
							NumParentsShown = NewValue;
							RequestRebuild();
						}
					})
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 8.0f, 0.0f)
			[
				SNew(STextBlock)
				.AddMetaData<FTagMetaData>(FTagMetaData("UX.CompileSummary"))
				.Text_Lambda([this]() { return CompileSummary; })
				.ToolTipText_Lambda([this]() { return CompileDetails; })
				.ColorAndOpacity_Lambda([this]() { return FSlateColor(bCompileStale ? FStyle::Color("TextFaint") : bCompileClean ? FStyle::Color("State") : FStyle::Color("TickFalse")); })
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(SButton)
				.AddMetaData<FTagMetaData>(FTagMetaData("UX.RunStateTree"))
				.IsEnabled(false)
				.ToolTipText(NotInUAFTip(LOCTEXT("RunWhy", "running a State Tree on its own needs a preview runner UAF does not have; play the character in PIE.")))
				[
					SNew(STextBlock).Text(LOCTEXT("RunStateTree", "Run State Tree"))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.AddMetaData<FTagMetaData>(FTagMetaData("UX.Compile"))
				.ToolTipText(LOCTEXT("CompileTip", "Compile the State Tree and list what is wrong with it"))
				.OnClicked_Lambda([this]()
				{
					RunCompile();
					return FReply::Handled();
				})
				[
					SNew(STextBlock).Text(LOCTEXT("Compile", "Compile"))
				]
			]
		];
}

TSharedRef<SWidget> SStateCentricViewUX::MakeStage(UStateTreeState& ViewState)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	const bool bAnyLaneCollapsed = bInLaneCollapsed || bOutLaneCollapsed;
	TSharedPtr<SStateCentricHubCard> HubCardWidget;

	// Freed width from a collapsed lane goes to the card; the open lane keeps the width it had with both lanes open
	TSharedRef<SGridPanel> Grid = SNew(SGridPanel)
		.FillColumn(0, bAnyLaneCollapsed ? 0.0f : 1.0f)
		.FillColumn(1, bAnyLaneCollapsed ? 1.0f : 0.0f)
		.FillColumn(2, bAnyLaneCollapsed ? 0.0f : 1.0f);

	const int32 InCount = ViewModel->GetStateInTransitions(&ViewState).Num();
	const int32 OutCount = ViewState.Transitions.Num();

	int32 Row = 0;
	Grid->AddSlot(0, Row).Padding(Private::LaneOuterMargin, 0.0f, 0.0f, 14.0f)[MakeLaneHeader(ETransitionLane::In, ViewState, InCount)];
	Grid->AddSlot(2, Row).Padding(0.0f, 0.0f, Private::LaneOuterMargin, 14.0f)[MakeLaneHeader(ETransitionLane::Out, ViewState, OutCount)];
	++Row;

	const TArray<UStateTreeState*> Parents = GetAncestors(ViewState, false);
	for (int32 Index = Parents.Num() - NumParentsShown; Index < Parents.Num(); ++Index)
	{
		UStateTreeState& Parent = *Parents[Index];
		if (!bInLaneCollapsed)
		{
			Grid->AddSlot(0, Row).VAlign(VAlign_Center).Padding(Private::LaneOuterMargin, 0.0f, 0.0f, 0.0f)[MakeParentPreviewCell(ETransitionLane::In, Parent)];
		}
		Grid->AddSlot(1, Row).Padding(0.0f, 0.0f, 0.0f, 4.0f)[MakeParentPreviewCard(Parent)];
		if (!bOutLaneCollapsed)
		{
			Grid->AddSlot(2, Row).VAlign(VAlign_Center).Padding(0.0f, 0.0f, Private::LaneOuterMargin, 0.0f)[MakeParentPreviewCell(ETransitionLane::Out, Parent)];
		}
		++Row;
	}

	const int32 LaneRow = Row;
	Grid->AddSlot(0, Row)[MakeLane(ETransitionLane::In, ViewState)];
	Grid->AddSlot(1, Row)
	[
		SNew(SBox)
		.MinDesiredWidth(Private::HubWidth)
		.WidthOverride(bAnyLaneCollapsed ? FOptionalSize() : FOptionalSize(Private::HubWidth))
		[
			SAssignNew(HubCardWidget, SStateCentricHubCard, ViewModel.ToSharedRef(), &ViewState)
			.WorkspaceEditor(Binding->GetWorkspaceEditor())
		]
	];
	Grid->AddSlot(2, Row)[MakeLane(ETransitionLane::Out, ViewState)];
	++Row;

	if (bAnyLaneCollapsed && bInLaneCollapsed != bOutLaneCollapsed)
	{
		Grid->AddSlot(bInLaneCollapsed ? 2 : 0, Row)
		[
			SNew(SBox)
			.HeightOverride(0.0f)
			.WidthOverride_Lambda([this]()
			{
				const float StageWidth = GetCachedGeometry().GetLocalSize().X - 16.0f;
				return FOptionalSize(FMath::Max((StageWidth - Private::HubWidth) * 0.5f, 120.0f));
			})
		];
	}

	WeakHubCard = HubCardWidget;
	const bool bIsRoot = GetStateKind(ViewState) == EStateKind::Root;
	if (!bIsRoot)
	{
		Grid->SetRowFill(LaneRow, 1.0f);
	}

	TSharedRef<SVerticalBox> Stage = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.Padding(0.0f, 4.0f, 0.0f, 0.0f)
		[
			Grid
		];

	if (bIsRoot)
	{
		Stage->AddSlot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(0.0f, 28.0f, 0.0f, 96.0f)
		[
			MakeGettingStarted()
		];
	}
	else
	{
		Stage->AddSlot().AutoHeight()[SNew(SSpacer).Size(FVector2D(0.0f, 96.0f))];
	}

	if (bIsRoot)
	{
		return Stage;
	}

	// Lanes reach at least the visible height (up to 900px) so a short card does not squash them into a band
	return SNew(SBox)
		.MinDesiredHeight_Lambda([this]()
		{
			const float VisibleHeight = GetCachedGeometry().GetLocalSize().Y - 60.0f;
			return FOptionalSize(FMath::Clamp(VisibleHeight, 0.0f, 900.0f));
		})
		[
			Stage
		];
}

TSharedRef<SWidget> SStateCentricViewUX::MakeLaneHeader(ETransitionLane Lane, UStateTreeState& ViewState, int32 Count)
{
	const bool bIn = Lane == ETransitionLane::In;
	const bool bCollapsed = IsLaneCollapsed(Lane);

	TSharedRef<SButton> CaretButton = SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "NoBorder")
		.ContentPadding(0.0f)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.ToolTipText(bCollapsed
			? (bIn ? LOCTEXT("ShowIn", "Show incoming transitions") : LOCTEXT("ShowOut", "Show outgoing transitions"))
			: (bIn ? LOCTEXT("HideIn", "Hide incoming transitions") : LOCTEXT("HideOut", "Hide outgoing transitions")))
		.OnClicked_Lambda([this, Lane]()
		{
			ToggleLaneCollapsed(Lane);
			return FReply::Handled();
		})
		[
			SNew(SImage)
			// Points away from the card when open, back at it when collapsed
			.Image(FStyle::Icon((bIn != bCollapsed) ? "caretL" : "caretR"))
			.DesiredSizeOverride(FVector2D(12.0f, 12.0f))
			.ColorAndOpacity(FLinearColor::White)
		];
	const TWeakPtr<SButton> WeakCaret = CaretButton;
	TSharedRef<SWidget> Caret = SNew(SBox)
		.WidthOverride(22.0f)
		.HeightOverride(22.0f)
		[
			SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor_Lambda([WeakCaret]()
			{
				const TSharedPtr<SButton> PinnedCaret = WeakCaret.Pin();
				return FSlateColor(PinnedCaret.IsValid() && PinnedCaret->IsHovered() ? FLinearColor(0.0f, 0.0f, 0.0f, 0.28f) : FLinearColor::Transparent);
			})
			.ColorAndOpacity_Lambda([WeakCaret]()
			{
				const TSharedPtr<SButton> PinnedCaret = WeakCaret.Pin();
				return FLinearColor(1.0f, 1.0f, 1.0f, PinnedCaret.IsValid() && PinnedCaret->IsHovered() ? 1.0f : 0.8f);
			})
			.Padding(0.0f)
			[
				CaretButton
			]
		];

	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);
	TArray<TSharedRef<SWidget>> Pieces;
	Pieces.Add(Caret);
	if (!bCollapsed)
	{
		Pieces.Add(SNew(STextBlock)
			.Text(bIn ? LOCTEXT("TransitionsIn", "TRANSITIONS IN") : LOCTEXT("TransitionsOut", "TRANSITIONS OUT"))
			.Font(FStyle::Tracked(FCoreStyle::GetDefaultFontStyle("Bold", 10), 80))
			.ColorAndOpacity(FLinearColor::White));

		// An empty lane is one big add button, so the header only offers "+" once rows exist
		if (Count > 0 && GetStateKind(ViewState) != EStateKind::Root)
		{
			Pieces.Add(SNew(SBox)
				.AddMetaData<FTagMetaData>(FTagMetaData(bIn ? "UX.InAdd" : "UX.OutAdd"))
				[
				Private::MakeLaneAddButton(
				bIn ? LOCTEXT("AddInTip", "Add an incoming transition \u2014 pick the state it comes from") : LOCTEXT("AddOutTip", "Add an outgoing transition \u2014 pick the state it goes to"),
				FOnClicked::CreateSPLambda(this, [this, Lane]()
				{
					OpenAddTransitionMenu(Lane);
					return FReply::Handled();
				}))
				]);
		}
	}
	else
	{
		Pieces.Add(SNew(STextBlock)
			.Text(FText::AsNumber(Count))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
			.ColorAndOpacity(FLinearColor::White));
	}

	if (!bIn)
	{
		Algo::Reverse(Pieces);
		Content->AddSlot().FillWidth(1.0f);
	}
	// 6px from the band's ends, 9px between pieces
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		const bool bOuter = bIn ? Index == 0 : Index == Pieces.Num() - 1;
		const float Left = bIn ? (bOuter ? 6.0f : 9.0f) : 0.0f;
		const float Right = bIn ? 0.0f : (bOuter ? 6.0f : 9.0f);
		Content->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(Left, 0.0f, Right, 0.0f)[Pieces[Index]];
	}

	return SNew(SBox)
		.HeightOverride(32.0f)
		.WidthOverride(bCollapsed ? FOptionalSize(Private::CollapsedLaneWidth) : FOptionalSize())
		[
			SNew(Private::SLaneHeaderBand, Lane, GetKindBarColor(GetStateKind(ViewState)))
			[
				Content
			]
		];
}

TSharedRef<SWidget> SStateCentricViewUX::MakeLane(ETransitionLane Lane, UStateTreeState& ViewState)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	const bool bIn = Lane == ETransitionLane::In;
	const FMargin LanePadding(bIn ? Private::LaneOuterMargin : 0.0f, Private::LaneBuffer, bIn ? 0.0f : Private::LaneOuterMargin, Private::LaneBuffer);

	if (IsLaneCollapsed(Lane))
	{
		return SNew(SBox).WidthOverride(Private::CollapsedLaneWidth + Private::LaneOuterMargin);
	}

	const SStateCentricTransitionRow::FOnToggleExpanded OnToggleExpanded = SStateCentricTransitionRow::FOnToggleExpanded::CreateSP(this, &SStateCentricViewUX::ToggleTransitionExpanded);

	TArray<TSharedRef<SWidget>> Rows;
	if (bIn)
	{
		for (FStateTreeTransition* Transition : ViewModel->GetStateInTransitions(&ViewState))
		{
			const UStateTreeState* Source = ViewModel->GetSourceStateFromTransition(Transition);
			if (UStateTreeState* MutableSource = Source ? ViewModel->GetMutableStateByID(Source->ID) : nullptr)
			{
				Rows.Add(SNew(SStateCentricTransitionRow, ViewModel.ToSharedRef(), MutableSource, Transition->ID)
					.WorkspaceEditor(Binding->GetWorkspaceEditor())
					.Lane(ETransitionLane::In)
					.IsExpanded(ExpandedTransitions.Contains(Transition->ID))
					.OnToggleExpanded(OnToggleExpanded));
			}
		}
	}
	else
	{
		for (const FOutTransition& OutTransition : GetOutTransitionsInEvaluationOrder(ViewState))
		{
			Rows.Add(SNew(SStateCentricTransitionRow, ViewModel.ToSharedRef(), &ViewState, OutTransition.TransitionID)
				.WorkspaceEditor(Binding->GetWorkspaceEditor())
				.Lane(ETransitionLane::Out)
				.PriorityNumber(OutTransition.PriorityNumber)
				.IsExpanded(ExpandedTransitions.Contains(OutTransition.TransitionID))
				.OnToggleExpanded(OnToggleExpanded));
		}
	}

	if (Rows.IsEmpty())
	{
		if (GetStateKind(ViewState) == EStateKind::Root)
		{
			return SNew(SBox)
				.Padding(LanePadding)
				[
					Private::MakeFaintMessage(LOCTEXT("RootLane", "The root is the tree itself.\nTransitions run between the states inside it."))
				];
		}

		const TSharedRef<TWeakPtr<SWidget>> EmptyHolder = MakeShared<TWeakPtr<SWidget>>();
		auto IsHot = [EmptyHolder]()
		{
			const TSharedPtr<SWidget> Pinned = EmptyHolder->Pin();
			return Pinned.IsValid() && Pinned->IsHovered();
		};
		TSharedRef<SBorder> EmptyLane = SNew(SBorder)
				.AddMetaData<FTagMetaData>(FTagMetaData(bIn ? "UX.InLaneAdd" : "UX.OutLaneAdd"))
				.BorderImage(FStyle::SolidBrush())
				.BorderBackgroundColor_Lambda([IsHot]() { return FSlateColor(IsHot() ? FStyle::Blend(FStyle::Color("Panel"), FStyle::Color("State"), 0.07f) : FStyle::Blend(FStyle::Color("Panel"), FLinearColor::White, 0.02f)); })
				.Padding(0.0f)
				.ToolTipText(bIn
					? LOCTEXT("NothingInTip", "Nothing targets this state yet \u2014 drop a state here, or click to pick one")
					: LOCTEXT("NothingOutTip", "This state goes nowhere yet \u2014 drop a state here, or click to pick one"))
				.OnMouseButtonDown_Lambda([this, Lane](const FGeometry&, const FPointerEvent& MouseEvent)
				{
					if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
					{
						return FReply::Unhandled();
					}
					OpenAddTransitionMenu(Lane);
					return FReply::Handled();
				})
				[
					SNew(SDashedBorder)
					.Color_Lambda([IsHot]() { return FSlateColor(IsHot() ? FStyle::Color("State") : FStyle::Color("SlotEdge")); })
					.Thickness(2.0f)
					.Dash(6.0f)
					.Gap(4.0f)
					[
						SNew(SBox)
						.MinDesiredHeight(160.0f)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(0.0f, 0.0f, 7.0f, 0.0f)
							[
								SNew(SImage)
								.Image(FStyle::Icon("plusC"))
								.DesiredSizeOverride(FVector2D(15.0f, 15.0f))
								.ColorAndOpacity_Lambda([IsHot]() { return FSlateColor(IsHot() ? FStyle::Color("State") : FStyle::Color("TextDim")); })
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(bIn ? LOCTEXT("AddTransitionInHead", "Add Transition In") : LOCTEXT("AddTransitionOutHead", "Add Transition"))
								.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
								.ColorAndOpacity_Lambda([IsHot]() { return FSlateColor(IsHot() ? FStyle::Color("State") : FStyle::Color("TextDim")); })
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("OrDropState", " \u2014 or drop a state here"))
								.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
								.ColorAndOpacity_Lambda([IsHot]() { return FSlateColor((IsHot() ? FStyle::Color("State") : FStyle::Color("TextDim")).CopyWithNewOpacity(0.6f)); })
							]
						]
					]
				];
		*EmptyHolder = EmptyLane;
		return MakeLaneDropTarget(Lane, SNew(SBox)
			.Padding(LanePadding)
			[
				EmptyLane
			]);
	}

	// An IN lane with rows takes no drops; the OUT lane always takes a dropped state as a new target
	TSharedRef<SWidget> LaneContent = SNew(SBox)
		.AddMetaData<FTagMetaData>(FTagMetaData(bIn ? "UX.InLane" : "UX.OutLane"))
		.Padding(LanePadding)
		[
			Private::SpreadRows(Rows)
		];
	return bIn ? LaneContent : MakeLaneDropTarget(Lane, LaneContent);
}

TSharedRef<SWidget> SStateCentricViewUX::MakeParentPreviewCell(ETransitionLane Lane, UStateTreeState& Parent)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	const bool bIn = Lane == ETransitionLane::In;
	const TArray<FStateTreeTransition*> Transitions = bIn ? ViewModel->GetStateInTransitions(&Parent) : ViewModel->GetStateOutTransitions(&Parent);
	if (Transitions.IsEmpty())
	{
		return SNullWidget::NullWidget;
	}

	const FText Summary = bIn
		? FText::Format(LOCTEXT("ParentIn", "{0}|plural(one=transition,other=transitions) into {1}"), Transitions.Num(), FText::FromName(Parent.Name))
		: FText::Format(LOCTEXT("ParentOut", "{0}|plural(one=transition,other=transitions) out of {1}"), Transitions.Num(), FText::FromName(Parent.Name));
	const FText Heading = bIn
		? FText::Format(LOCTEXT("ParentInHeading", "{0} \u2014 {1} transitions in"), FText::FromName(Parent.Name), Transitions.Num())
		: FText::Format(LOCTEXT("ParentOutHeading", "{0} \u2014 {1} transitions out"), FText::FromName(Parent.Name), Transitions.Num());

	const TSharedRef<TWeakPtr<SWidget>> BlockHolder = MakeShared<TWeakPtr<SWidget>>();
	auto IsHot = [BlockHolder]()
	{
		const TSharedPtr<SWidget> Pinned = BlockHolder->Pin();
		return Pinned.IsValid() && Pinned->IsHovered();
	};
	TSharedRef<SWidget> Block = SNew(SBorder)
		.BorderImage(FStyle::SolidBrush())
		.BorderBackgroundColor_Lambda([IsHot]() { return FSlateColor(IsHot() ? FStyle::Color("SlotEdge") : FStyle::Color("Chip")); })
		.ColorAndOpacity_Lambda([IsHot]() { return FLinearColor(1.0f, 1.0f, 1.0f, IsHot() ? 1.0f : 0.72f); })
		.Padding(1.0f)
		[
			SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(FStyle::Blend(FStyle::Color("Panel"), FLinearColor::White, 0.035f))
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.Padding(FMargin(8.0f, 0.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(FText::AsNumber(Transitions.Num()))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
					.ColorAndOpacity(FStyle::Color("TextDim"))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(Summary)
					.ColorAndOpacity(FStyle::Color("TextDim"))
				]
			]
		];
	*BlockHolder = Block;
	return SNew(SBox)
		.HeightOverride(26.0f)
		.ToolTipText(Private::MakeTransitionListTip(Heading, *ViewModel, Transitions))
		[
			Block
		];
}

TSharedRef<SWidget> SStateCentricViewUX::MakeParentPreviewCard(UStateTreeState& Parent)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();

	TSharedRef<SWidget> ConditionLine = Parent.EnterConditions.IsEmpty()
		? StaticCastSharedRef<SWidget>(SNew(STextBlock)
			.Text(LOCTEXT("NoParentConditions", "No enter conditions"))
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
			.ColorAndOpacity(FStyle::Color("TextFaint")))
		: StaticCastSharedRef<SWidget>(SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("If", "IF"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
				.ColorAndOpacity(FStyle::Color("TextFaint"))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(STextBlock)
				.Text(GetNodeText(*ViewModel, Parent.EnterConditions[0]))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FStyle::Color("TextDim"))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(Parent.EnterConditions.Num() > 1 ? FText::Format(LOCTEXT("MoreConditions", "( {0} More )"), Parent.EnterConditions.Num() - 1) : FText::GetEmpty())
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FStyle::Color("TextFaint"))
			]);

	const EStateKind ParentKind = GetStateKind(Parent);
	TSharedRef<SWidget> NamePill = SNew(SBorder)
		.BorderImage(FStyle::SolidBrush())
		.BorderBackgroundColor(FStyle::Color("NamePillEdge"))
		.Padding(1.0f)
		[
			SNew(SBox)
			.HeightOverride(26.0f)
			[
				SNew(SBorder)
				.BorderImage(FStyle::SolidBrush())
				.BorderBackgroundColor(FStyle::Color("NamePill"))
				.Padding(0.0f)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					.HAlign(HAlign_Left)
					[
						SNew(SBox).WidthOverride(9.0f)[SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(GetKindColor(ParentKind))]
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(FText::FromName(Parent.Name)).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9)).ColorAndOpacity(FLinearColor::White)
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 7.0f, 0.0f)
					[
						MakeIcon(GetKindIconName(ParentKind), 12.0f, FLinearColor(1.0f, 1.0f, 1.0f, 0.8f))
					]
				]
			]
		];
	return SNew(SBorder)
		.BorderImage(FStyle::SolidBrush())
		.BorderBackgroundColor(FStyle::Color("ParentCardEdge"))
		.ColorAndOpacity(FLinearColor(1.0f, 1.0f, 1.0f, 0.72f))
		.Padding(1.0f)
		.ToolTipText(FText::Format(LOCTEXT("ParentCardTip", "{0} \u2014 double-click to centre it"), GetStatePath(Parent)))
		.OnMouseDoubleClick_Lambda([this, WeakParent = TWeakObjectPtr<UStateTreeState>(&Parent)](const FGeometry&, const FPointerEvent&)
		{
			const TSharedPtr<FStateTreeViewModel> ClickViewModel = Binding->GetViewModel();
			if (ClickViewModel.IsValid() && WeakParent.IsValid())
			{
				CentreOnState(*ClickViewModel, WeakParent.Get());
			}
			return FReply::Handled();
		})
		[
			SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(FStyle::Color("Parent"))
			.Padding(0.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(8.0f, 7.0f, 8.0f, 6.0f))
				[
					NamePill
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox).HeightOverride(1.0f)[SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(FStyle::Color("ParentCondLine"))]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBorder)
					.BorderImage(FStyle::SolidBrush())
					.BorderBackgroundColor(FStyle::Color("ParentCond"))
					.Padding(FMargin(8.0f, 4.0f))
					[
						ConditionLine
					]
				]
			]
		];
}

TSharedRef<SWidget> SStateCentricViewUX::MakeGettingStarted()
{
	auto MakeBullet = [](const FText& Text)
	{
		return SNew(SRichTextBlock)
			.Text(FText::Format(LOCTEXT("Bullet", "{0}  {1}"), MakeGlyph(0x2022), Text))
			.TextStyle(&Private::GetGettingStartedTextStyle(false))
			.DecoratorStyleSet(&FCoreStyle::Get())
			.AutoWrapText(true)
			+ SRichTextBlock::Decorator(Private::FBoldDecorator::Create());
	};

	return SNew(SBox)
		.WidthOverride(720.0f)
		[
			SNew(SDashedBorder)
			.Color(FStyle::Color("BorderCard"))
			[
			SNew(SBox)
			.Padding(FMargin(20.0f, 14.0f, 20.0f, 12.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 6.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("GettingStarted", "Getting started"))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					.ColorAndOpacity(FStyle::Color("Text"))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 2.0f)
				[
					MakeBullet(LOCTEXT("GettingStartedAdd", "Use the <b>State Tree Outliner</> to add new states or groups."))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 2.0f)
				[
					MakeBullet(LOCTEXT("GettingStartedSelect", "<b>Single-click</> a state or group to show its details in the Details panel."))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 2.0f)
				[
					MakeBullet(LOCTEXT("GettingStartedCentre", "<b>Double-click</> a state to bring it into the centre of this view."))
				]
			]
			]
		];
}

int32 SStateCentricViewUX::GetNumParentsAvailable(const UStateTreeState& ViewState) const
{
	return GetAncestors(ViewState, false).Num();
}

bool SStateCentricViewUX::IsLaneCollapsed(ETransitionLane Lane) const
{
	return Lane == ETransitionLane::In ? bInLaneCollapsed : bOutLaneCollapsed;
}

void SStateCentricViewUX::ToggleLaneCollapsed(ETransitionLane Lane)
{
	bool& bCollapsed = Lane == ETransitionLane::In ? bInLaneCollapsed : bOutLaneCollapsed;
	bCollapsed = !bCollapsed;
	RequestRebuild();
}

void SStateCentricViewUX::ToggleTransitionExpanded(const FGuid& TransitionID)
{
	if (ExpandedTransitions.Remove(TransitionID) == 0)
	{
		ExpandedTransitions.Add(TransitionID);
	}
	RequestRebuild();
}

FReply SStateCentricViewUX::HandleBackgroundClicked(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		FSlateApplication::Get().SetKeyboardFocus(SharedThis(this), EFocusCause::Mouse);

		// ClearSelection also resets the centred state, which would jump the view back to the Root
		if (const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel())
		{
			FStateTreeViewModel::FSelectInfo SelectInfo;
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			SelectInfo.bSkipUpdatingViewState = true;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			ViewModel->SetSelection(TArray<TWeakObjectPtr<UStateTreeState>>(), SelectInfo);
		}
	}
	return FReply::Unhandled();
}

TSharedRef<SWidget> SStateCentricViewUX::MakeLaneDropTarget(ETransitionLane Lane, const TSharedRef<SWidget>& Content)
{
	return SNew(SDropTarget)
		.ValidColor(FStyle::Color("Drop"))
		.InvalidColor(FStyle::Color("DropRefuse"))
		.BackgroundImage(FStyle::DropOutlineBrush())
		.VerticalImage(FAppStyle::GetNoBrush())
		.HorizontalImage(FAppStyle::GetNoBrush())
		.OnAllowDrop_Lambda([this](TSharedPtr<FDragDropOperation> Operation)
		{
			const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			const UStateTreeState* ViewState = ViewModel.IsValid() ? ViewModel->GetViewState() : nullptr;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			return Operation.IsValid() && IsStateDrag(*Operation) && ViewState && GetStateKind(*ViewState) != EStateKind::Root;
		})
		.OnIsRecognized_Lambda([](TSharedPtr<FDragDropOperation> Operation)
		{
			return Operation.IsValid() && IsStateDrag(*Operation);
		})
		.OnDropped_Lambda([this, Lane](const FGeometry&, const FDragDropEvent& DragDropEvent)
		{
			const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
			if (ViewModel.IsValid() && DragDropEvent.GetOperation().IsValid())
			{
				AddTransitionWithState(Lane, GetDraggedState(*DragDropEvent.GetOperation(), *ViewModel));
			}
			return FReply::Handled();
		})
		[
			Content
		];
}

void SStateCentricViewUX::OpenAddTransitionMenu(ETransitionLane Lane)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	if (!ViewModel.IsValid())
	{
		return;
	}

	const bool bIn = Lane == ETransitionLane::In;
	TSharedRef<SWidget> Menu = Edits::MakeStatePickerMenu(*ViewModel,
		bIn ? LOCTEXT("NewTransitionFrom", "New transition from") : LOCTEXT("NewTransitionTarget", "New transition target"),
		!bIn,
		[WeakThis = StaticCastWeakPtr<SStateCentricViewUX>(AsWeak()), Lane](UStateTreeState* OtherState)
		{
			if (const TSharedPtr<SStateCentricViewUX> View = WeakThis.Pin())
			{
				View->AddTransitionWithState(Lane, OtherState);
			}
		});
	ShowMenuAtCursor(SharedThis(this), Menu);
}

void SStateCentricViewUX::AddTransitionWithState(ETransitionLane Lane, UStateTreeState* OtherState)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	UStateTreeState* ViewState = ViewModel.IsValid() ? ViewModel->GetViewState() : nullptr;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	if (ViewState == nullptr)
	{
		return;
	}
	if (GetStateKind(*ViewState) == EStateKind::Root)
	{
		ShowToast(LOCTEXT("RootRefusal", "The root is the tree itself \u2014 transitions run between states."));
		return;
	}

	// The new transition opens and is selected, so the next thing to do with it is right there
	auto OpenAndSelect = [this, &ViewModel](UStateTreeState& Owner, const FGuid& NewID)
	{
		if (NewID.IsValid())
		{
			ExpandedTransitions.Add(NewID);
			TransitionSelection::Select(*ViewModel, Owner, NewID);
		}
	};
	if (Lane == ETransitionLane::Out)
	{
		OpenAndSelect(*ViewState, Edits::AddTransition(*ViewModel, *ViewState, OtherState));
		ShowToast(FText::Format(LOCTEXT("NewTransitionToast", "New transition: {0} \u2192 {1}"),
			FText::FromName(ViewState->Name), OtherState ? FText::FromName(OtherState->Name) : LOCTEXT("NoTargetToast", "no target")));
	}
	else if (OtherState)
	{
		OpenAndSelect(*OtherState, Edits::AddTransition(*ViewModel, *OtherState, ViewState));
		ShowToast(FText::Format(LOCTEXT("NewInTransitionToast", "{0} \u2192 {1} \u2014 the transition lives on {0}."), FText::FromName(OtherState->Name), FText::FromName(ViewState->Name)));
	}
}

FReply SStateCentricViewUX::OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// Any press in the view brings the shortcuts here, whichever pill, track or card it lands on; a text field the
	// press lands on still takes focus for itself afterwards
	FSlateApplication::Get().SetKeyboardFocus(SharedThis(this), EFocusCause::Mouse);
	return FReply::Unhandled();
}

FReply SStateCentricViewUX::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	if (!ViewModel.IsValid())
	{
		return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
	}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	UStateTreeState* Centred = ViewModel->GetViewState();
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	const bool bPlain = !InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown() && !InKeyEvent.IsCommandDown();
	if (bPlain && InKeyEvent.GetKey() == EKeys::T && Commands::GetCommandState(*ViewModel) == Centred && Centred)
	{
		OpenAddTransitionMenu(ETransitionLane::Out);
		return FReply::Handled();
	}

	Commands::FViewHooks Hooks;
	Hooks.MenuParent = SharedThis(this);
	Hooks.BeginRename = [this, Centred, WeakViewModel = ViewModel.ToWeakPtr()](UStateTreeState& State)
	{
		const TSharedPtr<SStateCentricHubCard> HubCard = WeakHubCard.Pin();
		const TSharedPtr<FStateTreeViewModel> PinnedViewModel = WeakViewModel.Pin();
		if (&State == Centred && HubCard.IsValid())
		{
			HubCard->BeginRename();
		}
		else if (PinnedViewModel.IsValid())
		{
			Edits::ShowRenamePopup(SharedThis(this), *PinnedViewModel, State);
		}
	};
	Hooks.AfterAdd = [this, WeakViewModel = ViewModel.ToWeakPtr()](UStateTreeState& State)
	{
		if (const TSharedPtr<FStateTreeViewModel> PinnedViewModel = WeakViewModel.Pin())
		{
			Edits::ShowRenamePopup(SharedThis(this), *PinnedViewModel, State);
		}
	};
	const FReply Reply = Commands::HandleKey(*ViewModel, InKeyEvent, Hooks);
	return Reply.IsEventHandled() ? Reply : SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

void SStateCentricViewUX::RunCompile()
{
	UStateTree* StateTree = Binding->GetStateTree();
	if (StateTree == nullptr)
	{
		return;
	}

	FStateTreeCompilerLog Log;
	bool bSucceeded = false;
	{
		TGuardValue<bool> Guard(bCompiling, true);
		bSucceeded = UStateTreeEditingSubsystem::CompileStateTree(StateTree, Log);
	}
	bCompileStale = false;
	TArray<FText> Lines;
	int32 Problems = 0;
	// Go through the tokenized form: FStateTreeCompilerLog's raw message accessors differ between engine branches
	for (const TSharedRef<FTokenizedMessage>& Message : Log.ToTokenizedMessages())
	{
		const EMessageSeverity::Type Severity = Message->GetSeverity();
		Problems += (Severity == EMessageSeverity::Error || Severity == EMessageSeverity::Warning) ? 1 : 0;
		Lines.Add(Message->ToText());
	}

	bCompileClean = bSucceeded && Problems == 0;
	CompileSummary = bCompileClean
		? LOCTEXT("CompileClean", "Compiles: nothing is wrong")
		: FText::Format(LOCTEXT("CompileProblems", "{0} {0}|plural(one=problem,other=problems)"), FMath::Max(Problems, 1));
	CompileDetails = Lines.IsEmpty() ? CompileSummary : FText::Join(FText::FromString(TEXT("\n")), Lines);
}
}

#undef LOCTEXT_NAMESPACE
