// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "Backends/MoverBackendLiaison.h"
#include "MoverStandaloneLiaison.generated.h"

class UMoverComponent;
class UMoverStandaloneLiaisonComponent;
class AController;





// Tick task for producing input before the next movement simulation step
USTRUCT()
struct FMoverStandaloneProduceInputTickFunction : public FTickFunction
{
	GENERATED_BODY()

	/** Standalone liaison that is the target of this tick **/
	TWeakObjectPtr<UMoverStandaloneLiaisonComponent> Target;

	virtual void ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override;
	virtual FName DiagnosticContext(bool bDetailed) override;
};

template<>
struct TStructOpsTypeTraits<FMoverStandaloneProduceInputTickFunction> : public TStructOpsTypeTraitsBase2<FMoverStandaloneProduceInputTickFunction>
{
	enum
	{
		WithCopy = false
	};
};


// Tick task for advancing the movement simulation step, after input has been produced
USTRUCT()
struct FMoverStandaloneSimulateMovementTickFunction : public FTickFunction
{
	GENERATED_BODY()

	/** Standalone liaison that is the target of this tick **/
	TWeakObjectPtr<UMoverStandaloneLiaisonComponent> Target;

	virtual void ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override;
	virtual FName DiagnosticContext(bool bDetailed) override;
};

template<>
struct TStructOpsTypeTraits<FMoverStandaloneSimulateMovementTickFunction> : public TStructOpsTypeTraitsBase2<FMoverStandaloneSimulateMovementTickFunction>
{
	enum
	{
		WithCopy = false
	};
};


// Tick task for applying the new simulation state to the actor/components, after movement has been simulated
USTRUCT()
struct FMoverStandaloneApplyStateTickFunction : public FTickFunction
{
	GENERATED_BODY()

	/** Standalone liaison that is the target of this tick **/
	TWeakObjectPtr<UMoverStandaloneLiaisonComponent> Target;

	virtual void ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override;
	virtual FName DiagnosticContext(bool bDetailed) override;
};

template<>
struct TStructOpsTypeTraits<FMoverStandaloneApplyStateTickFunction> : public TStructOpsTypeTraitsBase2<FMoverStandaloneApplyStateTickFunction>
{
	enum
	{
		WithCopy = false
	};
};




/**
 * MoverStandaloneLiaison: this component acts as a backend driver for an actor's Mover component, for use in Standalone (non-networked) games.
 * This class is set on a Mover component as the "back end".
 */
UCLASS()
class MOVER_API UMoverStandaloneLiaisonComponent : public UActorComponent, public IMoverBackendLiaisonInterface
{
	GENERATED_BODY()

public:
	UMoverStandaloneLiaisonComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	// IMoverBackendLiaisonInterface
	virtual float GetCurrentSimTimeMs() override;
	virtual int32 GetCurrentSimFrame() override;
	virtual bool ReadPendingSyncState(OUT FMoverSyncState& OutSyncState) override;
	virtual bool WritePendingSyncState(const FMoverSyncState& SyncStateToWrite) override;
	// End IMoverBackendLiaisonInterface

	// Begin UActorComponent interface
	virtual void RegisterComponentTickFunctions(bool bRegister) override;
	virtual void BeginPlay() override;
	// End UActorComponent interface

	FTickFunction* FindTickFunction(EMoverTickPhase MoverTickPhase);

	/**
	 * Adds a tick dependency between another component and one of mover's tick functions.
	 * @param OtherComponent		The component to add a dependency with.
	 * @param TickOrder				What order OtherComponent's should have relative to TickPhase i.e. OtherComponent Before SimulateMovement.
	 * @param TickPhase				The mover tick phase we want to a dependency with.
	 */
	UFUNCTION(BlueprintCallable, Category = Mover, meta = (Keywords = "Tick Dependency"))
	void AddTickDependency(UActorComponent* OtherComponent, EMoverTickDependencyOrder TickOrder, EMoverTickPhase TickPhase);
	
	/** Sets whether this instance's produce input can run on worker threads or not. See @bUseAsyncProduceInput */
	UFUNCTION(BlueprintCallable, Category = "Async Movement")
	void SetUseAsyncProduceInput(bool bUseAsyncInputProduction);

	UFUNCTION(BlueprintCallable, Category = "Async Movement")
	bool GetUseAsyncProduceInput() const;
	
	/** Sets whether this instance's movement simulation tick can run on worker threads or not. See @bUseAsyncMovementSimulationTick */
	UFUNCTION(BlueprintCallable, Category = "Async Movement")
	void SetUseAsyncMovementSimulationTick(bool bUseAsyncMovementSim);

	UFUNCTION(BlueprintCallable, Category = "Async Movement")
	bool GetUseAsyncMovementSimulationTick() const;

protected:
	void TickInputProduction(float DeltaSeconds);
	void TickMovementSimulation(float DeltaSeconds);
	void TickApplySimulationState(float DeltaSeconds);

	// Called when controller changes, used to manage ticking dependencies
	UFUNCTION()
	virtual void OnControllerChanged(APawn* Pawn, AController* OldController, AController* NewController);

protected:
	/**
	 * Sets whether produce input can run on worker threads or not, also gated by global option.
	 * Changes at runtime will take affect next frame. Has no effect on simulation ticking or applying results.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Async Movement")
	bool bUseAsyncProduceInput = false;
	
	/**
	 * Sets whether the movement simulation tick can run on worker threads or not, also gated by global option.
	 * Changes at runtime will take affect next frame. Has no effect on input production or applying results.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Async Movement")
	bool bUseAsyncMovementSimulationTick = false;

	TObjectPtr<UMoverComponent> MoverComp;	// the component that we're in charge of driving

	double CurrentSimTimeMs;
	int32 CurrentSimFrame;

	FMoverInputCmdContext LastProducedInputCmd;
	FMoverInputCmdContext LastUsedInputCmd;
	FMoverSyncState CachedLastSyncState;
	FMoverAuxStateContext CachedLastAuxState;

	FMoverStandaloneProduceInputTickFunction ProduceInputTickFunction;
	FMoverStandaloneSimulateMovementTickFunction SimulateMovementTickFunction;
	FMoverStandaloneApplyStateTickFunction ApplyStateTickFunction;

	friend struct FMoverStandaloneProduceInputTickFunction;
	friend struct FMoverStandaloneSimulateMovementTickFunction;
	friend struct FMoverStandaloneApplyStateTickFunction;
};
