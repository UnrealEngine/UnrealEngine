// Copyright Epic Games, Inc. All Rights Reserved.

#include "Module/ModuleTaskContext.h"

#include "Module/AnimNextModuleInstance.h"
#include "Module/ModuleGuard.h"

namespace UE::AnimNext
{

FModuleTaskContext::FModuleTaskContext(FAnimNextModuleInstance& InModuleInstance)
	: ModuleInstance(&InModuleInstance)
{
}

void FModuleTaskContext::QueueInputTraitEvent(FAnimNextTraitEventPtr Event) const
{
	FModuleWriteGuard Guard(ModuleInstance);

	ModuleInstance->QueueInputTraitEvent(MoveTemp(Event));
}

}
