// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "UObject/WeakObjectPtr.h"
#include "CadenceTestPawn.generated.h"

class UCadenceSubsystem;
class UEnhancedInputComponent;
class UInputAction;
struct FInputActionInstance;

/** How ACadenceTestPawn turns the stick it holds into motion. */
enum class ECadenceTestPawnModel : uint8
{
	/** Velocity is the stick times MaxSpeed: the position integrates exactly however the time is cut into frames. */
	Linear,
	/** Throttle accelerates against drag and the stick steers, as the Verse vehicle does: the result depends on the frame cuts. */
	Vehicle,
};

/** The motion tunables of ACadenceTestPawn, read by the pawn and by the specs that compute what it should do. */
struct FCadenceTestPawnParams
{
	ECadenceTestPawnModel Model = ECadenceTestPawnModel::Linear;
	double MaxSpeed = 600.0;
	double MaxReverseSpeed = 800.0;
	double Acceleration = 1500.0;
	double Drag = 0.4;
	double StopSpeed = 5.0;
	double MinTurnRadius = 400.0;
	double TurnRadiusPerSpeed = 0.6;
	/** Server: whether the pawn hands its owner each frame's state (it gets no replicated movement); off, it is never corrected. */
	bool bPushToOwner = true;
	/** Server: whether that push also carries the held stick and velocity, so the owner's rewind restores one instant. */
	bool bPushOpaque = true;
	/** Server: whether each frame's state also goes to the clients that do not own the pawn, stamped like the owner's; off, a simulated proxy is never corrected. */
	bool bPushToProxies = true;
	/** Server: whether a frame whose pose and opaque state equal the last push's is not pushed, as a replicated transform is only sent on change; on, a stopped pawn goes silent to its owner too (Cadence's per-frame owner push is declined). */
	bool bPushOnlyWhileMoving = false;
	/** Server: whether the pawn ignores the input it receives, so the owner predicts a move the server never makes. */
	bool bServerIgnoresInput = false;
};

/** A kinematic test pawn: a predicted tick, a state source and an input receiver, the same class on server and clients. */
UCLASS(NotPlaceable, Transient)
class CADENCETESTS_API ACadenceTestPawn : public APawn
{
	GENERATED_BODY()

public:
	ACadenceTestPawn();

	/** The params every pawn spawned next takes, on every side; a spec sets them before its fixture makes the worlds. */
	static FCadenceTestPawnParams NextParams;

	/** The one Axis2D action the pawn binds (X forward, Y right), stably named so Cadence can send it by reference. */
	static const UInputAction* GetMoveAction();

	/** Advances Location, Rotation and Velocity by DeltaTime under Params with Stick held; pawn and specs share it. */
	static void IntegrateModel(const FCadenceTestPawnParams& Params, const FVector2D& Stick, float DeltaTime, double& InOutVelocity, FVector& InOutLocation, FQuat& InOutRotation);

	/** The held stick and velocity as the state source saves them beyond the transform. */
	void WriteOpaque(TArray<uint8>& OutBytes) const;

	FCadenceTestPawnParams Params;

	/** The stick since the last input event: X forward, Y right, held until the next event. */
	FVector2D HeldInput = FVector2D::ZeroVector;

	/** Signed speed along the forward axis, cm/s; the Linear model derives it from the stick each tick. */
	double Velocity = 0.0;

	/** Counts since spawn, forward and replayed ticks alike, for the specs' sanity checks. */
	int32 NumPredictedTicks = 0;
	int32 NumInputEvents = 0;

	/** Set by a spec to follow every input event and tick: frame, whether a replay, the stick, the pose after. */
	TFunction<void(const ACadenceTestPawn&, const TCHAR* What, float DeltaTime)> Trace;

	bool IsEnrolled() const
	{
		return EnrolledWith.IsValid() && SourceId != INDEX_NONE && Receiver != nullptr;
	}

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	struct FPredictedTick : public FTickFunction
	{
		TWeakObjectPtr<ACadenceTestPawn> Pawn;
		virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
		virtual FString DiagnosticMessage() override;
	};

	void Integrate(float DeltaTime);
	/** A replayed frame or a partial step (UCadenceSubsystem::OnPredictedStep): the tick's integration again, for this pawn only while a partial step restored it. */
	void ReplayStep(float DeltaTime);
	/** Server, after the frame's predicted step: the frame's state to the owner and, with bPushToProxies, to the other clients. */
	void PushServerState();
	/** Client: a server state into the state cache at its stamp, the stick and velocity into the same slot. */
	void ConsumeServerState(const FVector& Location, const FQuat& Rotation, int32 ServerFrame, const TArray<uint8>& Opaque);
	void HandleMove(const FInputActionInstance& Instance);
	void HandleMoveStopped(const FInputActionInstance& Instance);

	/** Server, after the frame's predicted step: its state to the owner, stamped like a replicated transform. */
	UFUNCTION(Client, Unreliable)
	void ClientReceiveState(FVector Location, FQuat Rotation, int32 ServerFrame, const TArray<uint8>& Opaque);

	/** Server, after the frame's predicted step: the same state to every client, taken only where the pawn is a simulated proxy. */
	UFUNCTION(NetMulticast, Unreliable)
	void MulticastReceiveProxyState(FVector Location, FQuat Rotation, int32 ServerFrame, const TArray<uint8>& Opaque);

	/** Enrols with Cadence once it runs and the player state exists: predicted tick, state source and input receiver. */
	void EnsureEnrolled();
	void Unenroll();

	FPredictedTick PredictedTick;
	FDelegateHandle PredictedStepHandle;
	FDelegateHandle StepCompleteHandle;
	TWeakObjectPtr<UCadenceSubsystem> EnrolledWith;
	int32 SourceId = INDEX_NONE;

	/** Owned by the player state so Cadence finds it as the player's receiver; on the controller's stack where local. */
	UPROPERTY(Transient)
	TObjectPtr<UEnhancedInputComponent> Receiver;
	TWeakObjectPtr<APlayerController> PushedOn;

	/** Server, bPushOnlyWhileMoving: what the last push carried, so an unchanged frame is not pushed. */
	bool bHasPushed = false;
	FVector LastPushedLocation = FVector::ZeroVector;
	FQuat LastPushedRotation = FQuat::Identity;
	TArray<uint8> LastPushedOpaque;
};

/** Spawns ACadenceTestPawn for every player, with no player start needed. */
UCLASS(NotPlaceable, Transient)
class CADENCETESTS_API ACadenceTestGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ACadenceTestGameMode();
};
