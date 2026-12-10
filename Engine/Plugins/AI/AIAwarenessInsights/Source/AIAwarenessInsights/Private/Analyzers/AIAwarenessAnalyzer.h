// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Trace/Analyzer.h"

namespace TraceServices
{
	class IAnalysisSession;
}

class FAIAwarenessProvider;

class FAIAwarenessAnalyzer : public UE::Trace::IAnalyzer
{
public:
	FAIAwarenessAnalyzer(TraceServices::IAnalysisSession& InSession, FAIAwarenessProvider& InProvider);

	virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
	virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override;

private:
	enum : uint16
	{
		RouteId_NameTable,
		RouteId_Agent,
		RouteId_Noise,
		RouteId_NoiseListener,
		RouteId_Perceived,
		RouteId_PerceptionStateChanged,
		RouteId_GoalChanged,
		RouteId_AlertnessMeterChanged,
		RouteId_AlertLevelChanged,
		RouteId_AwarenessShared,
		RouteId_GroupThreatChanged,
		RouteId_Count
	};

	TraceServices::IAnalysisSession& Session;
	FAIAwarenessProvider& Provider;

	// Malformed trace data is reported once per event type rather than once per event.
	bool bWarnedMalformedVector[RouteId_Count] = {};
	bool bWarnedUnknownGroupThreatChange = false;
	bool bWarnedUnknownNoiseId = false;
};
