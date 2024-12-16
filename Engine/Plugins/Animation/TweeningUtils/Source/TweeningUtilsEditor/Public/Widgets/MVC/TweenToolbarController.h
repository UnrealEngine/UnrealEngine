// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

class FText;
class FToolBarBuilder;
class FUICommandList;
class SWidget;
struct FLinearColor;
struct FSlateBrush;
struct FSlateIcon;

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
	
	/** Extends the toolbar. Safe to call multiple times (although typically you'll call this exactly once). */
	void AddToToolbar(FToolBarBuilder& ToolbarBuilder) const;

private:

	/** Receives the blend values */
	const TSharedRef<FFunctionBasedTweenModel> TweenModel;
	/** Used when the combo button is opened. */
	const TSharedRef<FUICommandList> CommandList;
	/** Holds the functions that can be selected and gives us information about how to display them. */
	const TSharedRef<ITweenFunctionContainer> TweenFunctions;

	/** Creates the drop-down list for selecting the tween mode. */
	TSharedRef<SWidget> MakeTweenModeMenu() const;
	FText GetLabelForComboBox() const;
	FText GetToolTipForComboBox() const;
	FSlateIcon GetIconForComboBox() const;
	
	void SetBlendFunction(TSharedPtr<ITweenFunction> InFunction) const;
	bool IsBlendFunctionSelected(TSharedPtr<ITweenFunction> InFunction) const;
	
	void ToggleOvershootMode() const;
	bool IsOvershootModeEnabled() const;
	
	const FSlateBrush* GetIconForSlider() const;
	FLinearColor GetColorForSlider() const;
};
}
