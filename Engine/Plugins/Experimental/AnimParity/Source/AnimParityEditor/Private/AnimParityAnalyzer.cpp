// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityAnalyzer.h"

#include "AnimParityProvider.h"
#include "Common/ProviderLock.h"
#include "HAL/LowLevelMemTracker.h"
#include "TraceServices/Model/AnalysisSession.h"

FAnimParityAnalyzer::FAnimParityAnalyzer(TraceServices::IAnalysisSession& InSession, FAnimParityProvider& InProvider)
	: Session(InSession)
	, Provider(InProvider)
{
}

void FAnimParityAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	FInterfaceBuilder& Builder = Context.InterfaceBuilder;
	Builder.RouteEvent(static_cast<uint16>(ERouteId::FrameMarker), "AnimParity", "FrameMarker");

	// The mesh events carry the bone parents the local-space comparison needs.
	Builder.RouteEvent(static_cast<uint16>(ERouteId::SkeletalMesh2), "Animation", "SkeletalMesh2");
	Builder.RouteEvent(static_cast<uint16>(ERouteId::SkeletalMesh3), "Animation", "SkeletalMesh3");
}

bool FAnimParityAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FAnimParityAnalyzer"));

	TraceServices::FAnalysisSessionEditScope SessionEditScope(Session);
	TraceServices::FProviderEditScopeLock ProviderEditScope(Provider);

	const FEventData& EventData = Context.EventData;
	switch (static_cast<ERouteId>(RouteId))
	{
	case ERouteId::FrameMarker:
	{
		FAnimParityFrameMarker Marker;
		Marker.ProfileTime = Context.EventTime.AsSeconds(EventData.GetValue<uint64>("Cycle"));
		Marker.RecordingTime = EventData.GetValue<double>("RecordingTime");
		Marker.BaselineComponentId = EventData.GetValue<uint64>("BaselineComponentId");
		Marker.CandidateComponentId = EventData.GetValue<uint64>("CandidateComponentId");
		Marker.FrameCounter = EventData.GetValue<uint16>("FrameCounter");
		Marker.BaselineLod = EventData.GetValue<uint16>("BaselineLod");
		Marker.CandidateLod = EventData.GetValue<uint16>("CandidateLod");
		Provider.AppendFrameMarker(EventData.GetValue<uint64>("SubjectId"), Marker);
		break;
	}
	case ERouteId::SkeletalMesh2:
	case ERouteId::SkeletalMesh3:
		Provider.AppendMeshParentIndices(EventData.GetValue<uint64>("Id"), EventData.GetArrayView<int32>("ParentIndices"));
		break;
	}

	return true;
}
