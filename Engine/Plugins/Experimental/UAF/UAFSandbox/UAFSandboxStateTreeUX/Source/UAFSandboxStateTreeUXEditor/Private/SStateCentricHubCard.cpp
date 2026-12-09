// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SStateCentricHubCard.h"

#include "AssetThumbnail.h"
#include "Containers/Set.h"
#include "Widgets/Input/SComboButton.h"
#include "IContentBrowserSingleton.h"
#include "ContentBrowserModule.h"
#include "PropertyCustomizationHelpers.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Editor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IWorkspaceEditor.h"
#include "SDropTarget.h"
#include "SStateTreeUXNodeRow.h"
#include "SStateTreeUXPill.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"
#include "StateTreeViewModel.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ThumbnailRendering/ThumbnailManager.h"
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
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SStateCentricHubCard"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	/** States whose Children list is folded, by ID; kept across card rebuilds for the session. */
	TSet<FGuid>& GetFoldedFamilies()
	{
		static TSet<FGuid> Folded;
		return Folded;
	}

	/** Section boxes folded shut, by label ("Modifiers", "On Enter"). Kept for the session, so a fold holds while browsing states. */
	TSet<FString>& GetFoldedBoxes()
	{
		static TSet<FString> Folded;
		return Folded;
	}

	/** What a foldable box lists, so its folded line can count them ("7 modifiers") and its tooltip name them. */
	struct FBoxFold
	{
		FText Singular;
		FText Plural;
		TArray<FText> Names;

		/** The folded line's colour: the box's own hue (Modifiers orange), else dim text. */
		FLinearColor CountColor = FStyle::Color("TextDim");
	};

	/** States whose enter-condition peek is open in a Children or Parents list. */
	TSet<FGuid>& GetOpenPeeks()
	{
		static TSet<FGuid> Open;
		return Open;
	}

	/** The Outliner's elbow for a Parents row: a line down from the parent above, turning into this row's pill. */
	class SChainElbow : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SChainElbow) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			SetVisibility(EVisibility::HitTestInvisible);
		}

		virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
		{
			return FVector2D(14.0f, 23.0f);
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			const float Middle = FMath::RoundToFloat(AllottedGeometry.GetLocalSize().Y * 0.5f);
			const FLinearColor Color = FStyle::Color("Guide");
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(FVector2f(1.0f, Middle), FSlateLayoutTransform(FVector2f(7.0f, 0.0f))), FStyle::SolidBrush(), ESlateDrawEffect::None, Color);
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(FVector2f(7.0f, 1.0f), FSlateLayoutTransform(FVector2f(7.0f, Middle))), FStyle::SolidBrush(), ESlateDrawEffect::None, Color);
			return LayerId + 1;
		}
	};

	/** The design's 12px Task-coloured corner on the thumbnail tile: a right triangle in the top-right corner. */
	class SCornerTriangle : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SCornerTriangle) {}
			SLATE_ARGUMENT(FLinearColor, Color)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			Color = InArgs._Color;
			SetVisibility(EVisibility::HitTestInvisible);
		}

		virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
		{
			return FVector2D(Size, Size);
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			for (int32 Row = 0; Row < static_cast<int32>(Size); ++Row)
			{
				const float Width = Size - Row;
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(FVector2f(Width, 1.0f), FSlateLayoutTransform(FVector2f(Size - Width, static_cast<float>(Row)))), FStyle::SolidBrush(), ESlateDrawEffect::None, Color);
			}
			return LayerId + 1;
		}

	private:
		static constexpr float Size = 12.0f;
		FLinearColor Color = FLinearColor::White;
	};

	constexpr float SecBoxMargin = 7.0f;
	constexpr float ThumbnailSize = 104.0f;

	const FText& GetNotInUAFTip()
	{
		static const FText Tip = NotInUAFTip(LOCTEXT("NotInUAFWhy", "Group and Root modifiers are part of the design proposal and have no backend; a deeper state's animation task replaces its parent's pose."));
		return Tip;
	}

	TSharedRef<SWidget> MakeRegionHeader(const FText& Label, FName IconName, const FLinearColor& IconColor)
	{
		return SNew(SBox)
			.HeightOverride(24.0f)
			[
				SNew(SBorder)
				.BorderImage(FStyle::SolidBrush())
				.BorderBackgroundColor(FStyle::Color("GroupHeader"))
				.Padding(FMargin(8.0f, 0.0f))
				.VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 6.0f, 0.0f)
					[
						MakeIcon(IconName, 13.0f, IconColor)
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(Label.ToUpper())
						.Font(FStyle::Tracked(FCoreStyle::GetDefaultFontStyle("Bold", 8), 60))
						.ColorAndOpacity(FStyle::Color("Text"))
					]
				]
			];
	}

	TSharedRef<SWidget> MakeRegion(const TSharedRef<SWidget>& Header, const TSharedRef<SVerticalBox>& Body)
	{
		return SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(FStyle::Color("RegionFill"))
			.Padding(FMargin(0.0f, 0.0f, 0.0f, SecBoxMargin))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					Header
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					Body
				]
			];
	}

	/** A bounded sub-box with a centred label band, e.g. "Conditions", "On Enter", "Modifiers". */
	TSharedRef<SWidget> MakeSecBox(const FText& Label, const TSharedRef<SWidget>& Content, bool bNotInUAF = false, FOnClicked OnAdd = FOnClicked(), const FText& AddToolTip = FText(), FName IconName = NAME_None, const FLinearColor& IconColor = FLinearColor::White, const FBoxFold* Fold = nullptr)
	{
		const FName BoxTag(*FString::Printf(TEXT("UX.Box.%s"), *Label.ToString()));
		const FString FoldKey = Label.ToString();
		const bool bFoldable = Fold != nullptr && !Fold->Names.IsEmpty();
		auto IsFolded = [bFoldable, FoldKey]() { return bFoldable && GetFoldedBoxes().Contains(FoldKey); };
		TSharedRef<SHorizontalBox> Title = SNew(SHorizontalBox);
		if (!IconName.IsNone())
		{
			Title->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 5.0f, 0.0f)
			[
				MakeIcon(IconName, 12.0f, IconColor)
			];
		}
		Title->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
			.ColorAndOpacity(FStyle::Color("Text"))
		];
		TSharedRef<SOverlay> LabelBand = SNew(SOverlay)
			+ SOverlay::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				Title
			];
		if (bNotInUAF)
		{
			LabelBand->AddSlot()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("NotInUAFTag", "not in UAF yet"))
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 7))
				.ColorAndOpacity(FStyle::Color("TextFaint"))
			];
		}
		if (OnAdd.IsBound())
		{
			LabelBand->AddSlot()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 2.0f, 0.0f)
			[
				MakeAddButton(AddToolTip, OnAdd)
			];
		}

		// A box with rows folds to one counted line; its caret sits at the left of the label band
		TSharedRef<SWidget> FoldedLine = SNullWidget::NullWidget;
		if (bFoldable)
		{
			LabelBand->AddSlot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SButton)
				.AddMetaData<FTagMetaData>(FTagMetaData(*FString::Printf(TEXT("UX.Fold.%s"), *FoldKey)))
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(2.0f, 1.0f))
				.ToolTipText_Lambda([IsFolded, Label]()
				{
					return FText::Format(IsFolded() ? LOCTEXT("UnfoldBoxTip", "Show the {0} list") : LOCTEXT("FoldBoxTip", "Collapse the {0} list"), Label);
				})
				.OnClicked_Lambda([FoldKey]()
				{
					if (GetFoldedBoxes().Remove(FoldKey) == 0)
					{
						GetFoldedBoxes().Add(FoldKey);
					}
					return FReply::Handled();
				})
				[
					SNew(SImage)
					.Image_Lambda([IsFolded]() { return FStyle::Icon(IsFolded() ? "caretR" : "caretD"); })
					.DesiredSizeOverride(FVector2D(10.0f, 10.0f))
					.ColorAndOpacity(FStyle::Color("Chevron"))
				]
			];

			TArray<FText> Lines;
			for (int32 Index = 0; Index < Fold->Names.Num(); ++Index)
			{
				Lines.Add(FText::Format(LOCTEXT("FoldedTipLine", "{0}. {1}"), Index + 1, Fold->Names[Index]));
			}
			const int32 Count = Fold->Names.Num();
			FoldedLine = SNew(SBox)
				.AddMetaData<FTagMetaData>(FTagMetaData(*FString::Printf(TEXT("UX.Folded.%s"), *FoldKey)))
				.Padding(FMargin(12.0f, 3.0f))
				.ToolTipText(FText::Join(FText::FromString(TEXT("\n")), Lines))
				[
					SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("FoldedCount", "{0} {1}"), Count, Count == 1 ? Fold->Singular : Fold->Plural))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.ColorAndOpacity(Fold->CountColor)
				];
		}

		return SNew(SBox)
			.AddMetaData<FTagMetaData>(FTagMetaData(BoxTag))
			.Padding(FMargin(SecBoxMargin, SecBoxMargin, SecBoxMargin, 0.0f))
			.IsEnabled(!bNotInUAF)
			.ToolTipText(bNotInUAF ? GetNotInUAFTip() : FText::GetEmpty())
			[
				SNew(SBorder)
				.BorderImage(FStyle::OutlineBrush("SecBoxEdge"))
				.Padding(1.0f)
				[
					SNew(SBorder)
					.BorderImage(FStyle::SolidBrush())
					.BorderBackgroundColor(FStyle::Color("SecBox"))
					.Padding(0.0f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(SBox)
							.HeightOverride(21.0f)
							[
								SNew(SBorder)
								.BorderImage(FStyle::SolidBrush())
								.BorderBackgroundColor(FStyle::Color("SecLabel"))
								.Padding(0.0f)
								[
									LabelBand
								]
							]
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(SBox)
							.HeightOverride(1.0f)
							[
								SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(FStyle::Color("SecBoxEdge"))
							]
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 3.0f))
						[
							SNew(SBox)
							.Visibility_Lambda([IsFolded]() { return IsFolded() ? EVisibility::Collapsed : EVisibility::Visible; })
							[
								Content
							]
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(SBox)
							.Visibility_Lambda([IsFolded]() { return IsFolded() ? EVisibility::Visible : EVisibility::Collapsed; })
							[
								FoldedLine
							]
						]
					]
				]
			];
	}

	/** Two lines under a slot's mark: a bold dim headline and a faint explanation. */
	TSharedRef<SWidget> MakeSlotNote(const FText& Headline, const FText& Detail)
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			[
				SNew(STextBlock).Text(Headline).Font(FCoreStyle::GetDefaultFontStyle("Bold", 8)).ColorAndOpacity(FStyle::Color("TextDim"))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			[
				SNew(STextBlock).Text(Detail).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8)).ColorAndOpacity(FStyle::Color("TextFaint")).Justification(ETextJustify::Center)
			];
	}

	/** A dashed placeholder slot holding a mark, used for G, R, "Logic only" and the empty animation slot. */
	/** A set-variable task leads with its variable's type icon and a bold "Set", then the variable name as the row text. */
	TSharedRef<SWidget> MakeSetMark(EPropertyBagPropertyType ValueType)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 8.0f, 0.0f)
			[
				MakeIcon("condVar", 12.0f, GetValueTypeColor(ValueType))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, -4.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("SetKeyword", "Set"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.ColorAndOpacity(FStyle::Color("Task"))
			];
	}

	TSharedRef<SWidget> MakeMarkSlot(const TSharedRef<SWidget>& Mark, const FText& ToolTip)
	{
		return SNew(SBox)
			.Padding(FMargin(SecBoxMargin, SecBoxMargin, SecBoxMargin, 0.0f))
			.ToolTipText(ToolTip)
			[
				SNew(SDashedBorder)
				.Color(FStyle::Color("SlotEdge"))
				[
					SNew(SBox)
					.Padding(1.0f)
					[
					// At least 64 tall, growing with its content, with the same gap above and below the mark
					SNew(SBox)
					.MinDesiredHeight(64.0f)
					[
						SNew(SBorder)
						.BorderImage(FStyle::SolidBrush())
						.BorderBackgroundColor(FStyle::Color("Slot"))
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						.Padding(FMargin(8.0f, 10.0f))
						[
							Mark
						]
					]
					]
				]
			];
	}

	TSharedRef<SWidget> MakeBigLetter(const FText& Letter, const FLinearColor& Color)
	{
		return SNew(STextBlock)
			.Text(Letter)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 20))
			.ColorAndOpacity(Color);
	}

	TSharedRef<SWidget> MakePropagationChip(FName IconName, const FLinearColor& IconColor, int32 Count, const FText& ToolTip, bool bNotInUAF = false)
	{
		// A chip with no backend reads differently from an empty one: a dash for its count and a dashed edge
		TSharedRef<SWidget> Inner = SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(FStyle::Color("Input"))
			.Padding(FMargin(4.0f, 1.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					MakeIcon(IconName, 11.0f, IconColor)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SBorder)
					.BorderImage(FStyle::SolidBrush())
					.BorderBackgroundColor(FStyle::Color("Chip"))
					.Padding(FMargin(4.0f, 0.0f))
					[
						SNew(STextBlock)
						.Text(bNotInUAF ? MakeGlyph(0x2014) : FText::AsNumber(Count))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 7))
						.ColorAndOpacity(FStyle::Color("ChipText"))
					]
				]
			];
		TSharedRef<SWidget> Framed = bNotInUAF
			? StaticCastSharedRef<SWidget>(SNew(SDashedBorder).Color(FStyle::Color("BorderCard")).Dash(3.0f).Gap(2.0f)[SNew(SBox).Padding(1.0f)[Inner]])
			: StaticCastSharedRef<SWidget>(SNew(SBorder).BorderImage(FStyle::OutlineBrush("BorderCard")).Padding(1.0f)[Inner]);
		return SNew(SBox)
			.Padding(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
			.ToolTipText(ToolTip)
			// The strip never hides an empty chip, so it does not shift under the eye
			.RenderOpacity(Count == 0 || bNotInUAF ? 0.35f : 1.0f)
			[
				Framed
			];
	}
}

void SStateCentricHubCard::Construct(const FArguments& InArgs, const TSharedRef<FStateTreeViewModel>& InViewModel, UStateTreeState* InState)
{
	WeakViewModel = InViewModel;
	WeakState = InState;
	WeakWorkspaceEditor = InArgs._WorkspaceEditor;

	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
	Body->AddSlot().AutoHeight()[MakeHeader(*InState)];
	Body->AddSlot().AutoHeight()[MakeAnimationRegion(*InState)];
	if (GetStateKind(*InState) != EStateKind::Root)
	{
		Body->AddSlot().AutoHeight()[MakeEnterConditionsRegion(*InState)];
	}
	Body->AddSlot().AutoHeight()[MakeLogicalTasksRegion(*InState)];
	Body->AddSlot().AutoHeight()[MakeFamilyRegion(*InState)];
	Body->AddSlot().FillHeight(1.0f);

	// A State takes an animation asset dropped anywhere on its card, not just on its tile; Groups and the Root play no pose
	const TSharedRef<SWidget> Content = GetStateKind(*InState) == EStateKind::State ? MakeAnimationDropTarget(Body) : StaticCastSharedRef<SWidget>(Body);

	// A press on the card keeps the selection (the design's KEEPS_SELECTION) and stops the canvas clearing it;
	// the header is where the centred state itself is selected
	ChildSlot
	[
		SNew(SBorder)
		.AddMetaData<FTagMetaData>(FTagMetaData("UX.Card"))
		.BorderImage(FStyle::OutlineBrush("BorderSoft"))
		.Padding(1.0f)
		.OnMouseButtonDown_Lambda([](const FGeometry&, const FPointerEvent&)
		{
			return FReply::Handled();
		})
		[
			SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(FStyle::Color("Card"))
			.Padding(0.0f)
			[
				Content
			]
		]
	];
}

int32 SStateCentricHubCard::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	// The design's 0 2px 14px rgba(0,0,0,.45): a few widening, fading frames under the card
	const FVector2f Size = AllottedGeometry.GetLocalSize();
	constexpr int32 ShadowSteps = 7;
	for (int32 Step = ShadowSteps; Step >= 1; --Step)
	{
		const float Spread = Step * 2.0f;
		const float Alpha = 0.45f / (ShadowSteps + 1) * (ShadowSteps + 1 - Step) * 0.35f;
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(Size + FVector2f(Spread * 2.0f, Spread * 2.0f), FSlateLayoutTransform(FVector2f(-Spread, -Spread + 2.0f))), FStyle::SolidBrush(), ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, Alpha));
	}
	const int32 ContentLayer = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 1, InWidgetStyle, bParentEnabled);
	FStyle::PaintInsetFrame(OutDrawElements, ContentLayer + 1, AllottedGeometry, 1.0f, FStyle::Color("CardInnerEdge"));
	return ContentLayer + 1;
}

TSharedRef<SWidget> SStateCentricHubCard::MakeAssignAnimationButton()
{
	const TSharedRef<TWeakPtr<SButton>> ButtonHolder = MakeShared<TWeakPtr<SButton>>();
	auto IsHot = [ButtonHolder]()
	{
		const TSharedPtr<SButton> PinnedButton = ButtonHolder->Pin();
		return PinnedButton.IsValid() && PinnedButton->IsHovered();
	};
	TSharedRef<SButton> Button = SNew(SButton)
		.AddMetaData<FTagMetaData>(FTagMetaData("UX.AssignAnimation"))
		.ButtonStyle(FAppStyle::Get(), "NoBorder")
		.ContentPadding(0.0f)
		.ToolTipText(LOCTEXT("AssignAnimationTaskTip", "Pick the pose this state plays"))
		.OnClicked(MakeOpenMenuHandler([this]()
		{
			UStateTreeState* EditedState = WeakState.Get();
			return EditedState ? MakeAnimationAssetPicker(*EditedState) : SNullWidget::NullWidget;
		}))
		[
			SNew(SDashedBorder)
			.Color_Lambda([IsHot]() { return FSlateColor(IsHot() ? FStyle::Color("State") : FStyle::Color("SlotEdge")); })
			[
				SNew(SBox)
				.HeightOverride(64.0f)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 6.0f, 0.0f)
					[
						SNew(SImage)
						.Image(FStyle::Icon("plusC"))
						.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
						.ColorAndOpacity_Lambda([IsHot]() { return FSlateColor(IsHot() ? FStyle::Color("State") : FStyle::Color("TextDim")); })
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("AssignAnimationTask", "Assign animation pose task"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.ColorAndOpacity_Lambda([IsHot]() { return FSlateColor(IsHot() ? FStyle::Color("State") : FStyle::Color("TextDim")); })
					]
				]
			]
		];
	*ButtonHolder = Button;
	return SNew(SBox)
		.Padding(FMargin(Private::SecBoxMargin, Private::SecBoxMargin, Private::SecBoxMargin, 0.0f))
		[
			Button
		];
}

TSharedRef<SWidget> SStateCentricHubCard::MakeAnimationDropTarget(const TSharedRef<SWidget>& Content)
{
	return SNew(SDropTarget)
		.AddMetaData<FTagMetaData>(FTagMetaData("UX.AnimationDrop"))
		.ValidColor(FStyle::Color("Drop"))
		.InvalidColor(FStyle::Color("DropRefuse"))
		.BackgroundImage(FStyle::DropOutlineBrush())
		.VerticalImage(FAppStyle::GetNoBrush())
		.HorizontalImage(FAppStyle::GetNoBrush())
		.OnIsRecognized_Lambda([](TSharedPtr<FDragDropOperation> Operation)
		{
			return Operation.IsValid() && Operation->IsOfType<FAssetDragDropOp>();
		})
		.OnAllowDrop_Lambda([](TSharedPtr<FDragDropOperation> Operation)
		{
			if (!Operation.IsValid() || !Operation->IsOfType<FAssetDragDropOp>())
			{
				return false;
			}
			const TArray<FAssetData>& Assets = StaticCastSharedPtr<FAssetDragDropOp>(Operation)->GetAssets();
			return Assets.Num() == 1 && Edits::CanUseAsAnimationAsset(Assets[0]);
		})
		.OnDropped_Lambda([this](const FGeometry&, const FDragDropEvent& DragDropEvent)
		{
			const TSharedPtr<FAssetDragDropOp> AssetOp = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
			UStateTreeState* EditedState = WeakState.Get();
			if (AssetOp.IsValid() && EditedState && AssetOp->GetAssets().Num() == 1)
			{
				if (UObject* Asset = AssetOp->GetAssets()[0].GetAsset(); Asset && Edits::SetAnimationAsset(*EditedState, *Asset))
				{
					ShowToast(FText::Format(LOCTEXT("AnimationDropped", "{0} now plays {1}"), FText::FromName(EditedState->Name), FText::FromString(Asset->GetName())));
				}
			}
			return FReply::Handled();
		})
		[
			Content
		];
}

TSharedRef<SWidget> SStateCentricHubCard::MakeAssetActionButtons(UObject* Asset)
{
	// The stock asset picker's two buttons, with its icons: use the Content Browser selection, and browse to the asset
	const TWeakObjectPtr<UObject> WeakAsset = Asset;
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.0f, 0.0f)
		[
			PropertyCustomizationHelpers::MakeUseSelectedButton(FSimpleDelegate::CreateSPLambda(this, [this]()
			{
				UStateTreeState* EditedState = WeakState.Get();
				TArray<FAssetData> Selected;
				FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().GetSelectedAssets(Selected);
				const FAssetData* Usable = Selected.FindByPredicate([](const FAssetData& AssetData) { return Edits::CanUseAsAnimationAsset(AssetData); });
				if (EditedState == nullptr)
				{
					return;
				}
				if (Usable == nullptr)
				{
					ShowToast(LOCTEXT("NoUsableSelection", "Select an animation asset in the Content Browser first."));
					return;
				}
				if (UObject* SelectedAsset = Usable->GetAsset())
				{
					Edits::SetAnimationAsset(*EditedState, *SelectedAsset);
				}
			}), LOCTEXT("UseSelectedTip", "Use the asset selected in the Content Browser"))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.0f, 0.0f)
		[
			PropertyCustomizationHelpers::MakeBrowseButton(FSimpleDelegate::CreateLambda([WeakAsset]()
			{
				if (UObject* BrowseTo = GetOpenableAsset(WeakAsset.Get()); BrowseTo && GEditor)
				{
					GEditor->SyncBrowserToObjects(TArray<UObject*>{ BrowseTo });
				}
			}), LOCTEXT("BrowseAssetTip", "Browse to the asset in the Content Browser"), TAttribute<bool>(Asset != nullptr))
		];
}

TSharedRef<SWidget> SStateCentricHubCard::MakeHeader(UStateTreeState& State)
{
	const EStateKind Kind = GetStateKind(State);

	return SNew(SBox)
		.HeightOverride(36.0f)
		.ToolTipText(FText::Format(LOCTEXT("HeaderTip", "{0} \u2014 double-click to rename"), GetStatePath(State)))
		[
			SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(GetKindBarColor(Kind))
			.Padding(0.0f)
			.AddMetaData<FTagMetaData>(FTagMetaData("UX.CardHeader"))
			.OnMouseButtonDown_Lambda([this](const FGeometry&, const FPointerEvent& MouseEvent)
			{
				const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
				if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && ViewModel.IsValid() && WeakState.IsValid())
				{
					SelectState(*ViewModel, WeakState.Get());
				}
				return FReply::Handled();
			})
			.OnMouseDoubleClick_Lambda([this](const FGeometry&, const FPointerEvent&)
			{
				if (NameEditor.IsValid())
				{
					NameEditor->EnterEditingMode();
				}
				return FReply::Handled();
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBorder)
					.BorderImage(FStyle::SolidBrush())
					.BorderBackgroundColor(GetKindColor(Kind))
					.Padding(0.0f)
					[
						SNew(SBox)
						.WidthOverride(8.0f)
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(12.0f, 0.0f, 8.0f, 0.0f)
				[
					MakeIcon(GetKindIconName(Kind), 14.0f, Kind == EStateKind::Root ? FStyle::Color("RootIcon") : FLinearColor::White)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SAssignNew(NameEditor, SInlineEditableTextBlock)
					.Style(&FStyle::InlineRenameStyle())
					.Text(FText::FromName(State.Name))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					.ColorAndOpacity(FLinearColor::White)
					.IsSelected_Lambda([]() { return false; })
					.OnTextCommitted(this, &SStateCentricHubCard::HandleNameCommitted)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8.0f, 0.0f, 12.0f, 0.0f)
				[
					SNew(STextBlock)
					.Visibility(GetStateTypeTag(State).IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible)
					.Text(GetStateTypeTag(State))
					.Font(FStyle::Tracked(FCoreStyle::GetDefaultFontStyle("Regular", 7), 100))
					.ColorAndOpacity(FStyle::Color("TextDim"))
				]
			]
		];
}

TSharedRef<SWidget> SStateCentricHubCard::MakeAnimationRegion(UStateTreeState& State)
{
	const EStateKind Kind = GetStateKind(State);
	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);

	FAnimationTaskInfo AnimationTask;
	if (FindAnimationTask(State, AnimationTask))
	{
		TSharedRef<SWidget> ThumbnailWidget = MakeAssignAnimationButton();
		FText AssetName;
		FText AssetKind;
		const FSlateBrush* AssetKindIcon = nullptr;
		if (UObject* Asset = AnimationTask.Asset)
		{
			// Classes (a Control Rig's generated class, say) and assets with no renderer have no thumbnail and draw
			// black, so they show their class icon on the tile instead
			const UClass* AssetClass = Cast<UClass>(Asset) ? Cast<UClass>(Asset) : Asset->GetClass();
			// The plugin's own art is a finished square with its own border, so it fills the tile inside the 1px edge
			const bool bOwnArt = FStyle::HasOwnAssetIcon(Asset);
			const float OwnArtSize = Private::ThumbnailSize - 2.0f;
			TSharedRef<SWidget> Picture = SNew(SImage)
				.Image(FStyle::AssetIcon(Asset, true))
				.DesiredSizeOverride(bOwnArt ? FVector2D(OwnArtSize, OwnArtSize) : FVector2D(44.0f, 44.0f))
				.ColorAndOpacity(bOwnArt ? FLinearColor::White : FStyle::Color("ThumbIcon"));
			if (!Asset->IsA<UClass>() && UThumbnailManager::Get().GetRenderingInfo(Asset) != nullptr)
			{
				Thumbnail = MakeShared<FAssetThumbnail>(Asset, Private::ThumbnailSize, Private::ThumbnailSize, UThumbnailManager::Get().GetSharedThumbnailPool());
				Picture = Thumbnail->MakeThumbnailWidget();
			}

			TSharedRef<SBorder> Tile = SNew(SBorder)
				.BorderImage(FStyle::SolidBrush())
				.Padding(1.0f);
			const TWeakPtr<SBorder> WeakTile = Tile;
			Tile->SetBorderBackgroundColor(TAttribute<FSlateColor>::CreateLambda([WeakTile]()
			{
				const TSharedPtr<SBorder> PinnedTile = WeakTile.Pin();
				return FSlateColor(PinnedTile.IsValid() && PinnedTile->IsHovered() ? FStyle::Color("State") : FStyle::Color("ThumbEdge"));
			}));
			Tile->SetContent(
				SNew(SBorder)
				.BorderImage(FStyle::SolidBrush())
				.BorderBackgroundColor(FStyle::Color("Thumb"))
				.Padding(0.0f)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						Picture
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Top)
					[
						SNew(Private::SCornerTriangle).Color(FStyle::Color("Task"))
					]
				]);

			ThumbnailWidget = SNew(SBorder)
				.BorderImage(FAppStyle::GetNoBrush())
				.Padding(0.0f)
				.ToolTipText(FText::Format(LOCTEXT("ThumbTip", "{0} \u2014 {1}\nDouble-click to open it, or drop another asset here to replace it"), FText::FromString(GetOpenableAsset(Asset)->GetName()), GetOpenableAsset(Asset)->GetClass()->GetDisplayNameText()))
				// The asset is never pushed into the workspace Details panel: its StateTree binding extension assumes every
				// object it shows belongs to a State Tree and crashes on anything else. The Browse button finds the asset.
				.OnMouseButtonDown_Lambda([](const FGeometry&, const FPointerEvent& MouseEvent)
				{
					return MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton ? FReply::Handled() : FReply::Unhandled();
				})
				.OnMouseDoubleClick_Lambda([WeakAsset = TWeakObjectPtr<UObject>(Asset)](const FGeometry&, const FPointerEvent&)
				{
					// A Control Rig is held as its generated class; the editor opens for the Blueprint behind it
					if (UObject* AssetToOpen = GetOpenableAsset(WeakAsset.Get()))
					{
						GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(AssetToOpen);
					}
					return FReply::Handled();
				})
				[
					SNew(SBox)
					.WidthOverride(Private::ThumbnailSize)
					.HeightOverride(Private::ThumbnailSize)
					[
						Tile
					]
				];
			// A Blueprint-generated class (a Control Rig, say) is shown as the asset that made it
			const UClass* GeneratedClass = Cast<UClass>(Asset);
			const UObject* NamedAsset = GeneratedClass && GeneratedClass->ClassGeneratedBy ? GeneratedClass->ClassGeneratedBy.Get() : Asset;
			AssetName = FText::FromString(NamedAsset->GetName());
			AssetKind = NamedAsset->GetClass()->GetDisplayNameText();
			AssetKindIcon = FStyle::AssetIcon(NamedAsset, false);
		}

		Body->AddSlot()
		.AutoHeight()
		.Padding(FMargin(Private::SecBoxMargin, Private::SecBoxMargin, Private::SecBoxMargin, 0.0f))
		[
			SNew(SBorder)
			.BorderImage(FStyle::OutlineBrush("SecBoxEdge"))
			.Padding(1.0f)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
				SNew(SBorder)
				.BorderImage(FStyle::SolidBrush())
				.BorderBackgroundColor(FStyle::Color("SecBox"))
				.Padding(10.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					[
						ThumbnailWidget
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					.Padding(0.0f, 6.0f, 0.0f, 0.0f)
					[
						SNew(SComboButton)
						.AddMetaData<FTagMetaData>(FTagMetaData("UX.AnimationCombo"))
						.ButtonStyle(FAppStyle::Get(), "NoBorder")
						.ContentPadding(FMargin(4.0f, 1.0f))
						.ToolTipText(LOCTEXT("AnimationComboTip", "Pick a different animation asset"))
						.OnGetMenuContent_Lambda([this]()
						{
							UStateTreeState* EditedState = WeakState.Get();
							return EditedState ? MakeAnimationAssetPicker(*EditedState) : SNullWidget::NullWidget;
						})
						.ButtonContent()
						[
							SNew(STextBlock)
							.Text(AssetName)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
							.ColorAndOpacity(FStyle::Color("Text"))
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.0f, 0.0f, 4.0f, 0.0f)
						[
							SNew(SImage)
							.Image(AssetKindIcon)
							.DesiredSizeOverride(FVector2D(11.0f, 11.0f))
							.Visibility(AssetKindIcon ? EVisibility::Visible : EVisibility::Collapsed)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(AssetKind)
							.Font(FCoreStyle::GetDefaultFontStyle("Regular", 7))
							.ColorAndOpacity(FStyle::Color("TextDim"))
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					.Padding(0.0f, 4.0f, 0.0f, 0.0f)
					[
						MakeAssetActionButtons(AnimationTask.Asset)
					]
				]
				]
				+ SOverlay::Slot()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Top)
				.Padding(3.0f)
				[
					SNew(SBox)
					.AddMetaData<FTagMetaData>(FTagMetaData("UX.PickAnimation"))
					[
						MakeIconButton("UX.Add", "pencil", LOCTEXT("PickAnimationTip", "Assign a different animation pose task"), MakeOpenMenuHandler([this]()
						{
							UStateTreeState* EditedState = WeakState.Get();
							return EditedState ? MakeAnimationAssetPicker(*EditedState) : SNullWidget::NullWidget;
						}))
					]
				]
				+ SOverlay::Slot()
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Top)
				.Padding(3.0f)
				[
					SNew(SBox)
					.AddMetaData<FTagMetaData>(FTagMetaData("UX.ClearAnimation"))
					.Visibility(AnimationTask.Asset ? EVisibility::Visible : EVisibility::Collapsed)
					[
						MakeRemoveButton(LOCTEXT("ClearAnimationTip", "Clear animation task (also clears its modifiers)"), FOnClicked::CreateSPLambda(this, [this]()
						{
							if (UStateTreeState* EditedState = WeakState.Get())
							{
								Edits::ClearAnimationAsset(*EditedState);
							}
							return FReply::Handled();
						}), EVisibility::Visible)
					]
				]
			]
		];

		TSharedRef<SVerticalBox> Modifiers = SNew(SVerticalBox);
		for (int32 Index = 0; Index < AnimationTask.ModifierNames.Num(); ++Index)
		{
			Modifiers->AddSlot().AutoHeight()
			[
				SNew(SStateTreeUXNodeRow, State)
				.Kind(ENodeRowKind::Modifier)
				.ModifierIndex(Index)
				.Label(AnimationTask.ModifierNames[Index])
				[
				MakeListRow(Index + 1, MakeModifierMark(), AnimationTask.ModifierNames[Index],
					FText::Format(LOCTEXT("ModifierTip", "Applied {0} of {1} \u2014 drag to reorder"), Index + 1, AnimationTask.ModifierNames.Num()),
					FOnClicked::CreateSPLambda(this, [this, Index]()
					{
						if (UStateTreeState* EditedState = WeakState.Get())
						{
							Edits::RemoveModifier(*EditedState, Index);
						}
						return FReply::Handled();
					}),
					LOCTEXT("RemoveModifier", "Remove this modifier"))
				]
			];
		}
		if (AnimationTask.ModifierNames.IsEmpty())
		{
			Modifiers->AddSlot().AutoHeight()[MakeEmptyLine(LOCTEXT("NoModifiersState", "No modifiers \u2014 this state plays its animation unchanged."))];
		}
		Private::FBoxFold ModifierFold{ LOCTEXT("ModifierSingular", "modifier"), LOCTEXT("ModifierPlural", "modifiers"), AnimationTask.ModifierNames, FStyle::Color("Group") };
		Body->AddSlot().AutoHeight()
		[
			Private::MakeSecBox(LOCTEXT("Modifiers", "Modifiers"), Modifiers, false,
				MakeOpenMenuHandler([this]()
				{
					const TSharedPtr<FStateTreeViewModel> MenuViewModel = WeakViewModel.Pin();
					// The picker can outlive this card, which is rebuilt on every view model change
					return MenuViewModel.IsValid() ? Edits::MakeNodePickerMenu(*MenuViewModel, Edits::ENodePickerKind::Modifier, [PickedForState = WeakState](const UScriptStruct& Picked)
					{
						if (UStateTreeState* EditedState = PickedForState.Get())
						{
							Edits::AddModifier(*EditedState, Picked);
						}
					}) : SNullWidget::NullWidget;
				}),
				LOCTEXT("AddModifier", "Add a pose modifier"), "propMods", FStyle::Color("Group"), &ModifierFold)
		];

		return Private::MakeRegion(Private::MakeRegionHeader(LOCTEXT("AnimationTask", "Animation Task"), "pencil", FStyle::Color("State")), Body);
	}

	if (Kind == EStateKind::Root || Kind == EStateKind::Group)
	{
		const bool bRoot = Kind == EStateKind::Root;
		Body->AddSlot().AutoHeight()
		[
			// As in the design: the big letter centred in the slot, its note centred underneath
			Private::MakeMarkSlot(
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				.Padding(0.0f, 0.0f, 0.0f, 4.0f)
				[
					bRoot
						? Private::MakeBigLetter(LOCTEXT("RootMark", "R"), FStyle::Color("TextDim"))
						: Private::MakeBigLetter(LOCTEXT("GroupMark", "G"), FStyle::Color("Group").CopyWithNewOpacity(0.55f))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				[
					bRoot
						? Private::MakeSlotNote(LOCTEXT("RootNoteHead", "The tree itself"), LOCTEXT("RootNoteDetail", "no animation task of its own"))
						: Private::MakeSlotNote(LOCTEXT("GroupNoteHead", "Group"), LOCTEXT("GroupNoteDetail", "its states play the poses"))
				],
				bRoot
					? LOCTEXT("RootSlotTip", "The Root is the tree itself \u2014 it holds no animation task of its own.")
					: LOCTEXT("GroupSlotTip", "Groups organise child states \u2014 they hold no animation task of their own."))
		];

		const TSharedRef<SWidget> NoModifiers = MakeEmptyLine(bRoot
			? LOCTEXT("NoModifiersRoot", "No modifiers \u2014 the tree passes its states' poses through unchanged.")
			: LOCTEXT("NoModifiersGroup", "No modifiers \u2014 this group passes its child's pose through unchanged."));
		Body->AddSlot().AutoHeight()[Private::MakeSecBox(LOCTEXT("Modifiers", "Modifiers"), NoModifiers, true, FOnClicked(), FText(), "propMods", FStyle::Color("Group"))];

		// Per D-14 A: the tree's global tasks run beside every state, so the Root card lists them
		const UStateTreeEditorData* EditorData = WeakViewModel.IsValid() ? WeakViewModel.Pin()->GetStateTreeEditorData() : nullptr;
		if (bRoot && EditorData)
		{
			TSharedRef<SVerticalBox> TreeTaskRows = SNew(SVerticalBox);
			for (int32 Index = 0; Index < EditorData->GlobalTasks.Num(); ++Index)
			{
				TreeTaskRows->AddSlot().AutoHeight()
				[
					MakeListRow(Index + 1, MakeFunctionMark(), GetNodeText(*WeakViewModel.Pin(), EditorData->GlobalTasks[Index]),
						LOCTEXT("TreeTaskTip", "Runs for the whole tree, beside whichever states are active \u2014 edit it in Details"))
				];
			}
			if (EditorData->GlobalTasks.IsEmpty())
			{
				TreeTaskRows->AddSlot().AutoHeight()[MakeEmptyLine(LOCTEXT("NoTreeTasks", "No tree tasks \u2014 add one in the Root's Details."))];
			}
			Body->AddSlot().AutoHeight()[Private::MakeSecBox(LOCTEXT("TreeTasks", "Tree tasks"), TreeTaskRows, false, FOnClicked(), FText(), "task", FStyle::Color("Task"))];
		}

		return Private::MakeRegion(Private::MakeRegionHeader(GetKindLabel(Kind), "group", bRoot ? FStyle::Color("TextFaint") : FStyle::Color("Group")), Body);
	}

	if (const UStateTreeState* Owner = FindAnimationOwner(State))
	{
		Body->AddSlot().AutoHeight()
		[
			Private::MakeMarkSlot(
				Private::MakeSlotNote(LOCTEXT("LogicOnlyHead", "Logic only"), FText::Format(LOCTEXT("LogicOnlyDetail", "{0} plays the pose"), FText::FromName(Owner->Name))),
				FText::Format(LOCTEXT("LogicOnlyTip", "{0} is inside {1}, which plays the pose."), FText::FromName(State.Name), FText::FromName(Owner->Name)))
		];
	}
	else
	{
		Body->AddSlot().AutoHeight()
		[
			MakeAssignAnimationButton()
		];
		Body->AddSlot().AutoHeight()
		[
			Private::MakeSecBox(LOCTEXT("Modifiers", "Modifiers"), MakeEmptyLine(LOCTEXT("ModifiersNeedAnimation", "Assign an animation first \u2014 modifiers change the pose it plays.")),
				false, FOnClicked(), FText(), "propMods", FStyle::Color("Group"))
		];
		return Private::MakeRegion(Private::MakeRegionHeader(LOCTEXT("AnimationTask", "Animation Task"), "pencil", FStyle::Color("State")), Body);
	}

	return Private::MakeRegion(Private::MakeRegionHeader(LOCTEXT("AnimationTask", "Animation Task"), "pencil", FStyle::Color("TextFaint")), Body);
}

TSharedRef<SWidget> SStateCentricHubCard::MakeEnterConditionsRegion(UStateTreeState& State)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	const FText KindLabel = GetKindLabel(GetStateKind(State));

	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	for (int32 Index = 0; Index < State.EnterConditions.Num(); ++Index)
	{
		const FStateTreeEditorNode& Condition = State.EnterConditions[Index];

		const FText ConditionText = GetConditionRowText(*ViewModel, Condition);
		Rows->AddSlot().AutoHeight()
		[
			SNew(SStateTreeUXNodeRow, State)
			.Kind(ENodeRowKind::EnterCondition)
			.NodeID(Condition.ID)
			.Label(ConditionText)
			[
				MakeListRow(Index + 1, MakeConditionMarks(State, Condition, Index), ConditionText,
					FText::Format(LOCTEXT("ConditionOrderTip", "Evaluated {0} of {1} \u2014 drag to reorder"), Index + 1, State.EnterConditions.Num()),
					MakeDeleteNodeHandler(Condition.ID),
					LOCTEXT("RemoveCondition", "Remove this condition"),
					MakeConditionValueEditor(State, Condition))
			]
		];
	}
	if (State.EnterConditions.IsEmpty())
	{
		Rows->AddSlot().AutoHeight()
		[
			MakeEmptyLine(FText::Format(LOCTEXT("NoEnterConditions", "No enter conditions \u2014 this {0} can always be entered."), KindLabel.ToLower()))
		];
	}

	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
	Body->AddSlot().AutoHeight()
	[
		MakeConditionsDropTarget(FGuid(),
			Private::MakeSecBox(LOCTEXT("Conditions", "Conditions"), Rows, false,
				MakeOpenMenuHandler([this]()
				{
					const TSharedPtr<FStateTreeViewModel> MenuViewModel = WeakViewModel.Pin();
					UStateTreeState* EditedState = WeakState.Get();
					return MenuViewModel.IsValid() && EditedState ? MakeConditionPickerMenu(*MenuViewModel, *EditedState, FGuid()) : SNullWidget::NullWidget;
				}),
				LOCTEXT("AddEnterCondition", "Add Enter Condition")))
	];

	return Private::MakeRegion(
		Private::MakeRegionHeader(FText::Format(LOCTEXT("EnterConditionsHeader", "{0} Enter Conditions"), KindLabel), "cond", FStyle::Color("Cond")),
		Body);
}

TSharedRef<SWidget> SStateCentricHubCard::MakeLogicalTasksRegion(UStateTreeState& State)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	const TArray<FLogicalTask> Tasks = GetLogicalTasks(State);

	auto MakePhaseBox = [this, &ViewModel, &Tasks, &State](ETaskPhase Phase, const FText& EmptyText)
	{
		TArray<const FLogicalTask*> PhaseTasks;
		for (const FLogicalTask& Task : Tasks)
		{
			if (Task.Phase == Phase)
			{
				PhaseTasks.Add(&Task);
			}
		}

		TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
		Private::FBoxFold TaskFold{ LOCTEXT("TaskSingular", "task"), LOCTEXT("TaskPlural", "tasks"), {} };
		for (int32 Index = 0; Index < PhaseTasks.Num(); ++Index)
		{
			const FStateTreeEditorNode& TaskNode = *PhaseTasks[Index]->Node;
			const FText TaskText = GetTaskRowText(*ViewModel, TaskNode);
			TaskFold.Names.Add(TaskText);
			const TOptional<Edits::FSetValueInfo> SetValue = Edits::GetSetValueInfo(TaskNode);
			const bool bSetRow = SetValue.IsSet() && !SetValue->VariableName.IsNone();
			Rows->AddSlot().AutoHeight()
			[
				SNew(SStateTreeUXNodeRow, State)
				.Kind(ENodeRowKind::Task)
				.NodeID(TaskNode.ID)
				.Phase(Phase)
				.CanChangePhase(Edits::CanChangeTaskPhase(TaskNode))
				.Label(TaskText)
				[
					MakeListRow(Index + 1,
						bSetRow ? Private::MakeSetMark(SetValue->ValueType) : MakeFunctionMark(),
						bSetRow ? FText::FromName(SetValue->VariableName) : TaskText,
						FText::Format(LOCTEXT("TaskOrderTip", "Runs {0} of {1} in {2} \u2014 drag to reorder or into another phase, or right-click"), Index + 1, PhaseTasks.Num(), GetPhaseLabel(Phase)),
						MakeDeleteNodeHandler(TaskNode.ID),
						LOCTEXT("RemoveTask", "Remove this task"),
						MakeTaskValueEditor(State, TaskNode))
				]
			];
		}
		const bool bUnrealGroup = State.Type == EStateTreeStateType::Group;
		if (PhaseTasks.IsEmpty())
		{
			Rows->AddSlot().AutoHeight()[MakeEmptyLine(bUnrealGroup ? LOCTEXT("UnrealGroupNoTasks", "Unreal Groups hold no tasks \u2014 make it a State to add one.") : EmptyText)];
		}
		FOnClicked OnAdd;
		if (Phase != ETaskPhase::EveryPhase && !bUnrealGroup)
		{
			OnAdd = MakeOpenMenuHandler([this, Phase]()
			{
				const TSharedPtr<FStateTreeViewModel> MenuViewModel = WeakViewModel.Pin();
				UStateTreeState* EditedState = WeakState.Get();
				return MenuViewModel.IsValid() && EditedState ? MakeTaskPickerMenu(*MenuViewModel, *EditedState, Phase) : SNullWidget::NullWidget;
			});
		}

		// Dropping a task here moves it to this phase by changing its call frequency
		return StaticCastSharedRef<SWidget>(SNew(SDropTarget)
			.ValidColor(FStyle::Color("Drop"))
			.InvalidColor(FStyle::Color("DropRefuse"))
			.BackgroundImage(FStyle::DropOutlineBrush())
			.VerticalImage(FAppStyle::GetNoBrush())
			.HorizontalImage(FAppStyle::GetNoBrush())
			.OnAllowDrop_Lambda([this, Phase](TSharedPtr<FDragDropOperation> Operation)
			{
				if (Phase == ETaskPhase::EveryPhase || !Operation.IsValid())
				{
					return false;
				}
				if (Library::IsLibraryDrag(*Operation))
				{
					return CanDropLibraryItemAsTask(*Operation, WeakWorkspaceEditor.Pin());
				}
				if (!Operation->IsOfType<FNodeDragDropOp>())
				{
					return false;
				}
				const FNodeDragDropOp& NodeOp = static_cast<const FNodeDragDropOp&>(*Operation);
				return NodeOp.Kind == static_cast<uint8>(ENodeRowKind::Task) && NodeOp.OwnerState == WeakState;
			})
			.OnIsRecognized_Lambda([](TSharedPtr<FDragDropOperation> Operation)
			{
				return Operation.IsValid() && (Library::IsLibraryDrag(*Operation) || (Operation->IsOfType<FNodeDragDropOp>() && static_cast<const FNodeDragDropOp&>(*Operation).Kind == static_cast<uint8>(ENodeRowKind::Task)));
			})
			.OnDropped_Lambda([this, Phase](const FGeometry&, const FDragDropEvent& DragDropEvent)
			{
				UStateTreeState* EditedState = WeakState.Get();
				if (EditedState && DragDropEvent.GetOperation().IsValid() && Library::IsLibraryDrag(*DragDropEvent.GetOperation()))
				{
					DropLibraryItemOnPhase(*EditedState, Phase, *DragDropEvent.GetOperation(), WeakWorkspaceEditor.Pin());
					return FReply::Handled();
				}
				const TSharedPtr<FNodeDragDropOp> TaskOp = DragDropEvent.GetOperationAs<FNodeDragDropOp>();
				if (!TaskOp.IsValid() || EditedState == nullptr)
				{
					return FReply::Handled();
				}

				// Dropped below its own box's rows: it goes last in this phase
				const TArray<FLogicalTask> PhaseTasks = GetLogicalTasks(*EditedState).FilterByPredicate([Phase](const FLogicalTask& Task) { return Task.Phase == Phase; });
				const bool bAlreadyHere = PhaseTasks.ContainsByPredicate([&TaskOp](const FLogicalTask& Task) { return Task.Node->ID == TaskOp->NodeID; });
				if (bAlreadyHere)
				{
					if (PhaseTasks.Last().Node->ID != TaskOp->NodeID && Edits::MoveNode(*EditedState, TaskOp->NodeID, PhaseTasks.Last().Node->ID, true))
					{
						ShowReorderToast(*EditedState, TaskOp->NodeID, TaskOp->Label);
					}
				}
				else if (!Edits::SetTaskPhase(*EditedState, TaskOp->NodeID, Phase))
				{
					ShowToast(LOCTEXT("NoPhaseChoice", "This task has no phase choice \u2014 it runs on enter, on update and on exit."));
				}
				return FReply::Handled();
			})
			[
				Private::MakeSecBox(GetPhaseLabel(Phase), Rows, false, OnAdd, FText::Format(LOCTEXT("AddTaskTip", "Add a task to {0}"), GetPhaseLabel(Phase)), NAME_None, FLinearColor::White, &TaskFold)
			]);
	};

	auto HasPhase = [&Tasks](ETaskPhase Phase)
	{
		return Tasks.ContainsByPredicate([Phase](const FLogicalTask& Task) { return Task.Phase == Phase; });
	};

	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
	Body->AddSlot().AutoHeight()[MakePhaseBox(ETaskPhase::OnEnter, LOCTEXT("NothingOnEnter", "Nothing runs on enter."))];
	Body->AddSlot().AutoHeight()[MakePhaseBox(ETaskPhase::OnUpdate, LOCTEXT("NothingOnUpdate", "Nothing runs on update."))];
	if (HasPhase(ETaskPhase::OnCompleted))
	{
		Body->AddSlot().AutoHeight()[MakePhaseBox(ETaskPhase::OnCompleted, FText::GetEmpty())];
	}
	Body->AddSlot().AutoHeight()[MakePhaseBox(ETaskPhase::OnExit, LOCTEXT("NothingOnExit", "Nothing runs on exit."))];
	if (HasPhase(ETaskPhase::EveryPhase))
	{
		Body->AddSlot()
		.AutoHeight()
		[
			SNew(SBox)
			.ToolTipText(LOCTEXT("EveryPhaseTip", "Tasks with no phase choice run on enter, on update and on exit."))
			[
				MakePhaseBox(ETaskPhase::EveryPhase, FText::GetEmpty())
			]
		];
	}

	return Private::MakeRegion(Private::MakeRegionHeader(LOCTEXT("LogicalTasks", "Logical Tasks"), "task", FStyle::Color("Task")), Body);
}

TSharedRef<SWidget> SStateCentricHubCard::MakeFamilyRegion(UStateTreeState& State)
{
	const bool bHoldsChildren = GetStateKind(State) != EStateKind::State;
	const TArray<UStateTreeState*> Parents = GetAncestors(State, false);

	// A state directly under the Root has no Parents section, so no inherited strip either
	if (!bHoldsChildren && Parents.IsEmpty())
	{
		return SNullWidget::NullWidget;
	}

	TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
	if (bHoldsChildren)
	{
		for (UStateTreeState* Child : State.Children)
		{
			if (Child)
			{
				List->AddSlot().AutoHeight()[MakeKidRow(*Child, 0, false)];
			}
		}
	}
	else
	{
		for (int32 Depth = 0; Depth < Parents.Num(); ++Depth)
		{
			List->AddSlot().AutoHeight()[MakeKidRow(*Parents[Depth], Depth, true)];
		}
	}

	const FText Label = bHoldsChildren
		? FText::Format(LOCTEXT("ChildrenLabel", "Children ({0})"), State.Children.Num())
		: FText::Format(LOCTEXT("ParentsLabel", "Parents ({0})"), Parents.Num());
	const FGuid StateID = State.ID;

	// The label band, as the design's: darker fill, a line above, regular weight; Children fold like the Outliner
	TSharedRef<SOverlay> Band = SNew(SOverlay)
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
			.ColorAndOpacity(FStyle::Color("FamilyLabel"))
		];
	if (bHoldsChildren)
	{
		Band->AddSlot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "NoBorder")
			.ContentPadding(0.0f)
			.ToolTipText(LOCTEXT("FoldChildrenTip", "Show or hide the child states"))
			.OnClicked_Lambda([this, StateID]()
			{
				if (Private::GetFoldedFamilies().Remove(StateID) == 0)
				{
					Private::GetFoldedFamilies().Add(StateID);
				}
				Invalidate(EInvalidateWidgetReason::Layout);
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image_Lambda([StateID]() { return FStyle::Icon(Private::GetFoldedFamilies().Contains(StateID) ? "caretR" : "caretD"); })
				.DesiredSizeOverride(FVector2D(11.0f, 11.0f))
				.ColorAndOpacity(FStyle::Color("Chevron"))
			]
		];
	}

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBox)
			.HeightOverride(1.0f)
			[
				SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(FStyle::Color("FamilyLine"))
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBox)
			.HeightOverride(22.0f)
			[
				SNew(SBorder)
				.BorderImage(FStyle::SolidBrush())
				.BorderBackgroundColor(FStyle::Color("FamilyBand"))
				.Padding(0.0f)
				[
					Band
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakePropagationStrip(State)
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(FStyle::Color("KidList"))
			.Padding(FMargin(8.0f, 4.0f, 6.0f, 6.0f))
			.Visibility_Lambda([StateID, bHoldsChildren]() { return bHoldsChildren && Private::GetFoldedFamilies().Contains(StateID) ? EVisibility::Collapsed : EVisibility::Visible; })
			[
				List
			]
		];
}

TSharedRef<SWidget> SStateCentricHubCard::MakeKidRow(UStateTreeState& Kid, int32 Depth, bool bParentChain)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	const FGuid KidID = Kid.ID;
	const bool bHasConditions = !Kid.EnterConditions.IsEmpty();

	TSharedRef<SHorizontalBox> Line = SNew(SHorizontalBox);
	// The Parents chain hangs each parent off the one above it with the Outliner's elbow
	if (bParentChain && Depth > 0)
	{
		Line->AddSlot()
		.AutoWidth()
		.Padding((Depth - 1) * 14.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(Private::SChainElbow)
		];
	}
	Line->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		SNew(SBox)
		.WidthOverride(14.0f)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			bHasConditions
				? StaticCastSharedRef<SWidget>(SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "NoBorder")
					.ContentPadding(0.0f)
					.ToolTipText(LOCTEXT("PeekTip", "Show or hide its enter conditions"))
					.OnClicked_Lambda([this, KidID]()
					{
						if (Private::GetOpenPeeks().Remove(KidID) == 0)
						{
							Private::GetOpenPeeks().Add(KidID);
						}
						Invalidate(EInvalidateWidgetReason::Layout);
						return FReply::Handled();
					})
					[
						SNew(SImage)
						.Image_Lambda([KidID]() { return FStyle::Icon(Private::GetOpenPeeks().Contains(KidID) ? "caretD" : "caretR"); })
						.DesiredSizeOverride(FVector2D(10.0f, 10.0f))
						.ColorAndOpacity(FStyle::Color("Chevron"))
					])
				: StaticCastSharedRef<SWidget>(SNew(SSpacer))
		]
	];
	Line->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(2.0f, 1.5f)
	[
		SNew(SStateTreeUXPill, ViewModel.ToSharedRef(), &Kid)
		.Size(EPillSize::Small)
	];

	TSharedRef<SVerticalBox> Row = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			Line
		];
	if (bHasConditions)
	{
		// A read-only peek at what lets this state be entered, without moving the view to it
		TSharedRef<SVerticalBox> Items = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 2.0f)
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("PeekHeading", "{0} ENTER CONDITIONS"), GetKindLabel(GetStateKind(Kid)).ToUpper()))
				.Font(FStyle::Tracked(FCoreStyle::GetDefaultFontStyle("Bold", 7), 60))
				.ColorAndOpacity(FStyle::Color("TextFaint"))
			];
		for (const FStateTreeEditorNode& Condition : Kid.EnterConditions)
		{
			const bool bInverted = IsConditionInverted(Condition);
			Items->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 1.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					MakeIcon(bInverted ? "tickNo" : "tickOk", 12.0f, FStyle::Color(bInverted ? "TickFalse" : "TickTrue"))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(GetConditionRowText(*ViewModel, Condition))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.ColorAndOpacity(FStyle::Color("TextDim"))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				]
			];
		}
		Row->AddSlot()
		.AutoHeight()
		.Padding((bParentChain ? Depth * 14.0f : 0.0f) + 16.0f, 2.0f, 0.0f, 4.0f)
		[
			SNew(SBorder)
			.BorderImage(FStyle::SolidBrush())
			.BorderBackgroundColor(FStyle::Color("PeekBox"))
			.Padding(FMargin(8.0f, 5.0f))
			.Visibility_Lambda([KidID]() { return Private::GetOpenPeeks().Contains(KidID) ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				Items
			]
		];
	}
	return Row;
}

TSharedRef<SWidget> SStateCentricHubCard::MakePropagationStrip(UStateTreeState& State)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	const FPropagationCounts Counts = GetPropagationCounts(*ViewModel, State);
	const bool bHoldsChildren = GetStateKind(State) != EStateKind::State;
	const FLinearColor TaskColor = FStyle::Color("Task");

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBox)
			.HeightOverride(1.0f)
			[
				SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(FStyle::Color("StripLine"))
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
		SNew(SBorder)
		.BorderImage(FStyle::SolidBrush())
		.BorderBackgroundColor(FStyle::Color("Column"))
		.Padding(FMargin(8.0f, 5.0f, 8.0f, 6.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 4.0f)
			[
				SNew(STextBlock)
				.Text(bHoldsChildren ? LOCTEXT("PassedToChildren", "Logic Passed To Children") : LOCTEXT("InheritedFromParents", "Logic Inherited From Parents"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 7))
				.ColorAndOpacity(FStyle::Color("TextDim"))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					Private::MakePropagationChip("propMods", FStyle::Color("Group"), 0, Private::GetNotInUAFTip(), true)
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					Private::MakePropagationChip("propEnter", TaskColor, Counts.OnEnter, Counts.OnEnterTip)
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					Private::MakePropagationChip("propUpdate", TaskColor, Counts.OnUpdate, Counts.OnUpdateTip)
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					Private::MakePropagationChip("propExit", TaskColor, Counts.OnExit, Counts.OnExitTip)
				]
			]
		]
		];
}

FOnClicked SStateCentricHubCard::MakeOpenMenuHandler(TFunction<TSharedRef<SWidget>()> MakeMenu)
{
	return FOnClicked::CreateSPLambda(this, [this, MakeMenu = MoveTemp(MakeMenu)]()
	{
		ShowMenuAtCursor(SharedThis(this), MakeMenu());
		return FReply::Handled();
	});
}

bool SStateCentricHubCard::CanAppendCondition(const FDragDropOperation& Operation, const FGuid& TransitionID) const
{
	const UStateTreeState* State = WeakState.Get();
	if (State == nullptr || !Operation.IsOfType<FNodeDragDropOp>())
	{
		return false;
	}
	const FNodeDragDropOp& ConditionOp = static_cast<const FNodeDragDropOp&>(Operation);
	return IsConditionRowKind(ConditionOp.Kind)
		&& ConditionOp.OwnerState == WeakState
		&& FindConditionList(*State, ConditionOp.NodeID) == GetConditionList(*State, TransitionID);
}

TSharedRef<SWidget> SStateCentricHubCard::MakeConditionsDropTarget(const FGuid& TransitionID, const TSharedRef<SWidget>& Content)
{
	return SNew(SDropTarget)
		.ValidColor(FStyle::Color("Drop"))
		.InvalidColor(FStyle::Color("DropRefuse"))
		.BackgroundImage(FStyle::DropOutlineBrush())
		.VerticalImage(FAppStyle::GetNoBrush())
		.HorizontalImage(FAppStyle::GetNoBrush())
		.OnAllowDrop_Lambda([this, TransitionID](TSharedPtr<FDragDropOperation> Operation)
		{
			return Operation.IsValid() && (CanDropLibraryItemAsCondition(*Operation, WeakWorkspaceEditor.Pin()) || CanAppendCondition(*Operation, TransitionID));
		})
		.OnIsRecognized_Lambda([](TSharedPtr<FDragDropOperation> Operation)
		{
			return Operation.IsValid() && (Library::IsLibraryDrag(*Operation) || (Operation->IsOfType<FNodeDragDropOp>() && IsConditionRowKind(static_cast<const FNodeDragDropOp&>(*Operation).Kind)));
		})
		.OnDropped_Lambda([this, TransitionID](const FGeometry&, const FDragDropEvent& DragDropEvent)
		{
			UStateTreeState* EditedState = WeakState.Get();
			const TSharedPtr<FDragDropOperation> Operation = DragDropEvent.GetOperation();
			if (EditedState == nullptr || !Operation.IsValid())
			{
				return FReply::Handled();
			}
			if (CanAppendCondition(*Operation, TransitionID))
			{
				// Dropped below the rows of its own box: it is evaluated last
				const FNodeDragDropOp& ConditionOp = static_cast<const FNodeDragDropOp&>(*Operation);
				const TArray<FStateTreeEditorNode>* Conditions = GetConditionList(*EditedState, TransitionID);
				if (Conditions && !Conditions->IsEmpty() && Conditions->Last().ID != ConditionOp.NodeID && Edits::MoveNode(*EditedState, ConditionOp.NodeID, Conditions->Last().ID, true))
				{
					ShowReorderToast(*EditedState, ConditionOp.NodeID, ConditionOp.Label);
				}
				return FReply::Handled();
			}
			DropLibraryItemOnConditions(*EditedState, TransitionID, *Operation, WeakWorkspaceEditor.Pin());
			return FReply::Handled();
		})
		[
			Content
		];
}

FOnClicked SStateCentricHubCard::MakeDeleteNodeHandler(const FGuid& NodeID)
{
	return FOnClicked::CreateSPLambda(this, [this, NodeID]()
	{
		const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
		UStateTreeState* EditedState = WeakState.Get();
		if (ViewModel.IsValid() && EditedState)
		{
			Edits::DeleteNode(*ViewModel, *EditedState, NodeID);
		}
		return FReply::Handled();
	});
}

void SStateCentricHubCard::BeginRename()
{
	if (NameEditor.IsValid())
	{
		NameEditor->EnterEditingMode();
	}
}

void SStateCentricHubCard::HandleNameCommitted(const FText& NewName, ETextCommit::Type CommitType)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	UStateTreeState* EditedState = WeakState.Get();
	if (CommitType != ETextCommit::OnCleared && ViewModel.IsValid() && EditedState)
	{
		Edits::RenameState(*ViewModel, *EditedState, NewName);
	}
}
}

#undef LOCTEXT_NAMESPACE
