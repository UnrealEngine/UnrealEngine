// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Common/ProviderLock.h"
#include "InsightsCore/Common/SimpleRtti.h"
#include "Model/IntervalTimeline.h"
#include "Trace/Analyzer.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace TraceServices { class IAnalysisSession; }

namespace UE::NiagaraInsights
{
struct FSystemPerformanceFrame_GT
{
	struct FSystemData
	{
		FString SystemName;
		uint64 NumInstances = 0;
		double TickGameThreadSeconds = 0.0;
		double TickConcurrentSeconds = 0.0;
		double FinalizeSeconds = 0.0;
		double EndOfFrameSeconds = 0.0;
		double ActivationSeconds = 0.0;
		double WaitSeconds = 0.0;
		uint64 MemoryBytes = 0.0;
	};

	double Time = 0.0;
	TArray<FSystemData> SystemData;
};

struct FSystemPerformanceFrame_RT
{
	struct FSystemData
	{
		FString SystemName;
		uint64 NumInstances = 0;
		double RenderUpdateSeconds = 0.0;
		double GetDynamicMeshElementsSeconds = 0.0;

		uint64 GpuNumInstances = 0;
		uint64 GpuTotalMicroseconds = 0;
	};

	double Time = 0.0;
	TArray<FSystemData> SystemData;
};

struct FLifetimeEvent
{
	struct FActivate
	{
		bool bReset = false;
		bool bIsScalabilityCull = false;
		bool bAwaitingActivationDueToNotReady = false;
	};
	struct FDeactivate
	{
		bool bImmediate = false;
		bool bIsScalabilityCull = false;
	};
	struct FComplete
	{
		bool bExternalCompletion = false;
	};

	double Time = 0.0;
	FString ComponentName;
	FString SystemName;
	TVariant<FActivate, FDeactivate, FComplete> Payload;
};

class FNiagaraProvider : public TraceServices::IProvider, public TraceServices::IEditableProvider
{
public:
	explicit FNiagaraProvider(TraceServices::IAnalysisSession& InSession);

	// Begin: TraceServices::IProvider Impl
	virtual void BeginRead() const override;
	virtual void EndRead() const override;
	virtual void ReadAccessCheck() const override;
	// End: TraceServices::IProvider Impl

	// Begin: TraceServices::IEditableProvider Impl
	virtual void BeginEdit() const override;
	virtual void EndEdit() const override;
	virtual void EditAccessCheck() const override;
	// End: TraceServices::IEditableProvider Impl

	static FName GetProviderName();

	// Add system performance data for the game thread
	void AddSystemPerformance_GT(double EventTime, FStringView SystemName, uint64 NumInstances, double TickGameThreadSeconds, double TickConcurrentSeconds, double FinalizeSeconds, double EndOfFrameSeconds, double ActivationSeconds, double WaitSeconds, uint64 MemoryBytes);
	// Add system performnace data for the render thread
	void AddSystemPerformance_RT(double EventTime, FStringView SystemName, uint64 NumInstances, double RenderUpdateSeconds, double GetDynamicMeshElementsSeconds, uint64 GpuNumInstances, uint64 GpuTotalMicroseconds);

	// Enumerate a range of game thread frames
	void EnumeratePerformance_GT(double StartTime, double EndTime, TFunction<void(const FSystemPerformanceFrame_GT&)> Evaluate) const;
	// Enumerate a range of render thread frames
	void EnumeratePerformance_RT(double StartTime, double EndTime, TFunction<void(const FSystemPerformanceFrame_RT&)> Evaluate) const;

	void AddComponentActivate(double EventTime, FStringView ComponentName, bool bReset, bool bIsScalabilityCull, bool bAwaitingActivationDueToNotReady);
	void AddComponentDeactivate(double EventTime, FStringView ComponentName, bool bImmediate, bool bIsScalabilityCull);
	void AddComponentComplete(double EventTime, FStringView ComponentName, bool bExternalCompletion);

	void EnumerateComponentEvent(double StartTime, double EndTime, TFunction<void(const FLifetimeEvent&)> Evaluate) const;

private:
	mutable TraceServices::FProviderLock	ProviderLock;

	TraceServices::IAnalysisSession&		Session;

	TArray<FSystemPerformanceFrame_GT>		PerformanceFrames_GT;
	TArray<FSystemPerformanceFrame_RT>		PerformanceFrames_RT;

	TArray<FLifetimeEvent>					LifetimeEvents;
};

} //namespace UE::NiagaraInsights
