// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceSubStepInput.h"

#include "HAL/IConsoleManager.h"

namespace
{
	int32 GCadenceSubStepInput = 1;
	FAutoConsoleVariableRef CVarCadenceSubStepInput(
		TEXT("cadence.VariableFrame.SubStepInput"),
		GCadenceSubStepInput,
		TEXT("Variable frame only. 1 (default): each client input entry says when within its physics step it happened, and the server\n")
		TEXT("applies each part in the frame whose span holds that instant, instead of the whole step at the step's start; the\n")
		TEXT("<predicts> payload is then stamped with the state's instant. 0: input is applied per whole step."),
		ECVF_Default);

	/** The client worlds of this process that follow a server's switch, and the value it has. */
	int32 GCadenceSubStepInputFollowers = 0;
	bool bGCadenceServerSubStepInput = false;
}

bool CadenceIsSubStepInputEnabled()
{
	return (GCadenceSubStepInputFollowers > 0) ? bGCadenceServerSubStepInput : (GCadenceSubStepInput != 0);
}

bool CadenceIsSubStepInputCVarOn()
{
	return GCadenceSubStepInput != 0;
}

void CadenceFollowServerSubStepInput(bool bServerValue)
{
	++GCadenceSubStepInputFollowers;
	bGCadenceServerSubStepInput = bServerValue;
}

void CadenceStopFollowingServerSubStepInput()
{
	GCadenceSubStepInputFollowers = FMath::Max(0, GCadenceSubStepInputFollowers - 1);
}
