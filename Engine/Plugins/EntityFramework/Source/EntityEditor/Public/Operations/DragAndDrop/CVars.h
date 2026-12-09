// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/IConsoleManager.h"

#define UE_API ENTITYEDITOR_API

namespace UE::Editor::DataStorage::Operations
{
	/** Returns whether the new teds drop operations workflow should be used for drag&drop. */
	UE_API bool UseDropOperations();
	/** Returns the cvar of the new teds drop operations workflow. */
	UE_API IConsoleVariable& GetUseDropOperationsCVar();

	/** Returns the priority the placement subsystem operation takes during teds drop operations. */
	UE_API int32 GetPlacementSubsystemPriority();
	/** Returns the cvar of the placement subsystem operation priority. */
	UE_API IConsoleVariable& GetPlacementSubsystemPriorityCVar();
	/** Updates the placement subsystem operation's priority from the cvar. */
	UE_API void UpdatePlacementSubsystemPriority();
}

#undef UE_API
