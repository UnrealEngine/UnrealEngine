// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/ModeUtils.h"

#include "HAL/IConsoleManager.h"

namespace UE::Editor::ModeUtils
{
	namespace
	{
		bool bModesAllowNonActorSelectionByDefault = true;
		FAutoConsoleVariableRef CVarModesAllowNonActorSelectionByDefault(
			TEXT("Editor.ModesAllowNonActorSelectionByDefault"),
			bModesAllowNonActorSelectionByDefault,
			TEXT("When true, modes allow non-actor selections if they don't override "
				"the non-actor-specific version of IsSelectionAllowed/IsSelectionDisallowed."),
			ECVF_Default);
	}

	bool AllowNonActorSelectionByDefault()
	{
		return bModesAllowNonActorSelectionByDefault;
	}
}
