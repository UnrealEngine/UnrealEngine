// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateBindingFunction.h"

#if WITH_EDITOR
FSceneStateBindingFunction::FSceneStateBindingFunction(const UE::SceneState::FBindingFunctionInfo& InFunctionInfo)
{
	FunctionId = FGuid::NewGuid();
	Function.InitializeAs(InFunctionInfo.FunctionType);
	FunctionInstance.InitializeAs(InFunctionInfo.InstanceType);
}

bool FSceneStateBindingFunction::IsValid() const
{
	return FunctionId.IsValid() && Function.IsValid() && FunctionInstance.IsValid();
}
#endif
