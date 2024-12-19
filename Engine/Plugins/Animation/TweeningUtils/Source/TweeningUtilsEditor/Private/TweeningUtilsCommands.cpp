// Copyright Epic Games, Inc. All Rights Reserved.

#include "TweeningUtilsCommands.h"

#include "TweeningUtilsStyle.h"
#include "Internationalization/Internationalization.h"
#include "Math/Abstraction/KeyBlendingAbstraction.h"

#define LOCTEXT_NAMESPACE "FTweeningUtilsCommands"

namespace UE::TweeningUtilsEditor
{
FTweeningUtilsCommands::FTweeningUtilsCommands()
	: TCommands<FTweeningUtilsCommands>
	(
		TEXT("TweeningUtils"),
		NSLOCTEXT("Contexts", "TweeningUtils", "Tweening"),
		NAME_None,
		FTweeningUtilsStyle::Get().GetStyleSetName()
	)
{}

void FTweeningUtilsCommands::RegisterCommands()
{
	static_assert(static_cast<int32>(EBlendFunction::Num) == 6, "Add a command here");
	UI_COMMAND(SetControlsToTween, "Set Tween ", "Sets the tween mode to Tween", EUserInterfaceActionType::RadioButton, FInputChord() );
	UI_COMMAND(SetTweenPushPull, "Set Push / Pull", "Sets the tween mode to Push / Pull", EUserInterfaceActionType::RadioButton, FInputChord() );
	UI_COMMAND(SetTweenBlendNeighbor, "Set Blend Neighbor", "Sets the tween mode to Blend Neighbour", EUserInterfaceActionType::RadioButton, FInputChord() );
	UI_COMMAND(SetTweenBlendRelative, "Set Blend Relative", "Sets the tween mode to Blend Relative", EUserInterfaceActionType::RadioButton, FInputChord() );
	UI_COMMAND(SetTweenBlendEase, "Set Blend Ease", "Sets the tween mode to Blend Ease", EUserInterfaceActionType::RadioButton, FInputChord() );
	UI_COMMAND(SetTweenSmoothRough, "Set Smooth / Rough", "Sets the tween mode to Smooth / Rough", EUserInterfaceActionType::RadioButton, FInputChord() );
	UI_COMMAND(ToggleOvershootMode, "Overshoot mode", "Overshoot extends the available range over 100%", EUserInterfaceActionType::ToggleButton, FInputChord(EKeys::U, EModifierKey::Control) );
	
	UI_COMMAND(DragAnimSliderTool, "Drag Anim Slider Tool", "Drag the anim slider", EUserInterfaceActionType::Button, FInputChord(EKeys::U));
	UI_COMMAND(ChangeAnimSliderTool, "Change Anim Slider Tool", "Go to the next blend function", EUserInterfaceActionType::Button, FInputChord(EKeys::U, EModifierKey::Shift));
}
}

#undef LOCTEXT_NAMESPACE
