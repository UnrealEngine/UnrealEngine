// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameplayTaskPoolSubsystem.h"
#include "GameplayTask.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayTaskPoolSubsystem)

UGameplayTask* UGameplayTaskPoolSubsystem::AcquireTask(const UClass& Class)
{
	// Simulated tasks are replicated subobjects: recycling one would reuse its network identity, so hand out a regular task
	if (!ensureMsgf(!CastChecked<UGameplayTask>(Class.GetDefaultObject())->IsSimulatedTask(), TEXT("%s is a simulated task and can't be pooled"), *Class.GetName()))
	{
		return NewObject<UGameplayTask>(GetTransientPackage(), &Class);
	}

	PromotePendingTasks();

	if (FGameplayTaskPoolList* FreeList = FreeTasks.Find(const_cast<UClass*>(&Class)))
	{
		while (!FreeList->Tasks.IsEmpty())
		{
			// Free tasks can still be marked as garbage externally
			UGameplayTask* Task = FreeList->Tasks.Pop(EAllowShrinking::No);
			if (IsValid(Task))
			{
				return Task;
			}
		}
	}

	return NewObject<UGameplayTask>(this, &Class);
}

uint32 UGameplayTaskPoolSubsystem::GetTaskGeneration(const UGameplayTask& Task)
{
	const UGameplayTaskPoolSubsystem* TaskPool = Cast<UGameplayTaskPoolSubsystem>(Task.GetOuter());
	const uint32* Generation = TaskPool ? TaskPool->TaskGenerations.Find(&Task) : nullptr;
	return Generation ? *Generation : 0;
}

bool UGameplayTaskPoolSubsystem::ReleaseTask(UGameplayTask& Task)
{
	// A repeated OnDestroy must not pool the task twice, which would hand it out to two owners
	if (!ensureMsgf(!PendingTasks.Contains(&Task), TEXT("%s released twice"), *Task.GetName()))
	{
		return true;
	}

	// Invalidates every TGameplayTaskHandle to it, like the garbage marking an unpooled task gets
	++TaskGenerations.FindOrAdd(&Task);

	// Tasks still handed out at world teardown can end after the free lists are gone
	if (bDeinitialized)
	{
		return false;
	}

	// A garbage task would have its timers skipped, a pooled one stays valid: clear them here since the task's own
	// cleanup may not reach the timer manager (e.g. AITask_MoveTo with an already destroyed controller)
	GetWorldRef().GetTimerManager().ClearAllTimersForObject(&Task);

	PromotePendingTasks();

	// Released from the base OnDestroy, before overrides finish their cleanup: callbacks fired there (delegates, blackboard
	// observers, ...) could otherwise re-acquire the task while it's still being torn down.
	PendingTasks.Add(&Task);
	PendingFrame = GFrameCounter;

	// Promote on the next tick even if nothing acquires or releases by then, so the reset drops the previous owner's references
	SchedulePromotion();
	return true;
}

void UGameplayTaskPoolSubsystem::SchedulePromotion()
{
	FTimerManager& TimerManager = GetWorldRef().GetTimerManager();
	if (!TimerManager.TimerExists(PromotionTimerHandle))
	{
		PromotionTimerHandle = TimerManager.SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &UGameplayTaskPoolSubsystem::OnPromotionTimer));
	}
}

void UGameplayTaskPoolSubsystem::OnPromotionTimer()
{
	PromotionTimerHandle.Invalidate();

	// Armed before the timer manager ticks, SetTimerForNextTick fires later in the same frame (TimerManager.GuaranteeEngineTickDelay=0).
	// Re-armed from inside the timer tick, it waits for the next one.
	if (PendingFrame == GFrameCounter)
	{
		SchedulePromotion();
		return;
	}

	PromotePendingTasks();
}

void UGameplayTaskPoolSubsystem::PromotePendingTasks()
{
	if (PendingFrame == GFrameCounter)
	{
		return;
	}

	FTimerManager& TimerManager = GetWorldRef().GetTimerManager();
	for (UGameplayTask* Task : PendingTasks)
	{
		if (IsValid(Task) && Task->IsFinished())
		{
			// Catches timers armed during the rest of the teardown, after ReleaseTask's clear, which the task's own reset
			// can skip (no valid OwnerController) and would otherwise fire under the next owner
			TimerManager.ClearAllTimersForObject(Task);
			Task->ResetForReuse();
			FreeTasks.FindOrAdd(Task->GetClass()).Tasks.Add(Task);
		}
	}
	PendingTasks.Reset();
}

void UGameplayTaskPoolSubsystem::Deinitialize()
{
	bDeinitialized = true;
	PendingTasks.Empty();
	FreeTasks.Empty();
	Super::Deinitialize();
}

bool UGameplayTaskPoolSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}
