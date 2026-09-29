// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoverSimulation.h"

#include "LayeredMoveBase.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "MoveLibrary/RollbackBlackboardWrappers.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "MoverLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverSimulation)

UMoverSimulation::UMoverSimulation()
{
	Blackboard = CreateDefaultSubobject<UMoverBlackboard>(TEXT("MoverSimulationBlackboard"));
	RollbackBlackboard = CreateDefaultSubobject<URollbackBlackboard>(TEXT("MoverSimulationRollbackBlackboard"));

	// TODO: this should be set up depending on whether the simulation is real or purely for prediction 
	RollbackBlackboardSimWrapper = FRollbackBlackboardSimWrapper(*RollbackBlackboard, /*bIsPredictive*/ false);
}

void UMoverSimulation::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UMoverSimulation* This = CastChecked<UMoverSimulation>(InThis);

	{
		// Write lock: the collector may null out references, and this must not overlap ProcessPendingRegistrations.
		// Simulation-thread readers don't take the lock, so they must tolerate null entries.
		UE::TRWScopeLock Lock(This->RegistrationLock, SLT_Write);

		Collector.AddReferencedObjects(This->RegisteredMoves, This);

		for (FPendingMoveRegistration& PendingRegistration : This->PendingMoveRegistrations)
		{
			Collector.AddReferencedObject(PendingRegistration.MoveLogicObject, This);
			Collector.AddReferencedObject(PendingRegistration.MoveLogicClass, This);
		}
	}

	Super::AddReferencedObjects(InThis, Collector);
}

const UMoverBlackboard* UMoverSimulation::GetBlackboard() const
{
	return Blackboard;
}

UMoverBlackboard* UMoverSimulation::GetBlackboard_Mutable()
{
	return Blackboard;
}

FRollbackBlackboardSimWrapper UMoverSimulation::GetRollbackBlackboardSimWrapper() const
{
	return RollbackBlackboardSimWrapper;
}

FRollbackBlackboardSimWrapper UMoverSimulation::GetRollbackBlackboardPredictionWrapper() const
{
	return FRollbackBlackboardSimWrapper(*RollbackBlackboard, /*bIsPredictive*/ true);
}

bool UMoverSimulation::CanReconcile() const
{
	return IsActive();
}

void UMoverSimulation::SimulationTick(const FMoverTimeStep& TimeStep, const FMoverTickStartData& StartData, FMoverTickEndData& EndData)
{
	ProcessPendingRegistrations();
	DoSimulationTick(TimeStep, StartData, EndData);
}

void UMoverSimulation::ProcessPendingRegistrations()
{
	UE::TRWScopeLock Lock(RegistrationLock, SLT_Write);

	if (PendingMoveRegistrations.IsEmpty())
	{
		return;
	}

	// Null entries are logic that GC has cleared, so prune them while we're here.
	RegisteredMoves.RemoveAll([](const TObjectPtr<ULayeredMoveLogic>& RegisteredMove)
		{
			return RegisteredMove == nullptr;
		});

	for (const FPendingMoveRegistration& PendingRegistration : PendingMoveRegistrations)
	{
		const UClass* PendingClass = PendingRegistration.MoveLogicClass.Get();
		auto IsPendingClass = [PendingClass](const TObjectPtr<ULayeredMoveLogic>& RegisteredMove)
			{
				return RegisteredMove->GetClass() == PendingClass;
			};

		if (PendingRegistration.bIsRegistration)
		{
			if (!PendingRegistration.MoveLogicObject)
			{
				UE_LOGF(LogMover, Warning, "%ls: layered move logic %ls was destroyed before its registration was processed. The registration is ignored.",
					*GetNameSafe(GetOuter()),
					*GetNameSafe(PendingClass));

				continue;
			}

			// Keep the existing logic: active moves and sync state history may already point at it.
			if (RegisteredMoves.ContainsByPredicate(IsPendingClass))
			{
				UE_LOGF(LogMover, Warning, "%ls: layered move logic %ls was registered while logic of that class was already registered. The duplicate registration is ignored.",
					*GetNameSafe(GetOuter()),
					*GetNameSafe(PendingClass));

				continue;
			}

			RegisteredMoves.Add(PendingRegistration.MoveLogicObject);
		}
		else
		{
			// TODO: Logic removed here is no longer referenced by the simulation, and can be garbage collected while
			// FLayeredMoveInstances in sync state history still point at it. A resim over that history would then use
			// a destroyed object. Retired logic should be kept alive until no retained history can reference it.
			RegisteredMoves.RemoveAll(IsPendingClass);
		}
	}

	PendingMoveRegistrations.Reset();
}

// -----------------------------------------------------------------------------
// Simulation-level locked queue implementations
// -----------------------------------------------------------------------------

void UMoverSimulation::QueueLayeredMove(const FScheduledLayeredMove& Move)
{
	UE::TRWScopeLock Lock(SimQueueLock, SLT_Write);
	QueuedLayeredMoves.Add(Move);
}

void UMoverSimulation::QueueInstantMovementEffect(const FScheduledInstantMovementEffect& Effect)
{
	UE::TRWScopeLock Lock(SimQueueLock, SLT_Write);
	QueuedInstantMovementEffects.Add(Effect);
}

void UMoverSimulation::QueueLayeredMoveInstance(TSharedPtr<FLayeredMoveInstance> MoveInstance)
{
	UE::TRWScopeLock Lock(SimQueueLock, SLT_Write);
	QueuedLayeredMoveInstances.Add(MoveInstance);
}

TArray<FScheduledLayeredMove> UMoverSimulation::ConsumeQueuedLayeredMoves()
{
	UE::TRWScopeLock Lock(SimQueueLock, SLT_Write);
	return MoveTemp(QueuedLayeredMoves);
}

TArray<FScheduledInstantMovementEffect> UMoverSimulation::ConsumeQueuedInstantMovementEffects()
{
	UE::TRWScopeLock Lock(SimQueueLock, SLT_Write);
	return MoveTemp(QueuedInstantMovementEffects);
}

TArray<TSharedPtr<FLayeredMoveInstance>> UMoverSimulation::ConsumeQueuedLayeredMoveInstances()
{
	UE::TRWScopeLock Lock(SimQueueLock, SLT_Write);
	return MoveTemp(QueuedLayeredMoveInstances);
}

// -----------------------------------------------------------------------------
// Layered move logic registry
// -----------------------------------------------------------------------------

void UMoverSimulation::RegisterMoveLogicObject(ULayeredMoveLogic* MoveLogicObject)
{
	if (!ensure(MoveLogicObject))
	{
		return;
	}

	UE::TRWScopeLock Lock(RegistrationLock, SLT_Write);
	PendingMoveRegistrations.Add({ MoveLogicObject, MoveLogicObject->GetClass(), /*bIsRegistration*/ true });
}

void UMoverSimulation::UnregisterMoveLogicClass(TSubclassOf<ULayeredMoveLogic> MoveLogicClass)
{
	if (!MoveLogicClass)
	{
		return;
	}

	UE::TRWScopeLock Lock(RegistrationLock, SLT_Write);
	PendingMoveRegistrations.Add({ nullptr, MoveLogicClass.Get(), /*bIsRegistration*/ false });
}

bool UMoverSimulation::IsMoveLogicClassRegistered(TSubclassOf<ULayeredMoveLogic> MoveLogicClass) const
{
	UE::TRWScopeLock Lock(RegistrationLock, SLT_ReadOnly);
	return FindRegisteredObjectOfExactClass(MoveLogicClass) != nullptr;
}

const ULayeredMoveLogic* UMoverSimulation::FindRegisteredMoveLogicObject(TSubclassOf<ULayeredMoveLogic> RequestedClass) const
{
	if (!RequestedClass)
	{
		return nullptr;
	}

	UE::TRWScopeLock Lock(RegistrationLock, SLT_ReadOnly);

	// Registered logic keeps its place unless a staged change replaces it.
	for (const TObjectPtr<ULayeredMoveLogic>& RegisteredMove : RegisteredMoves)
	{
		if (RegisteredMove
			&& RegisteredMove->GetClass()->IsChildOf(RequestedClass)
			&& FindRegisteredObjectOfExactClass(RegisteredMove->GetClass()) == RegisteredMove)
		{
			return RegisteredMove;
		}
	}

	// Then staged registrations that take effect, in the order they were made.
	for (const FPendingMoveRegistration& PendingRegistration : PendingMoveRegistrations)
	{
		const UClass* PendingClass = PendingRegistration.MoveLogicClass.Get();
		if (PendingRegistration.bIsRegistration
			&& PendingRegistration.MoveLogicObject
			&& PendingClass->IsChildOf(RequestedClass)
			&& FindRegisteredObjectOfExactClass(PendingClass) == PendingRegistration.MoveLogicObject)
		{
			return PendingRegistration.MoveLogicObject;
		}
	}

	return nullptr;
}

ULayeredMoveLogic* UMoverSimulation::FindRegisteredObjectOfExactClass(const UClass* MoveLogicClass) const
{
	ULayeredMoveLogic* RegisteredObject = nullptr;
	for (const TObjectPtr<ULayeredMoveLogic>& RegisteredMove : RegisteredMoves)
	{
		if (RegisteredMove && (RegisteredMove->GetClass() == MoveLogicClass))
		{
			RegisteredObject = RegisteredMove;
			break;
		}
	}

	// Apply staged changes the same way ProcessPendingRegistrations will: a duplicate registration is ignored, as is one
	// whose object was destroyed, and an unregistration removes whatever is registered.
	for (const FPendingMoveRegistration& PendingRegistration : PendingMoveRegistrations)
	{
		if (PendingRegistration.MoveLogicClass.Get() != MoveLogicClass)
		{
			continue;
		}

		if (PendingRegistration.bIsRegistration)
		{
			if (!RegisteredObject)
			{
				RegisteredObject = PendingRegistration.MoveLogicObject;
			}
		}
		else
		{
			RegisteredObject = nullptr;
		}
	}

	return RegisteredObject;
}

TArray<TSubclassOf<ULayeredMoveLogic>> UMoverSimulation::GetRegisteredMoveLogicClasses() const
{
	UE::TRWScopeLock Lock(RegistrationLock, SLT_ReadOnly);

	TArray<TSubclassOf<ULayeredMoveLogic>> RegisteredClasses;
	CollectRegisteredMoveLogicClasses(RegisteredClasses);
	return RegisteredClasses;
}

void UMoverSimulation::ReadRegisteredMoveLogicObjects(TFunctionRef<void(const TArray<TObjectPtr<ULayeredMoveLogic>>&)> Func) const
{
	UE::TRWScopeLock Lock(RegistrationLock, SLT_ReadOnly);
	Func(RegisteredMoves);
}

TArray<TObjectPtr<ULayeredMoveLogic>> UMoverSimulation::CopyRegisteredMoveLogicObjects() const
{
	UE::TRWScopeLock Lock(RegistrationLock, SLT_ReadOnly);

	TArray<TObjectPtr<ULayeredMoveLogic>> RegisteredObjects;
	CollectRegisteredMoveLogicObjects(RegisteredObjects);
	return RegisteredObjects;
}

void UMoverSimulation::CollectRegisteredMoveLogicObjects(TArray<TObjectPtr<ULayeredMoveLogic>>& OutMoveLogicObjects) const
{
	OutMoveLogicObjects.Reset();

	for (const TObjectPtr<ULayeredMoveLogic>& RegisteredMove : RegisteredMoves)
	{
		if (RegisteredMove)
		{
			OutMoveLogicObjects.Add(RegisteredMove);
		}
	}

	// Apply staged changes the same way ProcessPendingRegistrations will: duplicates are ignored, removals take effect in order.
	for (const FPendingMoveRegistration& PendingRegistration : PendingMoveRegistrations)
	{
		const UClass* PendingClass = PendingRegistration.MoveLogicClass.Get();
		const int32 ExistingIndex = OutMoveLogicObjects.IndexOfByPredicate([PendingClass](const TObjectPtr<ULayeredMoveLogic>& MoveLogicObject)
			{
				return MoveLogicObject->GetClass() == PendingClass;
			});

		if (PendingRegistration.bIsRegistration)
		{
			if (PendingRegistration.MoveLogicObject && ExistingIndex == INDEX_NONE)
			{
				OutMoveLogicObjects.Add(PendingRegistration.MoveLogicObject);
			}
		}
		else if (ExistingIndex != INDEX_NONE)
		{
			OutMoveLogicObjects.RemoveAt(ExistingIndex);
		}
	}
}

void UMoverSimulation::CollectRegisteredMoveLogicClasses(TArray<TSubclassOf<ULayeredMoveLogic>>& OutMoveLogicClasses) const
{
	TArray<TObjectPtr<ULayeredMoveLogic>> RegisteredObjects;
	CollectRegisteredMoveLogicObjects(RegisteredObjects);

	OutMoveLogicClasses.Reset(RegisteredObjects.Num());
	for (const TObjectPtr<ULayeredMoveLogic>& MoveLogicObject : RegisteredObjects)
	{
		OutMoveLogicClasses.Add(MoveLogicObject->GetClass());
	}
}

// -----------------------------------------------------------------------------
// Simulation event system
// -----------------------------------------------------------------------------

void UMoverSimulation::AddEvent(TSharedPtr<FMoverSimulationEventData> Event)
{
	SimEvents.Add(Event);
	if (const FMoverSimulationEventData* EventData = Event.Get())
	{
		ProcessSimulationEvent(*EventData);
	}
}

const TArray<TSharedPtr<FMoverSimulationEventData>>& UMoverSimulation::GetEvents() const
{
	return SimEvents;
}

TArray<TSharedPtr<FMoverSimulationEventData>> UMoverSimulation::ConsumeEvents()
{
	// Moving the array leaves SimEvents empty, draining the accumulator for the next tick.
	return MoveTemp(SimEvents);
}

