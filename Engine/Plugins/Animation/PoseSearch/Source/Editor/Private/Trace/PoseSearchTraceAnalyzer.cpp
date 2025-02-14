// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearchTraceAnalyzer.h"

#include "HAL/LowLevelMemTracker.h"
#include "PoseSearchTraceProvider.h"
#include "Serialization/MemoryReader.h"
#include "PoseSearch/Trace/PoseSearchTraceLogger.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "PoseSearch/PoseSearchCustomVersion.h"

namespace UE::PoseSearch
{

FTraceAnalyzer::FTraceAnalyzer(TraceServices::IAnalysisSession& InSession, FTraceProvider& InTraceProvider)
: Session(InSession), TraceProvider(InTraceProvider)
{
}

void FTraceAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	FInterfaceBuilder& Builder = Context.InterfaceBuilder;
	
	Builder.RouteEvent(RouteId_MotionMatchingState, "PoseSearch", "MotionMatchingState");
	Builder.RouteEvent(RouteId_MotionMatchingState2, "PoseSearch", "MotionMatchingState2");
}

bool FTraceAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/PoseSearch::FTraceAnalyzer"));

	TraceServices::FAnalysisSessionEditScope Scope(Session);

	if (RouteId == RouteId_MotionMatchingState)
	{
		FTraceMotionMatchingStateMessage Message;
		FMemoryReaderView Archive(Context.EventData.GetArrayView<uint8>("Data"));

		// Ensure we have not versions.
		FCustomVersionContainer CustomVersionContainer;
		Archive.SetCustomVersions(CustomVersionContainer);
		
		Archive << Message;
		TraceProvider.AppendMotionMatchingState(Message, Context.EventTime.AsSeconds(Message.Cycle));
	}
	else if (RouteId == RouteId_MotionMatchingState2)
	{
		FTraceMotionMatchingStateMessage Message;
		FMemoryReaderView Archive(Context.EventData.GetArrayView<uint8>("Data"));

		// Ensure we have the version that matches this RouteId event.
		FCustomVersionContainer CustomVersionContainer;
		CustomVersionContainer.SetVersion(FPoseSearchCustomVersion::GUID, FPoseSearchCustomVersion::DeprecatedTrajectoryTypes, TEXT("Dev-PoseSearch-Version"));
		Archive.SetCustomVersions(CustomVersionContainer);

		Archive << Message;
		TraceProvider.AppendMotionMatchingState(Message, Context.EventTime.AsSeconds(Message.Cycle));
	}
	else
	{
		// Should not happen
		checkNoEntry();
	}

	return true;
}
} // namespace UE::PoseSearch
