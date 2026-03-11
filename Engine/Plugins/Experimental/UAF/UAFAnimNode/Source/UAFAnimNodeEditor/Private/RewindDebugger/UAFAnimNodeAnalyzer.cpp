// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAnimNodeAnalyzer.h"

#include "HAL/LowLevelMemTracker.h"
#include "Serialization/MemoryReader.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "UAFAnimNodeProvider.h"
#include "TraceServices/Utils.h"
#include "StructUtils/PropertyBag.h"
#include "Serialization/ObjectReader.h"

FUAFAnimNodeAnalyzer::FUAFAnimNodeAnalyzer(TraceServices::IAnalysisSession& InSession, FUAFAnimNodeProvider& InProvider)
	: Session(InSession)
	, Provider(InProvider)
{
}

void FUAFAnimNodeAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	auto& Builder = Context.InterfaceBuilder;

	Builder.RouteEvent(RouteId_AnimOpList, "UAFAnimNode", "AnimOpList");
}

bool FUAFAnimNodeAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FUAFAnimNodeAnalyzer"));

	TraceServices::FAnalysisSessionEditScope _(Session);

	const auto& EventData = Context.EventData;
	switch (RouteId)
	{
		case RouteId_AnimOpList:
		{
			uint64 OuterObjectId = EventData.GetValue<uint64>("OuterObjectId");
			uint64 GraphInstanceId = EventData.GetValue<uint64>("InstanceId");
			uint64 Cycle = EventData.GetValue<uint64>("Cycle");
			double RecordingTime = EventData.GetValue<double>("RecordingTime");

			TArrayView<const uint8> ListData = EventData.GetArrayView<uint8>("ListData");

			Provider.AppendAnimOpList(Context.EventTime.AsSeconds(Cycle), RecordingTime, OuterObjectId, GraphInstanceId, ListData);
			break;
		}
	}

	return true;
}
