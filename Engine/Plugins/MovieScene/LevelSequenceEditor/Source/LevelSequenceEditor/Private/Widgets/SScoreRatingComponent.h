// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/AppStyle.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

/** Delegate that is executed when a Score Rating Component hover event happens */
DECLARE_DELEGATE(FOnScoreRatingComponentHoverEvent);

/** Delegate that is executed when a binary check state change occurs, either to/from true/false */
DECLARE_DELEGATE_OneParam(FOnBinaryCheckStateChanged, bool);

/** 
 * Specialized widget for a score value to expose mouse hover events occur and to contain the style.
 * Ideally this would be contained entirely in SScoreRating however the need to get the hover events
 * mean we require an extra wrapper class.
 */
class SScoreRatingComponent : public SCompoundWidget
{
	SLATE_DECLARE_WIDGET(SScoreRatingComponent, SCompoundWidget)

public:
	SLATE_BEGIN_ARGS(SScoreRatingComponent)
		: _OnHoverStarted()
		, _OnHoverFinished()
		, _OnCheckStateChanged()
		, _Icon(FAppStyle::GetBrush("Icons.Star"))
		, _IsChecked(false)
		{
		}

		/** Called when a hover event starts */
		SLATE_EVENT( FOnScoreRatingComponentHoverEvent, OnHoverStarted )

		/** Called when a hover event finishes */
		SLATE_EVENT( FOnScoreRatingComponentHoverEvent, OnHoverFinished )
		
		/** Called when a a state change occurs on the Rating Star through user input */
		SLATE_EVENT( FOnBinaryCheckStateChanged, OnCheckStateChanged )

		/** The Slate brush to use for this component */
		SLATE_ATTRIBUTE( const FSlateBrush*, Icon )

		/** Whether the Score Rating Component is currently in its checked state. */
		SLATE_ATTRIBUTE( bool, IsChecked )

	SLATE_END_ARGS()

	SScoreRatingComponent();

	void Construct(const FArguments& InArgs);

	// SWidget Interface
	void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	void OnMouseLeave(const FPointerEvent& MouseEvent) override;

private:
	/** Delegate fired when a hover event starts */
	FOnScoreRatingComponentHoverEvent OnHoverStarted;

	/** Delegate fired when a hover event finishes */
	FOnScoreRatingComponentHoverEvent OnHoverFinished;

	/** Delegate fired when a state change event occurs */
	FOnBinaryCheckStateChanged OnCheckStateChanged;

	/** The slate brush to use to draw the icon. */
	TSlateAttribute<const FSlateBrush*> IconAttribute;

	/** Are we checked */
	TSlateAttribute<bool> IsCheckedAttribute;
};
