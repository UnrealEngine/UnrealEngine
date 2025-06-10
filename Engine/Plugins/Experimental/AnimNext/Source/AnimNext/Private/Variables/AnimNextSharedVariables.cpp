// Copyright Epic Games, Inc. All Rights Reserved.

#include "Variables/AnimNextSharedVariables.h"
#include "AnimNextExecuteContext.h"

#if WITH_EDITOR	
#include "Engine/ExternalAssetDependencyGatherer.h"
REGISTER_ASSETDEPENDENCY_GATHERER(FExternalAssetDependencyGatherer, UAnimNextSharedVariables);
#endif // WITH_EDITOR

UAnimNextSharedVariables::UAnimNextSharedVariables(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ExtendedExecuteContext.SetContextPublicDataStruct(FAnimNextExecuteContext::StaticStruct());
}
