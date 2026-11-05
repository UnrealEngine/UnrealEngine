// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextRigVMAssetSchema.h"
#include "AnimNextExecuteContext.h"
#include "RigVMCore/RigVMFunction.h"
#include "UncookedOnlyUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNextRigVMAssetSchema)

UUAFRigVMAssetSchema::UUAFRigVMAssetSchema()
{
	SetExecuteContextStruct(FAnimNextExecuteContext::StaticStruct());
}

bool UUAFRigVMAssetSchema::SupportsUnitFunction_NoLock(URigVMController* InController, const FRigVMFunction* InUnitFunction,
	FRigVMRegistryHandle& InRegistry) const
{
	// The schema check blocks scripted creation as well as menus.
	// Loading existing nodes skips this check.
	if (InUnitFunction && UE::UAF::UncookedOnly::CVarHideTraitNodes.GetValueOnAnyThread()
		&& UE::UAF::UncookedOnly::IsRunGraphStruct(InUnitFunction->Struct))
	{
		return false;
	}

	return Super::SupportsUnitFunction_NoLock(InController, InUnitFunction, InRegistry);
}
