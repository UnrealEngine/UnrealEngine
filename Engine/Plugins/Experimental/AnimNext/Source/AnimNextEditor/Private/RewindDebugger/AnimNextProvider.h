// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/EngineBaseTypes.h"
#include "Model/PointTimeline.h"
#include "Containers/Map.h"
#include "Templates/SharedPointer.h"
#include "Model/IntervalTimeline.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace TraceServices { class IAnalysisSession; }

struct FDataInterfaceData
{
	FDataInterfaceData(TraceServices::IAnalysisSession& Session)
		: VariablesTimeline(Session.GetLinearAllocator( )),
			InstanceId (0),
			HostInstanceId (0),
			OuterObjectId (0),
			AssetId (0),
			StartTime (-1),
			EndTime (-1)
	{
	}

	TraceServices::TPointTimeline<TArray<uint8>> VariablesTimeline;
	uint64 InstanceId;
	uint64 HostInstanceId;
	uint64 OuterObjectId;
	uint64 AssetId;
	double StartTime;
	double EndTime;
};

class FAnimNextProvider : public TraceServices::IProvider
{
public:
	static FName ProviderName;

	FAnimNextProvider(TraceServices::IAnalysisSession& InSession);

	void AppendInstance(uint64 InstanceId, uint64 HostInstanceId,  uint64 AssetId, uint64 OuterObjectId);
	void AppendVariables(double ProfileTime, double RecordingTime, uint64 InModuleInstanceId, const TArrayView<const uint8>& VariableData);

	bool GetModuleId(uint64 ComponentId, uint64& OutModuleId) const;
	const FDataInterfaceData* GetDataInterfaceData(uint64 DataInterfaceId) const;

	void EnumerateChildInstances(uint64 InstanceId, TFunctionRef<void(const FDataInterfaceData&)> Callback) const;

private:
	TraceServices::IAnalysisSession& Session;

	TMap<uint64, uint64> ComponentIdToModuleId;
	TMap<uint64, TSharedRef<FDataInterfaceData>> DataInterfaceData;
};
