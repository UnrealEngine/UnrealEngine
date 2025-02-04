// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Attribute.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

class FText;
class FToolBarBuilder;
class FUICommandList;
class SWidget;
struct FLinearColor;
struct FSlateBrush;
struct FSlateIcon;
template<typename OptionalType> struct TOptional;

namespace UE::TweeningUtilsEditor
{
class FFunctionBasedTweenModel;
class ITweenFunction;
class ITweenFunctionContainer;
	
/**
 * Binds together a STweenView and FTweenModel in the context of adding the controls to a toolbar widget.
 * Acts as controller in a Model-View-Controller architecture.
 *
 * Makes a toolbar as follows |Combo|Slider|Overshot|
 * - Combo: Selects the blend function
 * - Slider: Adjusts the blend value and updates the FTweenModel
 * - Overshot: Toggle button for changing the overshot property on FTweenModel
 */
class TWEENINGUTILSEDITOR_API FTweenToolbarController : public FNoncopyable
{
public:
	
	/**
	 * @param InModel The model that the UI will be driving.
	 * @param InCommandList Used to bind the commands added to the toolbar.
	 * @param InTweenFunctions The functions that can be selected
	 */
	explicit FTweenToolbarController(
		const TSharedRef<FFunctionBasedTweenModel>& InModel,
		const TSharedRef<FUICommandList>& InCommandList,
		const TSharedRef<ITweenFunctionContainer>& InTweenFunctions
		);
	~FTweenToolbarController();

	struct FMakeWidgetArgs
	{
		/**
		 * Optional override for the where the slider is visually placed (does not affect functionality). Range [-1,1].
		 * Useful e.g. in conjunction with FTweenMouseSlidingController (while pressing U+LMB, give the user a visual association). 
		 */
		TAttribute<TOptional<float>> OverrideSliderPositionAttr;
	};
	/**
	 * Extends the toolbar. Safe to call multiple times (although typically you'll call this exactly once).
	 * 
	 * @param ToolbarBuilder The toolbar to add the widgets to
	 * @param InArgs Optional additional args to control how the widget should be constructed.
	 */
	void AddToToolbar(FToolBarBuilder& ToolbarBuilder, FMakeWidgetArgs InArgs = {}) const;

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnTweenFunctionChanged, const TSharedRef<ITweenFunction>&);
	/** Invoked when the tween function is changed by this controller. */
	FOnTweenFunctionChanged& OnTweenFunctionChanged() { return OnTweenFunctionChangedDelegate; }

private:

	/** Receives the blend values */
	const TSharedRef<FFunctionBasedTweenModel> TweenModel;
	/** Used when the combo button is opened. */
	const TSharedRef<FUICommandList> CommandList;
	/** Holds the functions that can be selected and gives us information about how to display them. */
	const TSharedRef<ITweenFunctionContainer> TweenFunctions;

	/** Used to override the color of the overshoot button to match the color of the function. */
	const TPimplPtr<class FOvershootButtonStyleHack> OverrideStyle;

	/** Invoked when the tween function is changed by this controller. */
	FOnTweenFunctionChanged OnTweenFunctionChangedDelegate;

	/** Creates the drop-down list for selecting the tween mode. */
	TSharedRef<SWidget> MakeTweenModeMenu() const;
	FText GetLabelForComboBox() const;
	FText GetToolTipForComboBox() const;
	FSlateIcon GetIconForComboBox() const;
	
	void SetBlendFunction(TSharedPtr<ITweenFunction> InFunction) const;
	bool IsBlendFunctionSelected(TSharedPtr<ITweenFunction> InFunction) const;
	
	void ToggleOvershootMode() const;
	bool IsOvershootModeEnabled() const;
	FSlateIcon GetOvershootModeIcon() const;
	
	const FSlateBrush* GetIconForSlider() const;
	FLinearColor GetColorForSlider() const;
};
}
