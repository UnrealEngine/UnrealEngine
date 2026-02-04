// Copyright Epic Games, Inc. All Rights Reserved.
#include "SignalFlowEditorCommands.h"

#include "AudioInsightsStyle.h"
#include "Framework/Commands/InputChord.h"
#include "Framework/Commands/UICommandInfo.h"

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	FSignalFlowEditorCommands::FSignalFlowEditorCommands()
		: TCommands<FSignalFlowEditorCommands>("SignalFlowEditorCommands", LOCTEXT("SignalFlowEditorCommands_ContextDescText", "Signal Flow Editor Commands"), NAME_None, UE::Audio::Insights::FSlateStyle::GetStyleName())
	{
	}

	void FSignalFlowEditorCommands::RegisterCommands()
	{
		UI_COMMAND(ToggleHorizontalView, "Horizontal Flow", "Toggles between horizontally/vertically orienting the Signal Flow graph.", EUserInterfaceActionType::ToggleButton, FInputChord(EKeys::H, EModifierKey::Control));
		UI_COMMAND(ShowNodeDetails, "Show Node Details", "Toggles visibility of node details.", EUserInterfaceActionType::ToggleButton, FInputChord(EKeys::D, EModifierKey::Control));
		UI_COMMAND(ToggleAnimateWires, "Animate Wires", "Toggles whether connection wire animations driven by amplitude envelope values are enabled in the Signal Flow graph.", EUserInterfaceActionType::ToggleButton, FInputChord());
	}

} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
