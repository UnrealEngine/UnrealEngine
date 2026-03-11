// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNodeTrace.h"

#include "ObjectAsTraceIdProxyArchive.h"
#include "ObjectTrace.h"
#include "Serialization/MemoryWriter.h"
#include "UAFAssetInstance.h"
#include "UAF/AnimOpCore/UAFInstancedAnimOpList.h"

#if UAF_TRACE_ENABLED

UE_TRACE_EVENT_BEGIN(UAFAnimNode, AnimOpList)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_EVENT_FIELD(uint64, OuterObjectId)
	UE_TRACE_EVENT_FIELD(uint64, InstanceId)
	UE_TRACE_EVENT_FIELD(uint8[], ListData)
UE_TRACE_EVENT_END()

namespace UE::UAF
{
	void TraceAnimOps(const TArray<FUAFAnimOp*>& AnimOps, const FUAFAssetInstance& RootGraph, const UObject* OuterObject)
	{
		uint64 InstanceId = RootGraph.GetUniqueId();

		double RecordingTime = 0;
		if (OuterObject)
		{
			RecordingTime = FObjectTrace::GetWorldElapsedTime(OuterObject->GetWorld());
		}

		TArray<uint8> ArchiveData;
		FMemoryWriter WriterArchive(ArchiveData);
		FObjectAsTraceIdProxyArchive Archive(WriterArchive);

		static const FUAFInstancedAnimOpList Defaults;
		FUAFInstancedAnimOpList InstancedAnimOpList(AnimOps);
		FUAFInstancedAnimOpList::StaticStruct()->SerializeItem(Archive, &InstancedAnimOpList, &Defaults);

		UE_TRACE_LOG(UAFAnimNode, AnimOpList, UAFChannel)
			<< AnimOpList.Cycle(FPlatformTime::Cycles64())
			<< AnimOpList.OuterObjectId(FObjectTrace::GetObjectId(OuterObject))
			<< AnimOpList.RecordingTime(RecordingTime)
			<< AnimOpList.InstanceId(InstanceId)
			<< AnimOpList.ListData(ArchiveData.GetData(), ArchiveData.Num());

	}
}

#endif
