// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/Widgets/SLineageAction.h"

#include "Internationalization/Internationalization.h"
#include "ProvenanceLineage/ViewModels/LineageActionItem.h"
#include "ProvenanceLineage/ViewModels/Navigation/ProvenanceNavigationViewModel.h"
#include "ProvenanceLineage/ViewModels/ProvenanceLineageViewModel.h"
#include "ProvenanceLineage/Widgets/SLineageIngredient.h"
#include "ProvenanceLineage/Widgets/Utils/ProvenanceCopyMenu.h"
#include "ProvenanceLineage/Widgets/Utils/SRelativeTime.h"
#include "ProvenanceStyle.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleDefaults.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ProvenanceLineage"

namespace UE::AssetProvenanceUI::SLineageActionDetail
{
/** Fixed width, so the summaries of all actions start at the same position. */
static TSharedRef<SWidget> MakeNumberBadge(const FProvenanceStyle& InStyle, const FLineageActionItem& InAction)
{
	return SNew(SBox)
		.WidthOverride(InStyle.GetFloat("ProvenanceLineage.Action.NumberWidth"))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Top)
		[
			SNew(SBorder)
			.BorderImage(InStyle.GetBrush("ProvenanceLineage.Action.NumberBadge"))
			.Padding(InStyle.GetMargin("ProvenanceLineage.Action.NumberBadgePadding"))
			.ToolTipText(InAction.NumberTooltip)
			[
				SNew(STextBlock)
				.Text(FText::AsNumber(InAction.Number))
				.Font(InStyle.GetFontStyle("ProvenanceLineage.Action.NumberFont"))
			]
		];
}

/** Fixed width, so the details of all actions start at the same position. */
static TSharedRef<SWidget> MakeSummary(const FProvenanceStyle& InStyle, const FLineageActionItem& InAction)
{
	const FText IngredientCount = FText::Format(
		LOCTEXT("IngredientCount", "{0} {0}|plural(one=ingredient,other=ingredients)"), InAction.Ingredients.Num()
		);

	return SNew(SBox)
		.WidthOverride(InStyle.GetFloat("ProvenanceLineage.Action.SummaryWidth"))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(InAction.ActionName)
				.ToolTipText(InAction.ActionTooltip)
				.Font(InStyle.GetFontStyle("ProvenanceLineage.Action.TitleFont"))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(InAction.SourceType)
				.ToolTipText(InAction.SourceTypeTooltip)
				.ColorAndOpacity(InStyle.GetSlateColor("SubduedText.Color"))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Visibility(InAction.SourceType.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(InAction.ModelName)
				.ToolTipText(InAction.ModelTooltip)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Visibility(InAction.ModelName.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(IngredientCount)
				.ColorAndOpacity(InStyle.GetSlateColor("SubduedText.Color"))
				.Visibility(InAction.Ingredients.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			]
		];
}

/** Fixed width, so the details of all actions end at the same position. */
static TSharedRef<SWidget> MakeTime(const FProvenanceStyle& InStyle, const FLineageActionItem& InAction)
{
	return SNew(SBox)
		.WidthOverride(InStyle.GetFloat("ProvenanceLineage.TimeWidth"))
		.HAlign(HAlign_Left)
		[
			SNew(SRelativeTime)
			.TimeUtc(InAction.TimeUtc)
		];
}

/** Empty when the action has no prompt or description text to label. */
static FText MakeDetailKindText(const FLineageActionItem& InAction)
{
	if (InAction.DetailFullText.IsEmpty())
	{
		return FText::GetEmpty();
	}

	switch (InAction.DetailKind)
	{
	case ELineageDetailKind::Prompt:
		return LOCTEXT("PromptKind", "Prompt");
	case ELineageDetailKind::Description:
		return LOCTEXT("DescriptionKind", "Description");
	default:
		return FText::GetEmpty();
	}
}

/** The detail, labeled below with what it is. */
static TSharedRef<SWidget> MakeDetail(const FProvenanceStyle& InStyle, const FLineageActionItem& InAction, FPointerEventHandler InOnMouseButtonUp)
{
	const FText DetailKindText = MakeDetailKindText(InAction);

	return SNew(SBorder)
		.BorderImage(FStyleDefaults::GetNoBrush())
		.Padding(0.0f)
		.OnMouseButtonUp(MoveTemp(InOnMouseButtonUp))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(InAction.Detail)
				.ToolTipText(InAction.DetailTooltip)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(DetailKindText)
				.Font(InStyle.GetFontStyle("ProvenanceLineage.Action.DetailKindFont"))
				.ColorAndOpacity(InStyle.GetSlateColor("SubduedText.Color"))
				.Visibility(DetailKindText.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			]
		];
}

/** The number badge, summary, detail and time in one row. */
static TSharedRef<SWidget> MakeRow(const FProvenanceStyle& InStyle, const FLineageActionItem& InAction, FPointerEventHandler InOnDetailMouseButtonUp)
{
	const FMargin ColumnPadding = InStyle.GetMargin("ProvenanceLineage.Action.ColumnPadding");

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(ColumnPadding)
		[
			MakeNumberBadge(InStyle, InAction)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(ColumnPadding)
		[
			MakeSummary(InStyle, InAction)
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		[
			MakeDetail(InStyle, InAction, MoveTemp(InOnDetailMouseButtonUp))
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Top)
		.Padding(InStyle.GetMargin("ProvenanceLineage.Action.TimePadding"))
		[
			MakeTime(InStyle, InAction)
		];
}
}

namespace UE::AssetProvenanceUI
{
void SLineageAction::Construct(
	const FArguments& InArgs,
	const FLineageActionItem& InAction,
	const TSharedRef<FProvenanceLineageViewModel>& InLineageViewModel,
	const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel
	)
{
	using namespace SLineageActionDetail;

	LineageViewModel = InLineageViewModel;
	NavigationViewModel = InNavigationViewModel;
	Ingredients = InAction.Ingredients;
	DetailKind = InAction.DetailKind;
	DetailFullText = InAction.DetailFullText;

	const FProvenanceStyle& Style = FProvenanceStyle::Get();
	const float ExpanderWidth = Style.GetFloat("ProvenanceLineage.Action.ExpanderWidth");

	// Takes the expander's place when there is nothing to expand, so the badges of all actions line up.
	const TSharedRef<SWidget> Expander = Ingredients.IsEmpty()
		? StaticCastSharedRef<SWidget>(SNew(SBox).WidthOverride(ExpanderWidth))
		: StaticCastSharedRef<SWidget>(
			SNew(SBox)
			.WidthOverride(ExpanderWidth)
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Top)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "NoBorder")
				.ContentPadding(FMargin(0.0f))
				.ToolTipText(this, &SLineageAction::GetExpanderTooltip)
				.OnClicked(this, &SLineageAction::OnExpanderClicked)
				[
					SNew(SImage)
					.Image(this, &SLineageAction::GetExpanderImage)
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]);

	// Indents the ingredients to where the summary starts.
	const float IngredientIndent = ExpanderWidth
		+ Style.GetFloat("ProvenanceLineage.Action.NumberWidth")
		+ Style.GetMargin("ProvenanceLineage.Action.ColumnPadding").Right;
	const FMargin IngredientListPadding = Style.GetMargin("ProvenanceLineage.Action.IngredientListPadding");

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(Style.GetBrush("ProvenanceLineage.Action.Border"))
		.Padding(Style.GetMargin("ProvenanceLineage.Action.BorderPadding"))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBorder)
				.BorderImage(FStyleDefaults::GetNoBrush())
				.Padding(0.0f)
				.OnMouseButtonDown(this, &SLineageAction::OnHeaderMouseButtonDown)
				// The second press of a quick double click arrives as a double click.
				.OnMouseDoubleClick(this, &SLineageAction::OnHeaderMouseButtonDown)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						Expander
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						MakeRow(Style, InAction, FPointerEventHandler::CreateSP(this, &SLineageAction::OnDetailMouseButtonUp))
					]
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(FMargin(IngredientIndent, IngredientListPadding.Top, IngredientListPadding.Right, IngredientListPadding.Bottom))
			[
				SAssignNew(IngredientList, SVerticalBox)
				.Visibility(this, &SLineageAction::GetIngredientListVisibility)
			]
		]
	];
}

const FSlateBrush* SLineageAction::GetExpanderImage() const
{
	const FExpandableAreaStyle& ExpanderStyle = FCoreStyle::Get().GetWidgetStyle<FExpandableAreaStyle>("ExpandableArea");
	return bIsExpanded ? &ExpanderStyle.ExpandedImage : &ExpanderStyle.CollapsedImage;
}

FText SLineageAction::GetExpanderTooltip() const
{
	return bIsExpanded
		? LOCTEXT("HideIngredientsTooltip", "Hide the ingredients of this action.")
		: FText::Format(
			LOCTEXT("ShowIngredientsTooltip", "Show the {0} {0}|plural(one=ingredient,other=ingredients) of this action."), Ingredients.Num()
			);
}

EVisibility SLineageAction::GetIngredientListVisibility() const
{
	return bIsExpanded ? EVisibility::Visible : EVisibility::Collapsed;
}

FReply SLineageAction::OnExpanderClicked()
{
	ToggleExpansion();
	return FReply::Handled();
}

FReply SLineageAction::OnHeaderMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (Ingredients.IsEmpty() || InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	ToggleExpansion();
	return FReply::Handled();
}

FReply SLineageAction::OnDetailMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (DetailFullText.IsEmpty() || InMouseEvent.GetEffectingButton() != EKeys::RightMouseButton)
	{
		return FReply::Unhandled();
	}

	const bool bIsPrompt = DetailKind == ELineageDetailKind::Prompt;
	const FCopyMenuEntry Entry{
		bIsPrompt ? LOCTEXT("CopyPrompt", "Copy Prompt") : LOCTEXT("CopyDescription", "Copy Description"),
		bIsPrompt
			? LOCTEXT("CopyPromptTooltip", "Copy the full prompt of this action to the clipboard.")
			: LOCTEXT("CopyDescriptionTooltip", "Copy the full description of this action to the clipboard."),
		DetailFullText
	};
	OpenCopyMenu(AsShared(), InMouseEvent, MakeConstArrayView(&Entry, 1));
	return FReply::Handled();
}

void SLineageAction::ToggleExpansion()
{
	bIsExpanded = !bIsExpanded;
	if (!bIsExpanded || bHasBuiltIngredients || !IngredientList)
	{
		return;
	}

	bHasBuiltIngredients = true;

	const FProvenanceStyle& Style = FProvenanceStyle::Get();
	for (const FLineageIngredientItem& Ingredient : Ingredients)
	{
		IngredientList->AddSlot()
		.AutoHeight()
		.Padding(Style.GetMargin("ProvenanceLineage.Action.IngredientPadding"))
		[
			SNew(SLineageIngredient, Ingredient, LineageViewModel.ToSharedRef(), NavigationViewModel.ToSharedRef())
		];
	}
}
}

#undef LOCTEXT_NAMESPACE
