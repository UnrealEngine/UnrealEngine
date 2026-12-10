// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ObjectProfilerCommands.h"

#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/InsightsStyle.h"
#include "Insights/ObjectProfiler/ObjectProfilerManager.h"

////////////////////////////////////////////////////////////////////////////////////////////////////

#define LOCTEXT_NAMESPACE "UE::Insights::ObjectProfiler"

namespace UE::Insights::ObjectProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FObjectProfilerCommands
////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectProfilerCommands::FObjectProfilerCommands()
: TCommands<FObjectProfilerCommands>(
	TEXT("ObjectProfilerCommands"),
	NSLOCTEXT("Contexts", "ObjectProfilerCommands", "Insights - Object Insights"),
	NAME_None,
	FInsightsStyle::GetStyleSetName())
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectProfilerCommands::~FObjectProfilerCommands()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

// UI_COMMAND takes long for the compiler to optimize
UE_DISABLE_OPTIMIZATION_SHIP
void FObjectProfilerCommands::RegisterCommands()
{
	UI_COMMAND(ToggleObjectTableTreeViewVisibility,
		"Objects",
		"Toggles the visibility of the main Objects table/tree view.",
		EUserInterfaceActionType::ToggleButton,
		FInputChord());

	UI_COMMAND(ToggleObjectDetailsViewVisibility,
		"Object Details",
		"Toggles the visibility of the Object Details view.",
		EUserInterfaceActionType::ToggleButton,
		FInputChord());

	UI_COMMAND(ToggleSnapshotMetricsViewVisibility,
		"Snapshot Metrics",
		"Toggles the visibility of the Snapshot Metrics view.",
		EUserInterfaceActionType::ToggleButton,
		FInputChord());
}
UE_ENABLE_OPTIMIZATION_SHIP

////////////////////////////////////////////////////////////////////////////////////////////////////
// Toggle Commands
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_TOGGLE_COMMAND_WITH_CAN_EXECUTE(FObjectProfilerActionManager, This, ToggleObjectTableTreeViewVisibility, IsObjectTableTreeViewVisible, ShowHideObjectTableTreeView, This->GetProfilerWindow().IsValid())
INSIGHTS_IMPLEMENT_TOGGLE_COMMAND_WITH_CAN_EXECUTE(FObjectProfilerActionManager, This, ToggleObjectDetailsViewVisibility, IsObjectDetailsViewVisible, ShowHideObjectDetailsView, This->GetProfilerWindow().IsValid())
INSIGHTS_IMPLEMENT_TOGGLE_COMMAND_WITH_CAN_EXECUTE(FObjectProfilerActionManager, This, ToggleSnapshotMetricsViewVisibility, IsSnapshotMetricsViewVisible, ShowHideSnapshotMetricsView, This->GetProfilerWindow().IsValid())

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
