// Copyright Epic Games, Inc. All Rights Reserved.

#include "RewindDebugger/AnimNextTrace.h"

#include "ObjectTrace.h"
#include "Chaos/ParticleDirtyFlags.h"
#include "DataInterface/AnimNextDataInterfaceInstance.h"
#include "Module/AnimNextModuleInstance.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

#if ANIMNEXT_TRACE_ENABLED


UE_TRACE_EVENT_BEGIN(AnimNext, Instance)
	UE_TRACE_EVENT_FIELD(uint64, InstanceId)
	UE_TRACE_EVENT_FIELD(uint64, HostInstanceId)
	UE_TRACE_EVENT_FIELD(uint64, OuterObjectId)
	UE_TRACE_EVENT_FIELD(uint64, AssetId)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AnimNext, InstanceVariables)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_EVENT_FIELD(uint64, InstanceId)
	UE_TRACE_EVENT_FIELD(uint8[], VariableData)
UE_TRACE_EVENT_END()

UE_TRACE_CHANNEL_DEFINE(AnimNextChannel);

namespace UE::AnimNext
{

FCriticalSection GTracedInstancesLock;
TSet<uint64> GTracedInstances;

void FAnimNextTrace::Reset()
{
	GTracedInstances.Empty();
}

void FAnimNextTrace::OutputAnimNextInstance(const FAnimNextDataInterfaceInstance* DataInterface, const UObject* OuterObject)
{
	bool bChannelEnabled = UE_TRACE_CHANNELEXPR_IS_ENABLED(AnimNextChannel);
	if (!bChannelEnabled || DataInterface == nullptr)
	{
		return;
	}

	if (CANNOT_TRACE_OBJECT(OuterObject))
	{
		return;
	}
	
	uint64 InstanceId = DataInterface->GetUniqueId();

	bool bTrace = false;

	{
		FScopeLock Lock(&GTracedInstancesLock);
		
		if (!GTracedInstances.Contains(InstanceId))
		{
			GTracedInstances.Add(InstanceId);
			bTrace = true;
		}
	}

	if (bTrace)
	{
		if (DataInterface->GetHost())
		{
			OutputAnimNextInstance(DataInterface->GetHost(), OuterObject);
		}
		
		TRACE_OBJECT(OuterObject);
		TRACE_OBJECT(DataInterface->GetDataInterface());
		
		const FAnimNextDataInterfaceInstance* HostInstance = DataInterface->GetHost();

		UE_TRACE_LOG(AnimNext, Instance, AnimNextChannel)
			<< Instance.InstanceId(InstanceId)
			<< Instance.OuterObjectId(FObjectTrace::GetObjectId(OuterObject))
			<< Instance.HostInstanceId(HostInstance ? HostInstance->GetUniqueId() : 0)
			<< Instance.AssetId(FObjectTrace::GetObjectId(DataInterface->GetDataInterface()));
	}
}

void FAnimNextTrace::OutputAnimNextVariables(const FAnimNextDataInterfaceInstance* Instance, const UObject* OuterObject)
{
	bool bChannelEnabled = UE_TRACE_CHANNELEXPR_IS_ENABLED(AnimNextChannel);
	if (!bChannelEnabled || Instance == nullptr || OuterObject == nullptr)
	{
		return;
	}

	uint64 InstanceId = Instance->GetUniqueId();

	if (CANNOT_TRACE_OBJECT(OuterObject))
	{
		return;
	}

	OutputAnimNextInstance(Instance, OuterObject);
	
	FInstancedPropertyBag Variables = Instance->GetVariables();
	if (Variables.GetPropertyBagStruct())
	{
		TConstArrayView<FPropertyBagPropertyDesc> PropertyDescs = Variables.GetPropertyBagStruct()->GetPropertyDescs();
		for(int i =0; i<PropertyDescs.Num(); i++)
		{
			uint8* ValueMemory = Instance->GetMemoryForVariable(i, PropertyDescs[i].Name, PropertyDescs[i].CachedProperty);
			PropertyDescs[i].CachedProperty->CopySingleValue(const_cast<uint8*>(Variables.GetValue().GetMemory()) +  PropertyDescs[i].CachedProperty->GetOffset_ForInternal(), ValueMemory);
		}

		TArray<uint8> ArchiveData;
		FMemoryWriter WriterArchive(ArchiveData);
		FObjectAndNameAsStringProxyArchive Archive(WriterArchive, /*bInLoadIfFindFails*/true);
		const_cast<FInstancedPropertyBag&>(Variables).Serialize(Archive);

		UE_TRACE_LOG(AnimNext, InstanceVariables, AnimNextChannel)
				<< InstanceVariables.Cycle(FPlatformTime::Cycles64())
				<< InstanceVariables.RecordingTime(FObjectTrace::GetWorldElapsedTime(OuterObject->GetWorld()))
				<< InstanceVariables.InstanceId(InstanceId)
				<< InstanceVariables.VariableData(ArchiveData.GetData(), ArchiveData.Num());
	}
	else
	{
		UE_TRACE_LOG(AnimNext, InstanceVariables, AnimNextChannel)
				<< InstanceVariables.Cycle(FPlatformTime::Cycles64())
				<< InstanceVariables.RecordingTime(FObjectTrace::GetWorldElapsedTime(OuterObject->GetWorld()))
				<< InstanceVariables.InstanceId(InstanceId);
	}
}
	
}

#endif
