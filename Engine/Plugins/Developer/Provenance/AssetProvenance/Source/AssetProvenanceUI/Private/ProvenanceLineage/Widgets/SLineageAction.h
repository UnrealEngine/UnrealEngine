// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Input/Reply.h"
#include "Layout/Visibility.h"
#include "ProvenanceLineage/ViewModels/LineageIngredientItem.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;

namespace UE::AssetProvenanceUI
{
class FProvenanceLineageViewModel;
class FProvenanceNavigationViewModel;
struct FLineageActionItem;

/**
 * One action of a manifest: title, subtitle and detail on the left, its time on the right. An action naming ingredients
 * is expandable, collapsed by default, and lists them below once expanded.
 */
class SLineageAction : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SLineageAction) {}
	SLATE_END_ARGS()

	void Construct(
		const FArguments& InArgs,
		const FLineageActionItem& InAction,
		const TSharedRef<FProvenanceLineageViewModel>& InLineageViewModel,
		const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel
		);

private:

	TSharedPtr<FProvenanceLineageViewModel> LineageViewModel;

	TSharedPtr<FProvenanceNavigationViewModel> NavigationViewModel;

	TArray<FLineageIngredientItem> Ingredients;

	/** Receives one SLineageIngredient per ingredient the first time the action is expanded. */
	TSharedPtr<SVerticalBox> IngredientList;

	bool bHasBuiltIngredients = false;

	bool bIsExpanded = false;

	const FSlateBrush* GetExpanderImage() const;
	FText GetExpanderTooltip() const;
	EVisibility GetIngredientListVisibility() const;

	FReply OnExpanderClicked();
	FReply OnHeaderMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent);

	/** Shows or hides the ingredients, building their widgets the first time they are shown. */
	void ToggleExpansion();
};
}
