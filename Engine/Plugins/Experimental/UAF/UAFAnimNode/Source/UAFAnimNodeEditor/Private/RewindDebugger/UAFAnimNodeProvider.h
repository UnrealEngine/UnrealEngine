// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/EngineBaseTypes.h"
#include "Model/PointTimeline.h"
#include "Containers/Map.h"
#include "Templates/SharedPointer.h"
#include "Model/IntervalTimeline.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace TraceServices { class IAnalysisSession; }


struct FSmallPageSettings
{
	enum
	{
		EventsPerPage = 4096
	};
};

struct FAnimOpData
{
	FAnimOpData(TraceServices::IAnalysisSession& Session)
		: GraphInstanceId(0),
		AnimOpTimeline(Session.GetLinearAllocator())

	{
	}

	uint64 GraphInstanceId;
	TraceServices::TPointTimeline<TArray<uint8>, FSmallPageSettings> AnimOpTimeline;
};

struct FAnimNodeUpdateData
{
	double ProfileTime;
	double RecordingTime;
	uint64 ParentNodeId;
	uint64 NodeId;
	float TotalWeight;
};

struct FAnimNodeUpdateTimelineData
{
	FAnimNodeUpdateTimelineData(TraceServices::IAnalysisSession& Session)
		: GraphInstanceId(0),
		NodeUpdateTimeline(Session.GetLinearAllocator())
	{
	}

	uint64 GraphInstanceId;
	TraceServices::TPointTimeline<FAnimNodeUpdateData,FSmallPageSettings> NodeUpdateTimeline;
};

struct FAnimNodeValueData
{
	double ProfileTime;
	double RecordingTime;
	uint64 NodeId;
	uint32 NameId;
	uint8 Type;
	TArray<uint8, TInlineAllocator<8>> Value;
};


struct FAnimNodeValueTimelineData
{
	FAnimNodeValueTimelineData(TraceServices::IAnalysisSession& Session)
		: GraphInstanceId(0),
		NodeValueTimeline(Session.GetLinearAllocator())
	{
	}

	uint64 GraphInstanceId;
	TraceServices::TPointTimeline<FAnimNodeValueData,FSmallPageSettings> NodeValueTimeline;
};

class FUAFAnimNodeProvider : public TraceServices::IProvider
{
public:
	static FName ProviderName;

	FUAFAnimNodeProvider(TraceServices::IAnalysisSession& InSession);

	const FAnimOpData* GetAnimOpData(uint64 GraphInstanceId) const;
	const FAnimNodeUpdateTimelineData* GetAnimNodeTimelineData(uint64 GraphInstanceId) const;
	const FAnimNodeValueTimelineData* GetAnimNodeValueTimelineData(uint64 GraphInstanceId) const;
	
	void AppendAnimOpList(double ProfileTime, double RecordingTime, uint64 ObjectInstanceId, uint64 GraphInstanceId, const TArrayView<const uint8>& ListData);
	void AppendAnimNodeUpdate(double ProfileTime, double RecordingTime, uint64 RootGraphId, uint64 NodeId, uint64 ParentNodeId, float TotalWeight);
	void AppendAnimNodeValue(double ProfileTime, double RecordingTime, uint64 RootGraphId, uint64 NodeId, uint8 TypeId, uint32 NameId, TConstArrayView<uint8> Value);
	
	void EnumerateEvaluationGraphs(uint64 OuterObjectId, TFunctionRef<void(uint64 GraphInstanceId)> Callback) const;
	
private:
	TraceServices::IAnalysisSession& Session;

	TMap<uint64, TSharedRef<FAnimOpData>> AnimOpData;
	TMap<uint64, TSharedRef<FAnimNodeUpdateTimelineData>> AnimNodeUpdateTimelineData;
	TMap<uint64, TSharedRef<FAnimNodeValueTimelineData>> AnimNodeValueTimelineData;

	// map from object id to a list of graph instance ids that have evaluation data
	TMultiMap<uint64, uint64> EvaluationGraphs;
};
