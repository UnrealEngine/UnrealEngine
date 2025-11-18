// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextStateTreeFunctionLibraryHelper.h"
#include "RigVMBlueprintGeneratedClass.h"
#include "UncookedOnlyUtils.h"

static bool bStateTreeSearchForFunctions = true;
static FAutoConsoleVariableRef CVarStateTreeSearchForFunctions(
	TEXT("a.UAF.Experimental.StateTreeSearchForFunctions"),
	bStateTreeSearchForFunctions,
	TEXT("Temp CVar. This disables a slow global asset search that happens per details panel in UAF ST. We have sometimes 6x details panel in ST, so don't do that."));

const TArray<FName> UAnimNextStateTreeFunctionLibraryHelper::GetExposedAnimNextFunctionNames()
{
	// Can't cache here since the list of functions is dynamic.
	TArray<FName> Result;

	TMap<FAssetData, FRigVMGraphFunctionHeaderArray> FunctionExports;

	if (bStateTreeSearchForFunctions)
	{
		UE::UAF::UncookedOnly::FUtils::GetExportedFunctionsFromAssetRegistry(UE::UAF::AnimNextPublicGraphFunctionsExportsRegistryTag, FunctionExports);
		UE::UAF::UncookedOnly::FUtils::GetExportedFunctionsFromAssetRegistry(UE::UAF::ControlRigAssetPublicGraphFunctionsExportsRegistryTag, FunctionExports);
	}
	
	for (const TPair<FAssetData, FRigVMGraphFunctionHeaderArray>& Export : FunctionExports.Array())
	{
		for (const FRigVMGraphFunctionHeader& FunctionHeader : Export.Value.Headers)
		{
			Result.Add(FunctionHeader.Name);
		}
	}

	return Result;
}