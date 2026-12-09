// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "UObject/StrongObjectPtr.h"

// SlateCore
#include "Styling/SlateBrush.h"

// Slate
#include "Widgets/SCompoundWidget.h"

class SComboButton;
class SWidget;
class UTexture2D;

/** Fired when the user picks a thumbnail; carries the selected option index. */
DECLARE_DELEGATE_OneParam(FOnTextureSelectionChanged, int32 /*InSelectedIndex*/);

/**
 * Combo box that presents a set of texture thumbnails as selectable options. The button shows the currently
 * selected option's thumbnail; expanding it reveals all options in a grid, and clicking one fires
 * OnSelectionChanged with that option's index.
 *
 * Purely presentational: it knows nothing about what the index means — the owner maps the index to and from
 * whatever it drives (e.g. an enum property selecting a material texture set).
 */
class STextureSelectionComboBox : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STextureSelectionComboBox)
		: _NumColumns(3)
	{}
		/** The currently selected option index; drives which thumbnail the collapsed button shows. */
		SLATE_ATTRIBUTE(int32, SelectedIndex)

		/** Number of columns in the expanded option grid (clamped to at least 1). */
		SLATE_ARGUMENT(int32, NumColumns)

		/** Called when the user picks an option, with that option's index. */
		SLATE_EVENT(FOnTextureSelectionChanged, OnSelectionChanged)
	SLATE_END_ARGS()

	/**
	 * InThumbnails and InOptionLabels are index-aligned with the selectable options (entry i is option i;
	 * thumbnails may be null). The labels are shown as tooltips on the option grid and the collapsed button.
	 *
	 * Thumbnails are taken as strong pointers so the caller's references stay valid up to this call and are
	 * simply copied here, rather than being unwrapped to raw pointers and re-wrapped across the boundary.
	 */
	void Construct(const FArguments& InArgs, TConstArrayView<TStrongObjectPtr<UTexture2D>> InThumbnails, TConstArrayView<FText> InOptionLabels);

private:
	/** Builds the expanded grid of thumbnail options shown when the combo button is open. */
	TSharedRef<SWidget> BuildMenuContent();

	/** Returns the brush for option InIndex, or a no-op brush when the index is out of range. */
	const FSlateBrush* GetBrushForIndex(int32 InIndex) const;

	/** Returns the brush for the currently selected option (for the collapsed button). */
	const FSlateBrush* GetSelectedBrush() const;

	/** Returns the tooltip label for option InIndex, or empty when the index is out of range. */
	FText GetLabelForIndex(int32 InIndex) const;

	TAttribute<int32> SelectedIndex;
	FOnTextureSelectionChanged OnSelectionChanged;

	/** Number of columns in the expanded option grid. */
	int32 NumColumns = 3;

	/** Keeps the option textures alive for as long as the widget references their brushes. */
	TArray<TStrongObjectPtr<UTexture2D>> Thumbnails;

	/** One brush per option (index-aligned), each referencing the matching thumbnail texture. */
	TArray<FSlateBrush> ThumbnailBrushes;

	/** Tooltip label per option (index-aligned). */
	TArray<FText> OptionLabels;

	TSharedPtr<SComboButton> ComboButton;
};
