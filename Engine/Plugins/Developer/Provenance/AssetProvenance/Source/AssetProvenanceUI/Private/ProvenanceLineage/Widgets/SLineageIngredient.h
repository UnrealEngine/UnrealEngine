// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::AssetProvenanceUI
{
class FProvenanceLineageViewModel;
class FProvenanceNavigationViewModel;
struct FLineageIngredientItem;

/**
 * One ingredient of an action: its thumbnail, title, relationship and description, and a button opening its provenance.
 * Right-clicking the description offers to copy it.
 */
class SLineageIngredient : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SLineageIngredient) {}
	SLATE_END_ARGS()

	void Construct(
		const FArguments& InArgs,
		const FLineageIngredientItem& InIngredient,
		const TSharedRef<FProvenanceLineageViewModel>& InLineageViewModel,
		const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel
		);

private:

	TSharedPtr<FProvenanceNavigationViewModel> NavigationViewModel;

	/** The manifest the ingredient carries, or INDEX_NONE. */
	int32 ManifestIndex = INDEX_NONE;

	FText Title;

	/** What the copy menu of the description copies. Empty disables the menu. */
	FString DescriptionFullText;

	bool CanViewProvenance() const;
	FText GetViewProvenanceTooltip() const;
	FReply OnViewProvenanceClicked();
	FReply OnDescriptionMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent);
};
}
