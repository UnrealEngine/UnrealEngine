// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextTrace.h"

#include "ObjectTrace.h"
#include "Module/AnimNextModuleInstance.h"
#include "Serialization/ObjectWriter.h"

#if ANIMNEXT_TRACE_ENABLED


UE_TRACE_EVENT_BEGIN(AnimNext, Module)
	UE_TRACE_EVENT_FIELD(uint64, ModuleInstanceId)
	UE_TRACE_EVENT_FIELD(uint64, OuterObjectId)
	UE_TRACE_EVENT_FIELD(uint64, ModuleAssetId)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AnimNext, ModuleVariables)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_EVENT_FIELD(uint64, ModuleInstanceId)
	UE_TRACE_EVENT_FIELD(uint8[], VariableData)
UE_TRACE_EVENT_END()

UE_TRACE_CHANNEL_DEFINE(AnimNextChannel);

namespace UE::AnimNext
{
	
TSet<uint64> GTracedModules;
FCriticalSection GTracedModulesLock;

void FAnimNextTrace::Reset()
{
	GTracedModules.Empty();
}

void FAnimNextTrace::OutputAnimNextModuleInstance(const FAnimNextModuleInstance* ModuleInstance)
{
	bool bChannelEnabled = UE_TRACE_CHANNELEXPR_IS_ENABLED(AnimNextChannel);
	if (!bChannelEnabled || ModuleInstance == nullptr)
	{
		return;
	}

	if (CANNOT_TRACE_OBJECT(ModuleInstance->GetObject()))
	{
		return;
	}
	uint64 ModuleId = ModuleInstance->GetHandle().GetUniqueId();
	
	bool bTrace = false;

	{
		FScopeLock Lock(&GTracedModulesLock);
		
		if (!GTracedModules.Contains(ModuleId))
		{
			GTracedModules.Add(ModuleId);
			bTrace = true;
		}
	}

	if (bTrace)
	{
		TRACE_OBJECT(ModuleInstance->GetObject());
		TRACE_OBJECT(ModuleInstance->GetModule());

		UE_TRACE_LOG(AnimNext, Module, AnimNextChannel)
			<< Module.ModuleInstanceId(ModuleId)
			<< Module.OuterObjectId(FObjectTrace::GetObjectId(ModuleInstance->GetObject()))
			<< Module.ModuleAssetId(FObjectTrace::GetObjectId(ModuleInstance->GetModule()));
	}
}

void FAnimNextTrace::OutputAnimNextModuleInstanceVariables(const FAnimNextModuleInstance* ModuleInstance)
{
	bool bChannelEnabled = UE_TRACE_CHANNELEXPR_IS_ENABLED(AnimNextChannel);
	if (!bChannelEnabled || ModuleInstance == nullptr)
	{
		return;
	}

	if (CANNOT_TRACE_OBJECT(ModuleInstance->GetObject()))
	{
		return;
	}
	uint64 ModuleId = ModuleInstance->GetHandle().GetUniqueId();

	TRACE_ANIMNEXT_MODULE(ModuleInstance);

	const FInstancedPropertyBag Variables = ModuleInstance->GetVariables();

	TArray<uint8> ArchiveData;
	FObjectWriter Archive(ArchiveData);
	const_cast<FInstancedPropertyBag&>(Variables).Serialize(Archive);

	UE_TRACE_LOG(AnimNext, ModuleVariables, AnimNextChannel)
			<< ModuleVariables.Cycle(FPlatformTime::Cycles64())
			<< ModuleVariables.RecordingTime(FObjectTrace::GetWorldElapsedTime(ModuleInstance->GetObject()->GetWorld()))
			<< ModuleVariables.ModuleInstanceId(ModuleId)
			<< ModuleVariables.VariableData(ArchiveData.GetData(), ArchiveData.Num());
}

}

#endif
