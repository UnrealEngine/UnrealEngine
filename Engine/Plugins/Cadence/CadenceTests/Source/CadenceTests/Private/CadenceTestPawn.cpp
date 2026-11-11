// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceTestPawn.h"

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EnhancedInputComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "UObject/Package.h"

FCadenceTestPawnParams ACadenceTestPawn::NextParams;

namespace UE::Cadence::Tests::Private
{
	/** Transform in the summary, held stick and velocity in the opaque state: everything the predicted tick reads forward. */
	class FTestPawnStateSource : public ICadenceStateSource
	{
	public:
		explicit FTestPawnStateSource(ACadenceTestPawn* InPawn)
			: Pawn(InPawn)
		{
		}

		virtual bool ReadState_GameThread(FCadenceBodyState& OutState) const override
		{
			const ACadenceTestPawn* Tracked = Pawn.Get();
			if (Tracked == nullptr)
			{
				return false;
			}
			OutState.X = Tracked->GetActorLocation();
			OutState.R = Tracked->GetActorQuat();
			OutState.V = OutState.R.GetForwardVector() * Tracked->Velocity;
			OutState.W = FVector::ZeroVector;
			OutState.bSleeping = false;
			return true;
		}

		virtual bool RestoreState_GameThread(const FCadenceBodyState& State) override
		{
			ACadenceTestPawn* Tracked = Pawn.Get();
			USceneComponent* Root = Tracked ? Tracked->GetRootComponent() : nullptr;
			if (Root == nullptr)
			{
				return false;
			}
			Root->SetWorldLocationAndRotationNoPhysics(State.X, State.R.Rotator());
			return true;
		}

		virtual bool IsValid_GameThread() const override
		{
			return Pawn.IsValid();
		}

		virtual void SaveOpaqueState_GameThread(TArray<uint8>& OutBytes) const override
		{
			OutBytes.Reset();
			if (const ACadenceTestPawn* Tracked = Pawn.Get())
			{
				Tracked->WriteOpaque(OutBytes);
			}
		}

		virtual void LoadOpaqueState_GameThread(TConstArrayView<uint8> Bytes) override
		{
			ACadenceTestPawn* Tracked = Pawn.Get();
			double Values[3] = { 0.0, 0.0, 0.0 };
			if (Tracked == nullptr || Bytes.Num() != sizeof(Values))
			{
				return;
			}
			FMemory::Memcpy(Values, Bytes.GetData(), sizeof(Values));
			Tracked->HeldInput = FVector2D(Values[0], Values[1]);
			Tracked->Velocity = Values[2];
		}

		virtual const APlayerState* GetDrivingPlayer_GameThread() const override
		{
			const ACadenceTestPawn* Tracked = Pawn.Get();
			return Tracked ? Tracked->GetPlayerState() : nullptr;
		}

		/** Server: the owner gets no replicated movement for its own pawn, so it gets the Cadence state push instead; a pawn pushing only while it moves keeps that push for itself. */
		virtual UNetConnection* GetOwnerStateConnection_GameThread() const override
		{
			const ACadenceTestPawn* Tracked = Pawn.Get();
			return (Tracked != nullptr && Tracked->HasAuthority() && !Tracked->Params.bPushOnlyWhileMoving) ? Tracked->GetNetConnection() : nullptr;
		}

		virtual FString GetDebugName() const override
		{
			return GetNameSafe(Pawn.Get());
		}

	private:
		TWeakObjectPtr<ACadenceTestPawn> Pawn;
	};
}

ACadenceTestPawn::ACadenceTestPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicatingMovement(false);
	SetNetUpdateFrequency(100.0f);

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	PredictedTick.bCanEverTick = true;
	PredictedTick.bStartWithTickEnabled = false;
	PredictedTick.Pawn = this;

	Params = NextParams;
}

const UInputAction* ACadenceTestPawn::GetMoveAction()
{
	static const FName ActionName(TEXT("IA_CadenceTestsMove"));
	UPackage* Package = CreatePackage(TEXT("/Temp/CadenceTests"));
	Package->SetFlags(RF_Transient);
	if (UInputAction* Existing = FindObject<UInputAction>(Package, *ActionName.ToString()))
	{
		return Existing;
	}
	UInputAction* Action = NewObject<UInputAction>(Package, ActionName, RF_Public | RF_Standalone | RF_Transient);
	Action->ValueType = EInputActionValueType::Axis2D;
	/** Name-stable for networking, so Cadence Input can reference it in a packet; server and client of a spec share it. */
	Action->SetFlags(RF_WasLoaded);
	Action->AddToRoot();
	return Action;
}

void ACadenceTestPawn::WriteOpaque(TArray<uint8>& OutBytes) const
{
	const double Values[3] = { HeldInput.X, HeldInput.Y, Velocity };
	OutBytes.SetNumUninitialized(sizeof(Values));
	FMemory::Memcpy(OutBytes.GetData(), Values, sizeof(Values));
}

void ACadenceTestPawn::IntegrateModel(const FCadenceTestPawnParams& InParams, const FVector2D& Stick, float DeltaTime, double& InOutVelocity, FVector& InOutLocation, FQuat& InOutRotation)
{
	if (InParams.Model == ECadenceTestPawnModel::Linear)
	{
		const FVector Direction = InOutRotation.GetForwardVector() * Stick.X + InOutRotation.GetRightVector() * Stick.Y;
		InOutVelocity = Stick.X * InParams.MaxSpeed;
		InOutLocation += Direction * (InParams.MaxSpeed * DeltaTime);
		return;
	}

	const double Throttle = FMath::Clamp(Stick.X, -1.0, 1.0);
	const double Steer = FMath::Clamp(Stick.Y, -1.0, 1.0);
	double NewVelocity = InOutVelocity + Throttle * InParams.Acceleration * DeltaTime;
	NewVelocity *= FMath::Max(0.0, 1.0 - InParams.Drag * DeltaTime);
	NewVelocity = FMath::Clamp(NewVelocity, -InParams.MaxReverseSpeed, InParams.MaxSpeed);
	if (Throttle == 0.0 && FMath::Abs(NewVelocity) < InParams.StopSpeed)
	{
		NewVelocity = 0.0;
	}
	InOutVelocity = NewVelocity;
	if (InOutVelocity != 0.0)
	{
		const double TurnRadius = InParams.MinTurnRadius + InParams.TurnRadiusPerSpeed * FMath::Abs(InOutVelocity);
		const double YawDelta = Steer * InOutVelocity / TurnRadius * DeltaTime;
		InOutRotation = InOutRotation * FQuat(FVector::UpVector, YawDelta);
		InOutLocation += InOutRotation.GetForwardVector() * (InOutVelocity * DeltaTime);
	}
}

void ACadenceTestPawn::FPredictedTick::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
{
	if (ACadenceTestPawn* Ticked = Pawn.Get())
	{
		/** The forward frame steps by what the physics clock advances, as a predicted handler does; a replay passes its own delta. */
		const UCadenceSubsystem* Cadence = Ticked->EnrolledWith.Get();
		const float ForwardDelta = (Cadence != nullptr) ? Cadence->GetForwardFrameDeltaSeconds() : 0.0f;
		Ticked->ReplayStep(ForwardDelta > 0.0f ? ForwardDelta : DeltaTime);
	}
}

void ACadenceTestPawn::ReplayStep(float DeltaTime)
{
	/** During a partial step only the step's objects move, as an entity's predicted handler does. */
	const UCadenceSubsystem* Cadence = EnrolledWith.Get();
	if (Cadence != nullptr && Cadence->IsPartialStepActive() && !Cadence->GetPartialStepObjects().Contains(this))
	{
		return;
	}
	Integrate(DeltaTime);
}

FString ACadenceTestPawn::FPredictedTick::DiagnosticMessage()
{
	return TEXT("ACadenceTestPawn::PredictedTick");
}

void ACadenceTestPawn::BeginPlay()
{
	Super::BeginPlay();
	EnsureEnrolled();
}

void ACadenceTestPawn::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Unenroll();
	Super::EndPlay(EndPlayReason);
}

void ACadenceTestPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	EnsureEnrolled();
}

void ACadenceTestPawn::Integrate(float DeltaTime)
{
	FVector Location = GetActorLocation();
	FQuat Rotation = GetActorQuat();
	IntegrateModel(Params, HeldInput, DeltaTime, Velocity, Location, Rotation);
	if (USceneComponent* Root = GetRootComponent())
	{
		Root->SetWorldLocationAndRotationNoPhysics(Location, Rotation.Rotator());
	}
	++NumPredictedTicks;
	if (Trace)
	{
		Trace(*this, TEXT("Tick"), DeltaTime);
	}
}

void ACadenceTestPawn::PushServerState()
{
	/** No client gets replicated movement for the pawn, so the server pawn hands each the frame's state after the step. */
	const UCadenceSubsystem* Cadence = EnrolledWith.Get();
	if (!HasAuthority() || !Params.bPushToOwner || Cadence == nullptr || Cadence->IsResimulatingFrame(GetWorld()))
	{
		return;
	}
	TArray<uint8> Opaque;
	if (Params.bPushOpaque)
	{
		WriteOpaque(Opaque);
	}
	/** Dirty-only replication: a frame that left nothing changed is not sent, so a pawn that stopped goes silent. */
	if (Params.bPushOnlyWhileMoving)
	{
		if (bHasPushed && LastPushedLocation.Equals(GetActorLocation(), 0.001) && LastPushedRotation.Equals(GetActorQuat(), 1e-6f) && LastPushedOpaque == Opaque)
		{
			return;
		}
		bHasPushed = true;
		LastPushedLocation = GetActorLocation();
		LastPushedRotation = GetActorQuat();
		LastPushedOpaque = Opaque;
	}
	const int32 StateFrame = Cadence->GetReplicatedStateFrame(this);
	ClientReceiveState(GetActorLocation(), GetActorQuat(), StateFrame, Opaque);
	if (Params.bPushToProxies)
	{
		MulticastReceiveProxyState(GetActorLocation(), GetActorQuat(), StateFrame, Opaque);
	}
}

void ACadenceTestPawn::ClientReceiveState_Implementation(FVector Location, FQuat Rotation, int32 ServerFrame, const TArray<uint8>& Opaque)
{
	ConsumeServerState(Location, Rotation, ServerFrame, Opaque);
}

void ACadenceTestPawn::MulticastReceiveProxyState_Implementation(FVector Location, FQuat Rotation, int32 ServerFrame, const TArray<uint8>& Opaque)
{
	/** The owner took the same state from its own push; the server wrote it. */
	if (GetLocalRole() != ROLE_SimulatedProxy)
	{
		return;
	}
	ConsumeServerState(Location, Rotation, ServerFrame, Opaque);
}

void ACadenceTestPawn::ConsumeServerState(const FVector& Location, const FQuat& Rotation, int32 ServerFrame, const TArray<uint8>& Opaque)
{
	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(GetWorld());
	/** A declined state is dropped here, as the owner-state push drops one, so it is received through that path. */
	if (StateCache == nullptr || !StateCache->ReceiveOwnerState(this, Location, Rotation, GetActorScale3D(), ServerFrame))
	{
		return;
	}
	/** The same slot as the summary, so a rewind restores position, rotation, stick and velocity from one instant. */
	/** Claimed covers an older state dropped as well, so the bytes follow only the summary that landed in the slot. */
	uint64 LocalFrame = 0;
	FCadenceAuthoritativeSlot Slot;
	if (!Opaque.IsEmpty() && StateCache->MapServerFrameToLocal(ServerFrame, LocalFrame) && StateCache->ReadAuthoritativeSlot(this, LocalFrame, Slot)
		&& Slot.bSummaryAuthoritative && Slot.AuthoritativeStamp == ServerFrame)
	{
		StateCache->TryConsumeAuthoritativeOpaqueState(this, LocalFrame, Opaque);
	}
}

void ACadenceTestPawn::HandleMove(const FInputActionInstance& Instance)
{
	if (HasAuthority() && Params.bServerIgnoresInput)
	{
		return;
	}
	const FVector Value = Instance.GetValue().Get<FVector>();
	HeldInput = FVector2D(Value.X, Value.Y);
	++NumInputEvents;
	if (Trace)
	{
		Trace(*this, TEXT("Move"), 0.0f);
	}
}

void ACadenceTestPawn::HandleMoveStopped(const FInputActionInstance& Instance)
{
	if (HasAuthority() && Params.bServerIgnoresInput)
	{
		return;
	}
	HeldInput = FVector2D::ZeroVector;
	++NumInputEvents;
	if (Trace)
	{
		Trace(*this, TEXT("Stop"), 0.0f);
	}
}

void ACadenceTestPawn::EnsureEnrolled()
{
	UWorld* World = GetWorld();
	UCadenceSubsystem* Cadence = UCadenceSubsystem::GetActiveFor(World);
	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World);
	APlayerState* OwningPlayerState = GetPlayerState();
	if (Cadence == nullptr || StateCache == nullptr || OwningPlayerState == nullptr)
	{
		return;
	}

	if (!EnrolledWith.IsValid())
	{
		/** A forward frame ticks in PrePhysics after the player's input; replayed frames and partial steps come from Cadence's predicted step. */
		if (!PredictedTick.IsTickFunctionRegistered())
		{
			PredictedTick.RegisterTickFunction(GetLevel());
		}
		PredictedTick.SetTickFunctionEnable(true);
		Cadence->OrderAfterLocalInput(PredictedTick);
		PredictedStepHandle = Cadence->OnPredictedStep().AddUObject(this, &ACadenceTestPawn::ReplayStep);
		StepCompleteHandle = Cadence->OnForwardFrameComplete().AddUObject(this, &ACadenceTestPawn::PushServerState);
		EnrolledWith = Cadence;
	}

	if (SourceId == INDEX_NONE && !StateCache->IsTracked(this))
	{
		SourceId = StateCache->RegisterSource(MakeShared<UE::Cadence::Tests::Private::FTestPawnStateSource>(this), this);
	}

	if (Receiver == nullptr)
	{
		Receiver = NewObject<UEnhancedInputComponent>(OwningPlayerState, NAME_None, RF_Transient);
		Receiver->RegisterComponent();
		const UInputAction* MoveAction = GetMoveAction();
		Receiver->BindAction(MoveAction, ETriggerEvent::Triggered, this, &ACadenceTestPawn::HandleMove);
		Receiver->BindAction(MoveAction, ETriggerEvent::Completed, this, &ACadenceTestPawn::HandleMoveStopped);
	}

	/** Where the player is local its input stack drives the receiver; elsewhere Cadence fires the player's input into it. */
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PushedOn.IsValid() && PC != nullptr && PC->IsLocalController())
	{
		PC->PushInputComponent(Receiver);
		PushedOn = PC;
	}
}

void ACadenceTestPawn::Unenroll()
{
	if (UCadenceSubsystem* Cadence = EnrolledWith.Get())
	{
		Cadence->RemoveInputOrdering(PredictedTick);
		Cadence->OnPredictedStep().Remove(PredictedStepHandle);
		Cadence->OnForwardFrameComplete().Remove(StepCompleteHandle);
	}
	EnrolledWith.Reset();
	if (PredictedTick.IsTickFunctionRegistered())
	{
		PredictedTick.UnRegisterTickFunction();
	}

	if (SourceId != INDEX_NONE)
	{
		if (UCadenceStateCacheSubsystem* StateCache = GetWorld() ? GetWorld()->GetSubsystem<UCadenceStateCacheSubsystem>() : nullptr)
		{
			StateCache->UnregisterSource(SourceId);
		}
		SourceId = INDEX_NONE;
	}

	if (APlayerController* PC = PushedOn.Get(); PC != nullptr && Receiver != nullptr)
	{
		PC->PopInputComponent(Receiver);
	}
	PushedOn.Reset();
	if (IsValid(Receiver))
	{
		Receiver->DestroyComponent();
	}
	Receiver = nullptr;
}

ACadenceTestGameMode::ACadenceTestGameMode()
{
	DefaultPawnClass = ACadenceTestPawn::StaticClass();
	bStartPlayersAsSpectators = false;
}
