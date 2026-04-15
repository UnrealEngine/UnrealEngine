// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosVDMetricsHeatmapCommands.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "ChaosVDMetricsHeatmap"

FChaosVDMetricsHeatmapCommands::FChaosVDMetricsHeatmapCommands()
	: Super(TEXT("ChaosVDMetricsHeatmapCommands"), NSLOCTEXT("Contexts", "ChaosVDMetricsHeatmapCommands", "Grid"), NAME_None, FAppStyle::Get().GetStyleSetName())
{
}

void FChaosVDMetricsHeatmapCommands::RegisterCommands()
{
	UI_COMMAND(FocusBounds, "Focus Bounds", "Focus Bounds", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(TrackEditorView, "Track Editor View", "Toggle Track Editor View", EUserInterfaceActionType::Button, FInputChord());
}

#undef LOCTEXT_NAMESPACE