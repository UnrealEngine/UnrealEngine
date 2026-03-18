// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraProvider.h"

namespace UE::NiagaraInsights
{
namespace Private
{
	thread_local TraceServices::FProviderLock::FThreadLocalState GProviderLockState;
	static FName ProviderName("NiagaraProvider");

	void ParseComponentName(FLifetimeEvent& Event, FStringView ComponentName)
	{
		const int32 Length = ComponentName.Len();
		int32 FoundIndex = INDEX_NONE;
		if (ComponentName.FindChar(',', FoundIndex) == false)
		{
			FoundIndex = Length;
		}

		Event.ComponentName = ComponentName.Mid(0, FoundIndex);
		Event.SystemName = ComponentName.Mid(FoundIndex + 1, FMath::Max(0, Length - FoundIndex - 1));
	}
}

FNiagaraProvider::FNiagaraProvider(TraceServices::IAnalysisSession& InSession)
	: Session(InSession)
{
}

void FNiagaraProvider::BeginRead() const
{
	ProviderLock.BeginRead(Private::GProviderLockState);
}

void FNiagaraProvider::EndRead() const
{
	ProviderLock.EndRead(Private::GProviderLockState);
}

void FNiagaraProvider::ReadAccessCheck() const
{
	ProviderLock.ReadAccessCheck(Private::GProviderLockState);
}

void FNiagaraProvider::BeginEdit() const 
{
	ProviderLock.BeginWrite(Private::GProviderLockState);
}

void FNiagaraProvider::EndEdit() const
{
	ProviderLock.EndWrite(Private::GProviderLockState);
}

void FNiagaraProvider::EditAccessCheck() const
{
	ProviderLock.WriteAccessCheck(Private::GProviderLockState);
}

FName FNiagaraProvider::GetProviderName()
{
	return Private::ProviderName;
}

void FNiagaraProvider::AddSystemPerformance_GT(double EventTime, FStringView SystemName, uint64 NumInstances, double TickGameThreadSeconds, double TickConcurrentSeconds, double FinalizeSeconds, double EndOfFrameSeconds, double ActivationSeconds, double WaitSeconds, uint64 MemoryBytes)
{
	TraceServices::FProviderEditScopeLock WriteLock(*this);

	//int32 iFrame = Algo::BinarySearchBy(PerformanceFrames, EventTime, &FPerformanceFrame::Time, FMath::IsNearlyEqual);
	if (PerformanceFrames_GT.Num() == 0 || !FMath::IsNearlyEqual(PerformanceFrames_GT.Last().Time, EventTime))
	{
		PerformanceFrames_GT.AddDefaulted_GetRef().Time = EventTime;
	}

	FSystemPerformanceFrame_GT::FSystemData& SystemData = PerformanceFrames_GT.Last().SystemData.AddDefaulted_GetRef();
	SystemData.SystemName = SystemName;
	SystemData.NumInstances = NumInstances;
	SystemData.TickGameThreadSeconds = TickGameThreadSeconds;
	SystemData.TickConcurrentSeconds = TickConcurrentSeconds;
	SystemData.FinalizeSeconds = FinalizeSeconds;
	SystemData.EndOfFrameSeconds = EndOfFrameSeconds;
	SystemData.ActivationSeconds = ActivationSeconds;
	SystemData.WaitSeconds = WaitSeconds;
	SystemData.MemoryBytes = MemoryBytes;
}

void FNiagaraProvider::AddSystemPerformance_RT(double EventTime, FStringView SystemName, uint64 NumInstances, double RenderUpdateSeconds, double GetDynamicMeshElementsSeconds, uint64 GpuNumInstances, uint64 GpuTotalMicroseconds)
{
	TraceServices::FProviderEditScopeLock WriteLock(*this);

	//int32 iFrame = Algo::BinarySearchBy(PerformanceFrames, EventTime, &FPerformanceFrame::Time, FMath::IsNearlyEqual);
	if (PerformanceFrames_RT.Num() == 0 || !FMath::IsNearlyEqual(PerformanceFrames_RT.Last().Time, EventTime))
	{
		PerformanceFrames_RT.AddDefaulted_GetRef().Time = EventTime;
	}

	FSystemPerformanceFrame_RT::FSystemData& SystemData = PerformanceFrames_RT.Last().SystemData.AddDefaulted_GetRef();
	SystemData.SystemName = SystemName;
	SystemData.NumInstances = NumInstances;
	SystemData.RenderUpdateSeconds = RenderUpdateSeconds;
	SystemData.GetDynamicMeshElementsSeconds = GetDynamicMeshElementsSeconds;
	SystemData.GpuNumInstances = GpuNumInstances;
	SystemData.GpuTotalMicroseconds = GpuTotalMicroseconds;
}

void FNiagaraProvider::EnumeratePerformance_GT(double StartTime, double EndTime, TFunction<void(const FSystemPerformanceFrame_GT&)> Evaluate) const
{
	TraceServices::FProviderReadScopeLock ReadLock(*this);

	for (const FSystemPerformanceFrame_GT& Frame : PerformanceFrames_GT)
	{
		if (Frame.Time > EndTime)
		{
			return;
		}
		if (Frame.Time < StartTime)
		{
			continue;
		}
		Evaluate(Frame);
	}
}

void FNiagaraProvider::EnumeratePerformance_RT(double StartTime, double EndTime, TFunction<void(const FSystemPerformanceFrame_RT&)> Evaluate) const
{
	TraceServices::FProviderReadScopeLock ReadLock(*this);

	for (const FSystemPerformanceFrame_RT& Frame : PerformanceFrames_RT)
	{
		if (Frame.Time > EndTime)
		{
			return;
		}
		if (Frame.Time < StartTime)
		{
			continue;
		}
		Evaluate(Frame);
	}
}

void FNiagaraProvider::AddComponentActivate(double EventTime, FStringView ComponentName, bool bReset, bool bIsScalabilityCull, bool bAwaitingActivationDueToNotReady)
{
	TraceServices::FProviderEditScopeLock WriteLock(*this);

	FLifetimeEvent& Event = LifetimeEvents.AddDefaulted_GetRef();
	Event.Time = EventTime;
	Private::ParseComponentName(Event, ComponentName);
	Event.Payload.Emplace<FLifetimeEvent::FActivate>(bReset, bIsScalabilityCull, bAwaitingActivationDueToNotReady);
}

void FNiagaraProvider::AddComponentDeactivate(double EventTime, FStringView ComponentName, bool bImmediate, bool bIsScalabilityCull)
{
	TraceServices::FProviderEditScopeLock WriteLock(*this);

	FLifetimeEvent& Event = LifetimeEvents.AddDefaulted_GetRef();
	Event.Time = EventTime;
	Private::ParseComponentName(Event, ComponentName);
	Event.Payload.Emplace<FLifetimeEvent::FDeactivate>(bImmediate, bIsScalabilityCull);
}

void FNiagaraProvider::AddComponentComplete(double EventTime, FStringView ComponentName, bool bExternalCompletion)
{
	TraceServices::FProviderEditScopeLock WriteLock(*this);

	FLifetimeEvent& Event = LifetimeEvents.AddDefaulted_GetRef();
	Event.Time = EventTime;
	Private::ParseComponentName(Event, ComponentName);
	Event.Payload.Emplace<FLifetimeEvent::FComplete>(bExternalCompletion);
}

void FNiagaraProvider::EnumerateComponentEvent(double StartTime, double EndTime, TFunction<void(const FLifetimeEvent&)> Evaluate) const
{
	TraceServices::FProviderReadScopeLock ReadLock(*this);

	for (const FLifetimeEvent& Event : LifetimeEvents)
	{
		if (Event.Time > EndTime)
		{
			return;
		}
		if (Event.Time < StartTime)
		{
			continue;
		}
		Evaluate(Event);
	}
}

} //namespace UE::NiagaraInsights
