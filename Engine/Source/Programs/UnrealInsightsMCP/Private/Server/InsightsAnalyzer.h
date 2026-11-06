// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "Trace/Analyzer.h"

struct FSessionMetadata;
struct FFrameData;
struct FCounterInfo;
struct FCounterSample;

namespace TraceAnalysisCore
{
	class FCounterProvider;
}

/**
 * Custom IAnalyzer for session metadata (Diagnostics::Session2), frame events
 * (BeginFrame), and Stats-channel counters (StatsSpec, StatsEventBatch,
 * StatsEventBatch2).
 *
 * Stats-channel counters take their ids from the Counters-channel provider
 * (FCounterProvider::AllocateCounterId), since both write into the session's counter maps.
 */
class FInsightsAnalyzer : public UE::Trace::IAnalyzer
{
public:
	/**
	 * @param InMetadata       Session-owned metadata struct populated from Diagnostics::Session2.
	 * @param InFrameData      Session-owned frame data populated from BeginFrame events.
	 * @param InCounterInfoMap Session-owned counter info map; Stats-channel counters are added here.
	 * @param InCounterSamples Session-owned counter samples map; Stats-channel samples are written here.
	 * @param InCounterProvider The Counters-channel provider, whose counter ids the Stats-channel counters share.
	 */
	FInsightsAnalyzer(FSessionMetadata& InMetadata, FFrameData& InFrameData,
		TMap<uint32, FCounterInfo>& InCounterInfoMap,
		TMap<uint32, TArray<FCounterSample>>& InCounterSamples,
		TraceAnalysisCore::FCounterProvider& InCounterProvider);

	// UE::Trace::IAnalyzer -- base interface documents semantics.
	virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
	virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override;

private:
	static constexpr uint16 RouteId_DiagSession2 = 0;
	static constexpr uint16 RouteId_BeginFrame = 1;
	static constexpr uint16 RouteId_StatsSpec = 2;
	static constexpr uint16 RouteId_StatsEventBatch = 3;
	static constexpr uint16 RouteId_StatsEventBatch2 = 4;

	void OnDiagnosticsSession2(const FOnEventContext& Context);
	void OnBeginFrame(const FOnEventContext& Context);
	void OnStatsSpec(const FOnEventContext& Context);
	void OnStatsEventBatch(const FOnEventContext& Context, bool bV2);

	FSessionMetadata& Metadata;
	FFrameData& FrameData;
	TMap<uint32, FCounterInfo>& CounterInfoMapRef;
	TMap<uint32, TArray<FCounterSample>>& CounterSamplesRef;
	TraceAnalysisCore::FCounterProvider& CounterProvider;

	static constexpr uint32 InvalidCounterId = ~0u;

	struct FStatSpec
	{
		FString Name;
		FString Group;
		bool bIsFloat = false;
		uint32 CounterId = InvalidCounterId;
	};

	struct FThreadState
	{
		uint64 LastCycle = 0;
	};

	TMap<uint32, FStatSpec> StatSpecs;          // keyed by StatId
	TMap<uint32, TSharedPtr<FThreadState>> ThreadStates;

	/** Gives Spec a counter id and registers the counter in the session; returns its session counter info. */
	FCounterInfo& RegisterCounter(FStatSpec& Spec);
	FThreadState& GetThreadState(uint32 ThreadId);
};
