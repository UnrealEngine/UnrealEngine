// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceTestOwnerInput.h"

#include "Engine/World.h"
#include "InputAction.h"
#include "UObject/Package.h"

UCadenceTestOwnerInputComponent::UCadenceTestOwnerInputComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
}

const UInputAction* UCadenceTestOwnerInputComponent::GetPointerAction()
{
	static const FName ActionName(TEXT("IA_CadenceTestsPointer"));
	UPackage* Package = CreatePackage(TEXT("/Temp/CadenceTests"));
	Package->SetFlags(RF_Transient);
	if (UInputAction* Existing = FindObject<UInputAction>(Package, *ActionName.ToString()))
	{
		return Existing;
	}
	UInputAction* Action = NewObject<UInputAction>(Package, ActionName, RF_Public | RF_Standalone | RF_Transient);
	Action->ValueType = EInputActionValueType::Axis3D;
	/** Name-stable for networking, so the input RPC can reference it; server and client of a spec share it. */
	Action->SetFlags(RF_WasLoaded);
	Action->AddToRoot();
	return Action;
}

void UCadenceTestOwnerInputComponent::ClientReportInput(const UInputAction* InputAction, const FVector& InputValue, ETriggerEvent TriggerEvent, float ElapsedTime)
{
	ClientAddAggregatedInput(InputAction, InputValue, TriggerEvent, ElapsedTime);
}

void UCadenceTestOwnerInputComponent::ClientSend()
{
	ClientSendAggregatedInput();
}

void UCadenceTestOwnerInputComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	const AActor* MyOwner = GetOwner();
	if (MyOwner != nullptr && MyOwner->HasAuthority())
	{
		/** After the frame's inputs were raised, as the Verse input component sends them. */
		Server_SendSimulatedProxyInputs();
	}
	else if (IsSimulatedProxyCopy())
	{
		/** Another player's copy hands on what the server forwarded this frame, and keeps the held inputs going. */
		SimulatedProxy_ApplyReceivedInputs();
		SimulatedProxy_ExtrapolateInputs();
	}
}

void UCadenceTestOwnerInputComponent::InputMappingActionTriggered(const UInputAction* InputAction, const FVector InputValue, ETriggerEvent TriggerEvent, float ElapsedTime)
{
	const AActor* MyOwner = GetOwner();
	if (MyOwner == nullptr || !MyOwner->HasAuthority())
	{
		return;
	}

	FCadenceTestOwnerInputRaise& Raise = ServerRaises.AddDefaulted_GetRef();
	Raise.Action = InputAction;
	Raise.Value = InputValue;
	Raise.Event = TriggerEvent;
	Raise.ElapsedTime = ElapsedTime;

	const UWorld* World = GetWorld();
	const UCadenceInputSubsystem* CadenceInput = World ? World->GetSubsystem<UCadenceInputSubsystem>() : nullptr;
	const FCadenceOwnerInputRaise* InProgress = CadenceInput ? CadenceInput->GetOwnerInputRaiseInProgress() : nullptr;
	if (InProgress != nullptr && InProgress->Raiser == this)
	{
		Raise.bScheduled = true;
		Raise.Kind = InProgress->Kind;
		Raise.ServerFrame = InProgress->ServerFrame;
		Raise.StepFraction = InProgress->StepFraction;
		int64 DrainedStep = 0;
		double DrainedFraction = 0.0;
		if (CadenceInput->GetSubStepDrainedInstant(DrainedStep, DrainedFraction))
		{
			Raise.DrainedInstant = static_cast<double>(DrainedStep) + DrainedFraction;
		}
	}
	if (OnServerRaise)
	{
		/** By value: the listener can raise more, which grows the record. */
		const FCadenceTestOwnerInputRaise Recorded = Raise;
		OnServerRaise(Recorded);
	}
}

ACadenceTestOwnerInputPlayerState::ACadenceTestOwnerInputPlayerState()
{
	OwnerInput = CreateDefaultSubobject<UCadenceTestOwnerInputComponent>(TEXT("OwnerInput"));
}

ACadenceTestOwnerInputGameMode::ACadenceTestOwnerInputGameMode()
{
	PlayerStateClass = ACadenceTestOwnerInputPlayerState::StaticClass();
}
