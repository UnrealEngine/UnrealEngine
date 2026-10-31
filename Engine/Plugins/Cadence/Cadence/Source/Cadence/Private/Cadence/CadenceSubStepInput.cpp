// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cadence/CadenceSubStepInput.h"

#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<int32> CVarCadenceSubStepInput(
		TEXT("cadence.VariableFrame.SubStepInput"),
		1,
		TEXT("Variable frame only. 1 (default): each client input entry says when within its physics step it happened, and the server\n")
		TEXT("applies each part in the frame whose span holds that instant, instead of the whole step at the step's start; the\n")
		TEXT("<predicts> payload is then stamped with the state's instant. 0: input is applied per whole step."),
		ECVF_Default);
}

bool CadenceIsSubStepInputEnabled()
{
	return CVarCadenceSubStepInput.GetValueOnGameThread() != 0;
}
