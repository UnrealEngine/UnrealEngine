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
			AssetId (0)
	{
	}

	TraceServices::TPointTimeline<TArray<uint8>> VariablesTimeline;
	uint64 InstanceId;
	uint64 AssetId;
};

class FAnimNextProvider : public TraceServices::IProvider
{
public:
	static FName ProviderName;

	FAnimNextProvider(TraceServices::IAnalysisSession& InSession);

	void AppendModule(uint64 InModuleInstanceId, uint64 InModuleAssetId, uint64 InOuterObjectId);
	void AppendVariables(double ProfileTime, double RecordingTime, uint64 InModuleInstanceId, const TArrayView<const uint8>& VariableData);

	bool GetModuleId(uint64 ComponentId, uint64& OutModuleId) const;
	const FDataInterfaceData* GetDataInterfaceData(uint64 DataInterfaceId) const;

private:
	TraceServices::IAnalysisSession& Session;

	TMap<uint64, uint64> ComponentIdToModuleId;
	TMap<uint64, TSharedRef<FDataInterfaceData>> DataInterfaceData;
};
