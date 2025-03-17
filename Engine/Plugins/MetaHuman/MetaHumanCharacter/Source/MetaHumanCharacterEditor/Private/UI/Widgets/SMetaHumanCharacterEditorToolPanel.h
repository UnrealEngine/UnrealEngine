// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

struct FSlateBrush;
class SButton;

/** Button which allows to show an expanded/collapsed state. */
class SMetaHumanCharacterEditorArrowButton : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorArrowButton)
		{}

	SLATE_END_ARGS()

	/** Constructs the widget. */
	void Construct(const FArguments& InArgs);

	/** Gets whether this button is in expand state */
	bool IsExpanded() const { return bIsExpanded; }

private:
	/** Called when this button is clicked.*/
	FReply OnArrowButtonClicked();

	/** Gets the brush for this Button, according to the current state. */
	const FSlateBrush* GetArrowButtonImage() const;

	/** Reference to the Button widget. */
	TSharedPtr<SButton> Button;

	/** True if this button is in expand state */
	bool bIsExpanded = true;
};

/** Widget used to display tools and their properties widgets in the MetaHumanCharacter editor. */
class SMetaHumanCharacterEditorToolPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorToolPanel)
		: _Content()
		{}

		/** The panel's top level text label. */
		SLATE_ATTRIBUTE(FText, Label)

		/** The panel's main slot, used for displaying content. */
		SLATE_DEFAULT_SLOT(FArguments, Content)

	SLATE_END_ARGS()

	/** Constructs the widget. */
	void Construct(const FArguments& InArgs);

private:
	/** Gets the visibility of the content slot, according to the arrow button state. */
	EVisibility GetContentSlotVisibility() const;

	/** Reference to the Arrow Button of the panel. */
	TSharedPtr<SMetaHumanCharacterEditorArrowButton> ArrowButton;
};
