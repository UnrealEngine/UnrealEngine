// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextAnalyzer.h"

#include "HAL/LowLevelMemTracker.h"
#include "Serialization/MemoryReader.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "AnimNextProvider.h"
#include "TraceServices/Utils.h"
#include "StructUtils/PropertyBag.h"
#include "Serialization/ObjectReader.h"

FAnimNextAnalyzer::FAnimNextAnalyzer(TraceServices::IAnalysisSession& InSession, FAnimNextProvider& InProvider)
	: Session(InSession)
	, Provider(InProvider)
{
}

void FAnimNextAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	auto& Builder = Context.InterfaceBuilder;

	Builder.RouteEvent(RouteId_Module, "AnimNext", "Module");
	Builder.RouteEvent(RouteId_ModuleVariables, "AnimNext", "ModuleVariables");
}

bool FAnimNextAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FAnimNextAnalyzer"));

	TraceServices::FAnalysisSessionEditScope _(Session);

	const auto& EventData = Context.EventData;
	switch (RouteId)
	{
		case RouteId_Module:
		{
			uint64 ModuleInstanceId = EventData.GetValue<uint64>("ModuleInstanceId");
			uint64 ModuleAssetId = EventData.GetValue<uint64>("ModuleAssetId");
			uint64 OuterObjectId = EventData.GetValue<uint64>("OuterObjectId");
			Provider.AppendModule(ModuleInstanceId, ModuleAssetId, OuterObjectId);
			break;
		}
		case RouteId_ModuleVariables:
		{
			uint64 ModuleInstanceId = EventData.GetValue<uint64>("ModuleInstanceId");
			uint64 Cycle = EventData.GetValue<uint64>("Cycle");
			double RecordingTime = EventData.GetValue<double>("RecordingTime");

			TArrayView<const uint8> VariableData = EventData.GetArrayView<uint8>("VariableData");

			Provider.AppendVariables(Context.EventTime.AsSeconds(Cycle), RecordingTime, ModuleInstanceId, VariableData);
			break;
		}
	}

	return true;
}
