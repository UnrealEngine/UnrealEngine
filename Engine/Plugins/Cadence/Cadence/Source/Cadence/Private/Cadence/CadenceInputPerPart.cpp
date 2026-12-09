// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceInputPerPart.h"

#include "Cadence/CadenceInputMerge.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"

namespace
{
	/** The Verse pointer actions (/Verse.org/Input UI): each carries a screen position in cm while it is active. */
	FString GCadenceInputPerPartActions = TEXT("IA_PointerSelect,IA_PointerZoom,IA_PointerRotate");

	/** cadence.Input.PerPartActions parsed once per change: CadenceIsPerPartAction runs per action every server frame. */
	TSet<FName> GCadencePerPartActionNames = CadenceParseActionNames(GCadenceInputPerPartActions);

	FAutoConsoleVariableRef CVarCadenceInputPerPartActions(
		TEXT("cadence.Input.PerPartActions"),
		GCadenceInputPerPartActions,
		TEXT("SERVER, with cadence.VariableFrame.SubStepWeightLevels: comma-separated input action names (e.g. IA_PointerSelect) whose value is\n")
		TEXT("absolute while the action is active and zero otherwise, like a pointer's screen position, rather than a level. The server raises\n")
		TEXT("each sub-step part of such an action as the owner raised it, as it does for bool and cumulative actions, where a level's parts\n")
		TEXT("are raised as their time-weighted mean over the frame: a press or release partway through a frame would give the position\n")
		TEXT("scaled by the share of the frame the action was active. Empty: every non-bool, non-cumulative action is weighted."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			GCadencePerPartActionNames = CadenceParseActionNames(Variable->GetString());
		}));

	/** An ini value lands before the change callback is attached; the engine calls sinks once ini settings are in. */
	FAutoConsoleVariableSink CVarCadenceInputPerPartActionsSink(FConsoleCommandDelegate::CreateLambda([]()
	{
		GCadencePerPartActionNames = CadenceParseActionNames(GCadenceInputPerPartActions);
	}));
}

bool CadenceIsPerPartAction(const UInputAction* Action)
{
	return Action != nullptr && GCadencePerPartActionNames.Contains(Action->GetFName());
}
