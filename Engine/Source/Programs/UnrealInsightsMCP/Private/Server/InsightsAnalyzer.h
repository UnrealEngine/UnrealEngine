// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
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
	/** Writes the samples of the Stats-channel counters, which are known only once every op is in. */
	virtual void OnAnalysisEnd() override;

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

	/** One op of a Stats batch. */
	struct FStatOp
	{
		double Time = 0.0;
		union
		{
			int64 IntValue = 0;  // an integer op's value or amount: Increment +1, Decrement -1
			double DoubleValue;  // a float op's value or amount
		};
		bool bIsSet = false;     // Set replaces the value; Increment, Decrement and Add change it
		bool bIsFloat = false;   // the op carries DoubleValue, not IntValue
	};

	struct FStatSpec
	{
		FString Name;
		FString Group;
		bool bIsFloat = false;
		/** The runtime clears the stat every frame (ShouldClearEveryFrame): its value goes back to 0 at each game frame. */
		bool bIsResetEveryFrame = false;
		uint32 CounterId = InvalidCounterId;
		/**
		 * The stat's ops, in the order their batches came, until the end of the analysis. A thread sends its ops when
		 * its buffer fills (StatsTrace.cpp), so a batch can come after game frames that started after its ops, and
		 * after later ops of other threads.
		 */
		TArray<FStatOp> Ops;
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

	/**
	 * Writes the samples of Spec's counter from its ops, in time order, as Insights computes a Stats counter, and
	 * empties its ops. GameFrameStarts: the game frames' start times, in time order.
	 */
	void WriteStatSamples(FStatSpec& Spec, TConstArrayView<double> GameFrameStarts);
};
