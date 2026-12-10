// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassGameplaySettings.h"
#include "Mass/ProcessingTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassGameplaySettings)

TArray<EProcessorExecutionFlags, TInlineAllocator<4>> UMassGameplaySettings::GetEntityConfigValidationTargets() const
{
	TArray<EProcessorExecutionFlags, TInlineAllocator<4>> Targets;
	if (bValidateStandalone)
	{
		Targets.Add(EProcessorExecutionFlags::Standalone);
	}
	if (bValidateDedicatedServer)
	{
		Targets.Add(EProcessorExecutionFlags::Server);
	}
	if (bValidateClient)
	{
		Targets.Add(EProcessorExecutionFlags::Client);
	}
	if (bValidateListenServer)
	{
		Targets.Add(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server);
	}
	return Targets;
}
