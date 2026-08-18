// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Queries/Types.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::DataStorage::ActorCompatibility
{
	// Starts listening for changes to the settings that decide where the actor sync queries run.
	void BindConsoleVariableCallbacks();
	// Stops listening for changes to the settings that decide where the actor sync queries run.
	void UnbindConsoleVariableCallbacks();

	/**
	 * Reports where the actor sync query callbacks should run. Off the game thread the actor reads are only safe while the
	 * editor tick keeps the game thread parked for the whole processing phase, so the mode follows that guarantee.
	 */
	EResolvedExecutionMode ResolveActorSyncExecutionMode(const ICoreProvider& DataStorage);
}
