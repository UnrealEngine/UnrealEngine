// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Framework/SlateDelegates.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Settings/AudioToolkitContextMenuLayoutSettings.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Input/SSpinBox.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

class FMenuBuilder;
class SWidget;

/**
 * Context-menu rows styled like the menu's own entries: a gutter holding the check box, then a label column and a control
 * column with the widths the widget's layout settings give, so the controls of every row line up. The control column
 * stretches to the menu's width, so a control wider than its column widens every row's. Each row ends with a reset
 * button, shown while the value differs from its reset value; rows without a reset value keep the space so the columns
 * still line up. Check-box rows highlight on hover and toggle when clicked anywhere. The menu's search finds a row by
 * the label it had when the menu was built.
 *
 * Rows pad and style themselves from FCoreStyle's "Menu" styles, so they line up with the menu's own entries only in a
 * menu built with FCoreStyle and the "Menu" style name.
 *
 * Values and reset values are attributes. A value passed unbound is kept by the row, which updates it on each change, so
 * the row still shows its own changes. Bind reset values with MakeResetValue so settings pushed while the menu is open
 * move them too.
 */
namespace UE::Audio::WidgetToolkit::MenuEntryHelpers
{
	// Construction parameters for a labelled spin-box row.
	struct FAudioToolkitSpinBoxMenuEntryParams
	{
		TAttribute<FText> Label;
		FText ToolTip;
		TAttribute<float> MinValue = 0.0f;
		TAttribute<float> MaxValue = 1.0f;
		TAttribute<float> Delta = 0.01f;

		// Most decimal places shown. Read once, when the row is built: the spin box does not follow a bound value.
		int32 FractionalDigits = 2;

		// Fewest decimal places shown, so trailing zeros past it are dropped. Unset always shows FractionalDigits. Read once,
		// when the row is built.
		TOptional<int32> MinFractionalDigits;

		TAttribute<float> Value = 0.0f;
		SSpinBox<float>::FOnValueChanged OnValueChanged;
		TAttribute<TOptional<float>> ResetValue;
	};

	// Construction parameters for a check-box row.
	struct FAudioToolkitCheckBoxMenuEntryParams
	{
		FText Label;
		FText ToolTip;
		TAttribute<bool> IsChecked = false;
		TDelegate<void(bool)> OnCheckedChanged;
		TAttribute<TOptional<bool>> ResetValue;
	};

	// Construction parameters for a row of segmented buttons, one per option, one of which is selected.
	struct FAudioToolkitChoiceMenuEntryParams
	{
		FText Label;
		FText ToolTip;
		TArray<FText> Options;
		TAttribute<int32> SelectedIndex = 0;
		TDelegate<void(int32)> OnSelected;
		TAttribute<TOptional<int32>> ResetIndex;
	};

	// Adds a color swatch row that opens the color picker when clicked.
	UE_API void AddColorMenuEntry(
		const FText& InLabel,
		const TAttribute<FLinearColor>& InColor,
		const FOnLinearColorValueChanged& InOnColorCommitted,
		const TSharedRef<SWidget>& InParentWidget,
		FMenuBuilder& OutMenuBuilder,
		const FAudioToolkitContextMenuLayoutSettings& InLayout = {},
		const TAttribute<TOptional<FLinearColor>>& InResetColor = {});

	// Adds a labelled spin-box row.
	UE_API void AddSpinBoxMenuEntry(const FAudioToolkitSpinBoxMenuEntryParams& InParams, FMenuBuilder& OutMenuBuilder, const FAudioToolkitContextMenuLayoutSettings& InLayout = {});

	// Adds a check-box row.
	UE_API void AddCheckBoxMenuEntry(const FAudioToolkitCheckBoxMenuEntryParams& InParams, FMenuBuilder& OutMenuBuilder, const FAudioToolkitContextMenuLayoutSettings& InLayout = {});

	// Adds a labelled row of segmented buttons, one per option.
	UE_API void AddChoiceMenuEntry(const FAudioToolkitChoiceMenuEntryParams& InParams, FMenuBuilder& OutMenuBuilder, const FAudioToolkitContextMenuLayoutSettings& InLayout = {});

	// A reset value read each time the menu draws, from InGetter. InGetter only runs while InOwner is alive.
	template <typename ValueType, typename OwnerType, typename GetterType>
	TAttribute<TOptional<ValueType>> MakeResetValue(OwnerType* InOwner, GetterType InGetter)
	{
		return TAttribute<TOptional<ValueType>>::CreateSPLambda(InOwner, [InGetter]()
		{
			return TOptional<ValueType>(InGetter());
		});
	}
}

#undef UE_API
