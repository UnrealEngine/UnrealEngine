// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ExecutionPhase.h"
#include "Entity.h"
#include "Subsystems/WorldSubsystem.h"
#include "TickEvents.h"

#include "ExecutionEngine.generated.h"

#define UE_API ENTITY_API

class UWorldExecutionSubsystem;

USTRUCT()
struct FWorldExecutionPhase : public FTickFunction
{
	GENERATED_BODY()

	UE_API FWorldExecutionPhase();

protected:
	UE_API virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
	UE_API void ExecuteDelegate(float DeltaTime);

	UE_API virtual FString DiagnosticMessage() override;
	UE_API virtual FName DiagnosticContext(bool bDetailed) override;

	friend class UWorldExecutionSubsystem;

public:
	
	FString PhaseName;
	FExecutionPhase* ExecutionPhase = nullptr;
	FUpdateConnector ContinuationConnector;
	// Used for gettting called other moments than tick functions
	FDelegateHandle DelegateHandle; 
};

// It is unsafe to copy FTickFunctions and any subclasses of FTickFunction should specify the type trait WithCopy = false
template<>
struct TStructOpsTypeTraits<FWorldExecutionPhase> : public TStructOpsTypeTraitsBase2<FWorldExecutionPhase>
{
	enum
	{
		WithCopy = false
	};
};

UCLASS(MinimalAPI)
class UWorldExecutionSubsystem :  public UWorldSubsystem
{
	GENERATED_BODY()

public:
	UE_API virtual ~UWorldExecutionSubsystem();

	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	TNonNullPtr<verse::tick_events> GetTickEvents() const
	{
		return TNonNullPtr(TickEvents.Get());
	}

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
	
	FExecutionPhase* GetPrePhysics() const
	{
		return PrePhysics.ExecutionPhase;
	}
	// Tick function backing the PrePhysics phase, for external systems to order their ticks after it
	FTickFunction* GetPrePhysicsTickFunction()
	{
		return &PrePhysics;
	}
	FExecutionPhase* GetStartPhysics() const
	{
		return StartPhysics.ExecutionPhase;
	} 
	FExecutionPhase* GetDuringPhysics() const
	{
		return DuringPhysics.ExecutionPhase;
	} 
	FExecutionPhase* GetEndPhysics() const
	{
		return EndPhysics.ExecutionPhase;
	} 
	FExecutionPhase* GetPostPhysics() const
	{
		return PostPhysics.ExecutionPhase;
	} 
	FExecutionPhase* GetEndFrame() const
	{
		return EndFrame.ExecutionPhase;
	} 

protected:

	friend class verse::tick_events;

	TObjectPtr<verse::tick_events> TickEvents;

	UPROPERTY()
	TObjectPtr<UExecutionSubsystem>	ExecutionSystem;
	
	FWorldExecutionPhase PrePhysics;
	FWorldExecutionPhase StartPhysics;
	FWorldExecutionPhase DuringPhysics;
	FWorldExecutionPhase EndPhysics;
	FWorldExecutionPhase PostPhysics;
	FWorldExecutionPhase EndFrame;
};

#undef UE_API
