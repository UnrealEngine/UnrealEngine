// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectKey.h"
#include "Subsystems/WorldSubsystem.h"
#include "Engine/TimerHandle.h"
#include "Templates/Requires.h"
#include "GameplayTaskPoolSubsystem.generated.h"

class UGameplayTask;

USTRUCT()
struct FGameplayTaskPoolList
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<TObjectPtr<UGameplayTask>> Tasks;
};

/** Per-world free lists of pooled gameplay tasks, recycled instead of allocating a new UObject per activation. */
UCLASS(MinimalAPI)
class UGameplayTaskPoolSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Returns a recycled task of exactly Class (already ResetForReuse) or a new pooled one, outered to this subsystem.
	 *	The caller initializes it like a new task. The task comes back here from its OnDestroy: reference it through
	 *	TGameplayTaskHandle, which nulls itself at that point like a weak pointer to an unpooled task would.
	 *	Class must override ResetForReuse for all its state and can't be a simulated task. */
	GAMEPLAYTASKS_API UGameplayTask* AcquireTask(const UClass& Class);

	/** Bumped each time the pool takes Task back, see TGameplayTaskHandle. Always 0 for an unpooled task. */
	static GAMEPLAYTASKS_API uint32 GetTaskGeneration(const UGameplayTask& Task);

	virtual void Deinitialize() override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	friend UGameplayTask;

	/** Called by UGameplayTask::OnDestroy for a task handed out by AcquireTask. Returns false once deinitialized: the task must be marked as garbage instead. */
	bool ReleaseTask(UGameplayTask& Task);

	/** Resets the tasks released on previous frames and moves them to the free lists. Scheduled for the next tick by ReleaseTask. */
	void PromotePendingTasks();

	void SchedulePromotion();
	void OnPromotionTimer();

	/** Tasks released this frame, see ReleaseTask */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UGameplayTask>> PendingTasks;

	UPROPERTY(Transient)
	TMap<TObjectPtr<UClass>, FGameplayTaskPoolList> FreeTasks;

	TMap<TObjectKey<UGameplayTask>, uint32> TaskGenerations;

	FTimerHandle PromotionTimerHandle;

	uint64 PendingFrame = 0;

	bool bDeinitialized = false;
};

/** Reference to a gameplay task that nulls itself once the task ends: unpooled tasks are marked as garbage, pooled ones get a new
 *	generation when the pool takes them back. Use it instead of TWeakObjectPtr wherever a task may come from the pool, which would
 *	otherwise keep pointing at the task after it's recycled for another owner. */
template <class T UE_REQUIRES(std::is_base_of_v<UGameplayTask, T>)>
class TGameplayTaskHandle
{
public:
	TGameplayTaskHandle() = default;
	explicit TGameplayTaskHandle(T* InTask) { *this = InTask; }

	TGameplayTaskHandle& operator=(T* InTask)
	{
		Task = InTask;
		Generation = InTask ? UGameplayTaskPoolSubsystem::GetTaskGeneration(*InTask) : 0;
		return *this;
	}

	T* Get() const
	{
		T* Ptr = Task.Get();
		return (Ptr && UGameplayTaskPoolSubsystem::GetTaskGeneration(*Ptr) == Generation) ? Ptr : nullptr;
	}

	bool IsValid() const { return Get() != nullptr; }
	void Reset() { *this = nullptr; }

	bool operator==(const T* Other) const { return Get() == Other; }

private:
	TWeakObjectPtr<T> Task;
	uint32 Generation = 0;
};
