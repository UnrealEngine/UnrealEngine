// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/Character/CharacterGroundConstraint.h"
#include "Chaos/GeometryParticlesfwd.h"
#include "Backends/MoverBackendLiaison.h"
#include "MoverComponent.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "PhysicsMover/PhysicsMoverSimulationTypes.h"
#include "MoverNetworkPhysicsLiaison.generated.h"

class UCommonLegacyMovementSettings;


//////////////////////////////////////////////////////////////////////////
// Physics networking

USTRUCT()
struct MOVER_API FNetworkPhysicsMoverInputs : public FNetworkPhysicsData
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	FMoverInputCmdContext InputCmdContext;

	/**  Apply the data onto the network physics component */
	virtual void ApplyData(UActorComponent* NetworkComponent) const override;

	/**  Build the data from the network physics component */
	virtual void BuildData(const UActorComponent* NetworkComponent) override;

	/**  Serialize data function that will be used to transfer the struct across the network */
	bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess);

	/** Interpolate the data in between two inputs data */
	virtual void InterpolateData(const FNetworkPhysicsData& MinData, const FNetworkPhysicsData& MaxData) override;
	
	/** Merge data into this input */
	virtual void MergeData(const FNetworkPhysicsData& FromData) override;

	/** Check input data is valid - Input is send from client to server, no need to make sure it's reasonable */
	virtual void ValidateData(const UActorComponent* NetworkComponent) override;

	/** Return string with debug information */
	virtual const FString DebugData() override;
};

template<>
struct TStructOpsTypeTraits<FNetworkPhysicsMoverInputs> : public TStructOpsTypeTraitsBase2<FNetworkPhysicsMoverInputs>
{
	enum
	{
		WithNetSerializer = true,
	};
};

USTRUCT()
struct MOVER_API FNetworkPhysicsMoverState : public FNetworkPhysicsData
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	FMoverSyncState SyncStateContext;

	/**  Apply the data onto the network physics component */
	virtual void ApplyData(UActorComponent* NetworkComponent) const override;

	/**  Build the data from the network physics component */
	virtual void BuildData(const UActorComponent* NetworkComponent) override;

	/**  Serialize data function that will be used to transfer the struct across the network */
	bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess);

	/** Interpolate the data in between two inputs data */
	virtual void InterpolateData(const FNetworkPhysicsData& MinData, const FNetworkPhysicsData& MaxData) override;

	/** Return string with debug information */
	virtual const FString DebugData() override;
};

template<>
struct TStructOpsTypeTraits<FNetworkPhysicsMoverState> : public TStructOpsTypeTraitsBase2<FNetworkPhysicsMoverState>
{
	enum
	{
		WithNetSerializer = true,
	};
};

struct MOVER_API FNetworkPhysicsMoverTraits
{
	using InputsType = FNetworkPhysicsMoverInputs;
	using StatesType = FNetworkPhysicsMoverState;
};

//////////////////////////////////////////////////////////////////////////
// FSyncStateRecord

class FSyncStateRecord
{
public:
	struct FData
	{
		FMoverSyncState SyncState;
		double SimTime;
	};

	void Add(double InSimTime, const FMoverSyncState& InSyncState)
	{
		CurrentIndex = (CurrentIndex + 1) % 2;
		Data[CurrentIndex].SimTime = InSimTime;
		Data[CurrentIndex].SyncState = InSyncState;
	}

	const FMoverSyncState& GetLatest() const
	{
		return Data[CurrentIndex].SyncState;
	}

	void GetInterpolated(double SimTime, FMoverSyncState& OutSyncState) const
	{
		const uint8 PrevIndex = (CurrentIndex + 1) % 2;
		const double PrevTime = Data[PrevIndex].SimTime;
		const double CurrTime = Data[CurrentIndex].SimTime;

		if (FMath::IsNearlyEqual(PrevTime, CurrTime) || (SimTime >= CurrTime))
		{
			OutSyncState = Data[CurrentIndex].SyncState;
		}
		else if (SimTime <= PrevTime)
		{
			OutSyncState = Data[PrevIndex].SyncState;
		}
		else
		{
			const float Alpha = FMath::Clamp((SimTime - PrevTime) / (CurrTime - PrevTime), 0.0f, 1.0f);
			OutSyncState.Interpolate(&Data[PrevIndex].SyncState, &Data[CurrentIndex].SyncState, Alpha);
		}
	}

	void Clear()
	{
		CurrentIndex = 1;
		Data[0].SyncState.Reset();
		Data[0].SyncState.SyncStateCollection.Empty();
		Data[1].SyncState.Reset();
		Data[1].SyncState.SyncStateCollection.Empty();
	}

	FData Data[2];
	uint8 CurrentIndex = 1;
};

//////////////////////////////////////////////////////////////////////////
// UMoverNetworkPhysicsLiaisonComponent

/**
 * MoverPhysicsLiaisonComponent: This component acts as a middleman between an actor's Mover component and the chaos physics network prediction system.
 * This class is set on a Mover component as the "back end".
 */
UCLASS()
class MOVER_API UMoverNetworkPhysicsLiaisonComponent : public UActorComponent, public IMoverBackendLiaisonInterface
{
	GENERATED_BODY()

public:
	UMoverNetworkPhysicsLiaisonComponent();

	// IMoverBackendLiaisonInterface
	virtual float GetCurrentSimTimeMs() override;
	virtual int32 GetCurrentSimFrame() override;
#if WITH_EDITOR
	virtual EDataValidationResult ValidateData(FDataValidationContext& Context, const UMoverComponent& ValidationMoverComp) const override;
#endif

	// UObject interface
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void InitializeComponent() override;
	virtual void UninitializeComponent() override;
	virtual bool ShouldCreatePhysicsState() const override;
	virtual bool HasValidPhysicsState() const override;
	virtual void OnCreatePhysicsState() override;
	virtual void OnDestroyPhysicsState() override;
	virtual bool CanCreatePhysics() const;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Required for Network Physics Rewind/Resim data
	void GetCurrentInputData(OUT FMoverInputCmdContext& InputCmd) const;
	void SetCurrentInputData(const FMoverInputCmdContext& InputCmd);
	void GetCurrentStateData(OUT FMoverSyncState& SyncState) const;
	void SetCurrentStateData(const FMoverSyncState& SyncState);
	bool ValidateInputData(FMoverInputCmdContext& InputCmd) const;

	// Used by the manager to uniquely identify the component
	Chaos::FUniqueIdx GetUniqueIdx() const;

	void ProduceInput_External(int32 PhysicsStep, int32 NumSteps, OUT FPhysicsMoverAsyncInput& Input);
	void ConsumeOutput_External(const FPhysicsMoverAsyncOutput& Output, const double OutputTimeInSeconds);
	void PostPhysicsUpdate_External();

	void ProcessInputs_Internal(int32 PhysicsStep, float DeltaTimeInSeconds, const FPhysicsMoverAsyncInput& Input) const;
	virtual void OnPreSimulate_Internal(const FPhysicsMoverSimulationTickParams& TickParams, const FPhysicsMoverAsyncInput& Input, OUT FPhysicsMoverAsyncOutput& SimOutput);
	void OnContactModification_Internal(const FPhysicsMoverAsyncInput& Input, Chaos::FCollisionContactModifier& Modifier) const;

protected:
	UFUNCTION()
	void OnComponentPhysicsStateChanged(UPrimitiveComponent* ChangedComponent, EComponentPhysicsStateChange StateChange);

	bool HasValidState() const;

	void DestroyConstraint();
	void SetupConstraint();

	void UpdateConstraintSettings();
	void TeleportParticle(Chaos::FGeometryParticleHandle* Particle, const FVector& Position, const FQuat& Rotation) const;
	void WakeParticleIfSleeping(Chaos::FGeometryParticleHandle* Particle) const;

	int32 GetNetworkPhysicsTickOffset() const;

	// Time step on the physics thread when using async physics
	FMoverTimeStep GetCurrentAsyncMoverTimeStep_Internal() const;

	// Time step on the game thread when using async physics. Uses physics results time
	FMoverTimeStep GetCurrentAsyncMoverTimeStep_External() const;

	// Time step on the game thread when using non-async physics
	FMoverTimeStep GetCurrentMoverTimeStep(float DeltaSeconds) const;

	void InitializeCachedSyncState();

	Chaos::FPhysicsSolver* GetPhysicsSolver() const;

	// These are written to by the network input and state data
	FMoverInputCmdContext LatestInputCmd;
	FMoverSyncState LatestSyncState;

	TUniquePtr<Chaos::FCharacterGroundConstraint> Constraint;
	TObjectPtr<UMoverComponent> MoverComp;
	TObjectPtr<UCommonLegacyMovementSettings> CommonMovementSettings;

	TObjectPtr<UNetworkPhysicsComponent> NetworkPhysicsComponent;

	// This stores the previous two outputs from the physics thread
	// which can be interpolated to get the sync state at a time
	// that matches the interpolated physics particle.
	FSyncStateRecord SyncStateRecord;

	bool bUsingAsyncPhysics = false;
};