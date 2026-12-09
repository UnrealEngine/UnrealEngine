// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceInputWeigh.h"

#include "Cadence/CadenceSubStepInput.h"
#include "HAL/IConsoleManager.h"

namespace
{
	int32 GCadenceSubStepWeightLevels = 1;
	FAutoConsoleVariableRef CVarCadenceSubStepWeightLevels(
		TEXT("cadence.VariableFrame.SubStepWeightLevels"),
		GCadenceSubStepWeightLevels,
		TEXT("Variable frame, server, with cadence.VariableFrame.SubStepInput. 1 (default): an axis action's parts due in a frame are applied\n")
		TEXT("as one value, the level's time-weighted mean over the frame, so the frame's single tick integrates what the client's frames\n")
		TEXT("did; the level the frame ended on fires after the step. Bool and cumulative actions keep firing per part. 0: per part."),
		ECVF_Default);

	int32 GCadenceSubStepWeightPress = 0;
	FAutoConsoleVariableRef CVarCadenceSubStepWeightPress(
		TEXT("cadence.VariableFrame.SubStepWeightPress"),
		GCadenceSubStepWeightPress,
		TEXT("Server, with cadence.VariableFrame.SubStepWeightLevels. 0 (default): a fresh press fires whole at the frame's start, once, so a one-shot\n")
		TEXT("reaches its handler as the owner raised it; only held levels are weighted. 1: the frame that begins a level activation integrates the\n")
		TEXT("level's mean from the press instant and fires the level after the step, so the press lands at its instant and the handler sees two values."),
		ECVF_Default);
}

bool CadenceIsSubStepWeightPressEnabled()
{
	return GCadenceSubStepWeightPress != 0;
}

bool CadenceIsSubStepWeightLevelsEnabled()
{
	return CadenceIsSubStepInputEnabled() && GCadenceSubStepWeightLevels != 0;
}
