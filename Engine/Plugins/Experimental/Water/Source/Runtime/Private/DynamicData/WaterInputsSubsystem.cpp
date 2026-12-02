// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaterInputsSubsystem.h"

#include "RenderingThread.h"
#include "SceneInterface.h"
#include "WaterSceneExtension.h"
#include "Engine/World.h"
#include "Inputs/IWaterInput.h"
#include "Inputs/WaterInputProxy.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "UObject/WeakObjectPtrTemplates.h"

void UWaterInputsSubsystem::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(Inputs.GetAllocatedSize() + NotReadyInputs.GetAllocatedSize() + RegistrationIds.GetAllocatedSize()
		+ DirtyInputs.GetAllocatedSize() + PublishedInputIds.GetAllocatedSize());
}

void UWaterInputsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	bAcceptingRegistrations = true;
}

void UWaterInputsSubsystem::Deinitialize()
{
	bAcceptingRegistrations = false;
	UnregisterAllWaterInputs();
	Super::Deinitialize();
}

void UWaterInputsSubsystem::Tick(float DeltaTime)
{
	check(IsInGameThread());
	for (int32 Index = NotReadyInputs.Num() - 1; Index >= 0; --Index)
	{
		const IWaterInput* Input = Cast<IWaterInput>(NotReadyInputs[Index]);
		if (!Input)
		{
			NotReadyInputs.RemoveAtSwap(Index);
			continue;
		}

		if (Input->IsReady())
		{
			if (ensure(!Inputs.Contains(NotReadyInputs[Index])))
			{
				Inputs.Add(NotReadyInputs[Index]);
				DirtyRenderState(NotReadyInputs[Index]);
			}

			NotReadyInputs.RemoveAtSwap(Index);
		}
	}
}

FWaterInputHandle UWaterInputsSubsystem::RegisterWaterInput(const UObject* InInput)
{
	check(IsInGameThread());
	if (!bAcceptingRegistrations)
	{
		return nullptr;
	}

	const IWaterInput* WaterInput = Cast<IWaterInput>(InInput);
	if (!ensure(WaterInput))
	{
		return nullptr;
	}

	if (WaterInput->IsReady())
	{
		NotReadyInputs.Remove(InInput);

		if (!Inputs.Contains(InInput))
		{
			Inputs.Add(InInput);
		}
	}
	else
	{
		Inputs.Remove(InInput);

		NotReadyInputs.AddUnique(InInput);
	}

	const uint64 RegistrationId = NextRegistrationId++;
	check(RegistrationId != 0);

	const FObjectKey InputKey(InInput);
	if (const uint64* PreviousId = RegistrationIds.Find(InputKey))
	{
		QueueInputProxyUpdate(*PreviousId, nullptr);
	}

	RegistrationIds.Add(InputKey, RegistrationId);
	DirtyRenderState(InInput);

	return FWaterInputHandle(new FWaterInputRegistration(FWaterInputRegistration::EReleaseThread::Game, [WeakThis = TWeakObjectPtr<UWaterInputsSubsystem>(this), InputKey, RegistrationId]()
	{
		if (UWaterInputsSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->UnregisterWaterInput(InputKey, RegistrationId);
		}
	}));
}

void UWaterInputsSubsystem::UnregisterWaterInput(FObjectKey InputKey, uint64 RegistrationId)
{
	check(IsInGameThread());
	const uint64* CurrentId = RegistrationIds.Find(InputKey);
	if (!CurrentId || *CurrentId != RegistrationId)
	{
		return;
	}

	RegistrationIds.Remove(InputKey);
	DirtyInputs.Remove(InputKey);
	QueueInputProxyUpdate(RegistrationId, nullptr);

	const auto MatchesInput = [InputKey](const TObjectPtr<const UObject>& Input) { return !Input || FObjectKey(Input.Get()) == InputKey; };
	NotReadyInputs.RemoveAll(MatchesInput);
	Inputs.RemoveAll(MatchesInput);
}

void UWaterInputsSubsystem::UnregisterAllWaterInputs()
{
	check(IsInGameThread());
	const TArray<uint64> PublishedIds = PublishedInputIds.Array();
	for (uint64 Id : PublishedIds)
	{
		QueueInputProxyUpdate(Id, nullptr);
	}

	RegistrationIds.Reset();
	DirtyInputs.Reset();
	NotReadyInputs.Empty();

	if (!Inputs.IsEmpty())
	{
		Inputs.Empty();

		DirtyRenderState();
	}
}

void UWaterInputsSubsystem::DirtyRenderState(const UObject* Input)
{
	check(IsInGameThread());
	if (Input && RegistrationIds.Contains(FObjectKey(Input)))
	{
		DirtyInputs.Add(FObjectKey(Input));
	}
}

void UWaterInputsSubsystem::QueueInputProxyUpdate(uint64 RegistrationId, TUniquePtr<FWaterInputProxy> Proxy)
{
	check(IsInGameThread());
	if (!Proxy && !PublishedInputIds.Remove(RegistrationId))
	{
		return;
	}

	FSceneInterface* Scene = GetWorld() ? GetWorld()->Scene : nullptr;
	if (!Scene)
	{
		return;
	}

	if (Proxy)
	{
		PublishedInputIds.Add(RegistrationId);
	}

	ENQUEUE_RENDER_COMMAND(UpdateWaterInputProxy)([Scene, RegistrationId, Proxy = MoveTemp(Proxy)](FRHICommandListImmediate&) mutable
	{
		if (FWaterSceneExtension* Extension = FWaterSceneExtension::Get(Scene))
		{
			Extension->SetWaterInputProxy_RenderThread(RegistrationId, MoveTemp(Proxy));
		}
	});
}

void UWaterInputsSubsystem::UpdateRenderState(bool bEnabled)
{
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(WaterInputPublication);

	if (!bEnabled)
	{
		if (bRenderProxiesEnabled)
		{
			const TArray<uint64> PublishedIds = PublishedInputIds.Array();
			for (uint64 Id : PublishedIds)
			{
				QueueInputProxyUpdate(Id, nullptr);
			}
		}

		bRenderProxiesEnabled = false;
		bAllInputsDirty = true;
		return;
	}

	if (!GetWorld() || !GetWorld()->Scene)
	{
		return;
	}

	bAllInputsDirty |= !bRenderProxiesEnabled;
	bRenderProxiesEnabled = true;

	if (bAllInputsDirty)
	{
		for (const TPair<FObjectKey, uint64>& Registration : RegistrationIds)
		{
			DirtyInputs.Add(Registration.Key);
		}
	}

	TArray<FObjectKey> PendingInputs = DirtyInputs.Array();
	// Match component registration order when several equal-priority inputs become ready together.
	PendingInputs.Sort([this](const FObjectKey& A, const FObjectKey& B) { return RegistrationIds.FindChecked(A) < RegistrationIds.FindChecked(B); });
	DirtyInputs.Reset();
	bAllInputsDirty = false;

	for (FObjectKey Key : PendingInputs)
	{
		const uint64* CurrentId = RegistrationIds.Find(Key);
		if (!CurrentId)
		{
			continue;
		}

		const uint64 RegistrationId = *CurrentId;
		const UObject* InputObject = Key.ResolveObjectPtr();
		const IWaterInput* Input = Cast<IWaterInput>(InputObject);
		const bool bReady = Input && Input->IsReady();
		if (bReady)
		{
			NotReadyInputs.Remove(InputObject);
			Inputs.AddUnique(InputObject);
		}
		else if (InputObject)
		{
			Inputs.Remove(InputObject);
			NotReadyInputs.AddUnique(InputObject);
		}

		TUniquePtr<FWaterInputProxy> Proxy(bReady ? Input->CreateWaterInputProxy() : nullptr);

		// Input callbacks may unregister or replace a component while constructing its proxy.
		CurrentId = RegistrationIds.Find(Key);
		if (CurrentId && *CurrentId == RegistrationId)
		{
			QueueInputProxyUpdate(RegistrationId, MoveTemp(Proxy));
		}
	}
}
