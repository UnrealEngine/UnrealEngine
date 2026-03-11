// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAnimNodeProvider.h"
#include "ObjectTrace.h"

FName FUAFAnimNodeProvider::ProviderName("UAFAnimNodeProvider");

#define LOCTEXT_NAMESPACE "UAFAnimNodeProvider"

FUAFAnimNodeProvider::FUAFAnimNodeProvider(TraceServices::IAnalysisSession& InSession)
	: Session(InSession)
{
}

void FUAFAnimNodeProvider::AppendAnimOpList(double ProfileTime, double RecordingTime, uint64 OuterObjectId, uint64 GraphInstanceId, const TArrayView<const uint8>& ListData)
{
	Session.WriteAccessCheck();

	EvaluationGraphs.Add(OuterObjectId, GraphInstanceId);

	const TSharedRef<FAnimOpData>* Data = AnimOpData.Find(GraphInstanceId);
	if (Data == nullptr)
	{
		TSharedRef<FAnimOpData> NewData = MakeShared<FAnimOpData>(Session);
		NewData->GraphInstanceId = GraphInstanceId;
		AnimOpData.Add(GraphInstanceId, NewData);
		Data = AnimOpData.Find(GraphInstanceId);
	}

	if (!ListData.IsEmpty())
	{
		(*Data)->AnimOpTimeline.AppendEvent(ProfileTime, TArray<uint8>(ListData));
	}
}

const FAnimOpData* FUAFAnimNodeProvider::GetAnimOpData(uint64 GraphInstanceId) const
{
	Session.ReadAccessCheck();

	const TSharedRef<FAnimOpData>* Data = AnimOpData.Find(GraphInstanceId);
	if (Data)
	{
		return &**Data;
	}
	return nullptr;
}

void FUAFAnimNodeProvider::EnumerateEvaluationGraphs(uint64 OuterObjectId, TFunctionRef<void(uint64 GraphInstanceId)> Callback) const
{
	Session.ReadAccessCheck();

	TArray<uint64> GraphIds;
	EvaluationGraphs.MultiFind(OuterObjectId, GraphIds);
	
	for (uint64 GraphId : GraphIds)
	{
		Callback(GraphId);
	}
}

#undef LOCTEXT_NAMESPACE
