// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Framework/Commands/Commands.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Templates/SharedPointer.h"

#define UE_API TRACEINSIGHTSCORE_API

namespace UE::Insights { class FBaseTimingViewCommands; }

UE_DECLARE_TCOMMANDS(UE::Insights::FBaseTimingViewCommands, UE_API)

namespace UE::Insights
{

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * The commands of a timing view that need no trace provider: the view options, the main graph track toggle,
 * Quick Find and Go To Time. A timing view registers them and maps them into its command list.
 * The binding context is named "BaseTimingViewCommands". A command class whose context names it as its parent must be
 * registered after Register() has been called; the input binding manager checks that a parent context exists.
 */
class FBaseTimingViewCommands : public TCommands<FBaseTimingViewCommands>
{
public:
	UE_API FBaseTimingViewCommands();
	virtual ~FBaseTimingViewCommands() = default;
	UE_API virtual void RegisterCommands() override;

public:
	/** Toggles visibility of empty tracks. */
	TSharedPtr<FUICommandInfo> AutoHideEmptyTracks;

	/** Toggles "panning on screen edges". */
	TSharedPtr<FUICommandInfo> PanningOnScreenEdges;

	/** Toggles "smooth zooming". */
	TSharedPtr<FUICommandInfo> ToggleSmoothZooming;

	/** Toggles 'compact mode' for timing tracks. */
	TSharedPtr<FUICommandInfo> ToggleCompactMode;

	/** Toggles visibility for Main Graph track. */
	TSharedPtr<FUICommandInfo> ShowMainGraphTrack;

	/** Opens the Quick Find widget. */
	TSharedPtr<FUICommandInfo> QuickFind;

	/** Opens the Go to Time dialog to navigate to a specific timestamp. */
	TSharedPtr<FUICommandInfo> GoToTime;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights

#undef UE_API
