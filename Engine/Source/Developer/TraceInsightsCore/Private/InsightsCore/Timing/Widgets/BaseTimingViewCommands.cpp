// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InsightsCore/Timing/Widgets/BaseTimingViewCommands.h"

#include "Framework/Commands/InputChord.h"
#include "InputCoreTypes.h"

// TraceInsightsCore
#include "InsightsCore/Common/InsightsCoreStyle.h"

////////////////////////////////////////////////////////////////////////////////////////////////////

#define LOCTEXT_NAMESPACE "UE::Insights::TimingProfiler"

UE_DEFINE_TCOMMANDS(UE::Insights::FBaseTimingViewCommands)

namespace UE::Insights
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FBaseTimingViewCommands
////////////////////////////////////////////////////////////////////////////////////////////////////

FBaseTimingViewCommands::FBaseTimingViewCommands()
: TCommands<FBaseTimingViewCommands>(
	TEXT("BaseTimingViewCommands"),
	NSLOCTEXT("Contexts", "BaseTimingViewCommands", "Insights - Timing View (Common)"),
	NAME_None,
	FInsightsCoreStyle::GetStyleSetName())
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

// UI_COMMAND takes long for the compiler to optimize
UE_DISABLE_OPTIMIZATION_SHIP
void FBaseTimingViewCommands::RegisterCommands()
{
	UI_COMMAND(AutoHideEmptyTracks,
		"Auto Hide Empty Tracks",
		"Auto hide empty tracks (ex.: ones without timing events in the current viewport).\nThis option is persistent to the UnrealInsightsSettings.ini file.",
		EUserInterfaceActionType::ToggleButton,
		FInputChord(EKeys::V));

	UI_COMMAND(PanningOnScreenEdges,
		"Allow Panning on Screen Edges",
		"If enabled, the panning is allowed to continue when the mouse cursor reaches the edges of the screen.\nThis option is persistent to the UnrealInsightsSettings.ini file.",
		EUserInterfaceActionType::ToggleButton,
		FInputChord());

	UI_COMMAND(ToggleSmoothZooming,
		"Smooth Zooming",
		"If enabled, the zooming will be animated (smooth linear interpolation).\nThis option is persistent to the UnrealInsightsSettings.ini file.",
		EUserInterfaceActionType::ToggleButton,
		FInputChord());

	UI_COMMAND(ToggleCompactMode,
		"Compact Mode",
		"Toggle compact mode for supporting tracks.\n(ex.: the timing tracks will be displayed with reduced height)",
		EUserInterfaceActionType::ToggleButton,
		FInputChord(EKeys::C));

	UI_COMMAND(ShowMainGraphTrack,
		"Graph Track",
		"Shows/hides the main Graph track.",
		EUserInterfaceActionType::ToggleButton,
		FInputChord(EKeys::G));

	UI_COMMAND(QuickFind,
		"Quick Find...",
		"Quick find or filter events in the timing view.",
		EUserInterfaceActionType::Button,
		FInputChord(EModifierKey::Control, EKeys::F));

	UI_COMMAND(GoToTime,
		"Go to Time...",
		"Navigate the timing view to a specific timestamp.",
		EUserInterfaceActionType::Button,
		FInputChord(EModifierKey::Control, EKeys::T));
}
UE_ENABLE_OPTIMIZATION_SHIP

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights

#undef LOCTEXT_NAMESPACE
