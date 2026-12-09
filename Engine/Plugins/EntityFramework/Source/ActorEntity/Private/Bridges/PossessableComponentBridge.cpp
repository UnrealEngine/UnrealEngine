// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PossessableComponentBridge.h"

#include "ActorEntitySubsystem.h"
#include "Agent/VerseAgent.h"
#include "Entity.h"
#include "EntityVerseEngineSubsystem.h"
#include "GameFramework/Pawn.h"
#include "PossessableComponent.h"
#include "PossessorComponent.h"
#include "Templates/SubclassOf.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseSimulationSubsystem.h"

void FPossessableComponentBridge::Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity)
{
	FActorEntityBridge::Initialize(InObject, InEntity);
	Pawn = Cast<APawn>(InObject);
	Entity = InEntity;

	if (Pawn.IsValid())
	{
		verse::agent* Agent = GetAgentForNewController(Pawn->GetController());
		if (Agent)
		{
			PossessableComponent = GetOrCreatePossessableComponent();
			verse::possessor_component* PossessorComponent = Agent->GetOrCreateComponentByType<verse::possessor_component>();
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), Pawn.Get());
			FDecidesContext::Transact([&](FDecidesContext DecidesContext)
				{
					TIfNoRuntimeError<TOptional<EVerseTrue>> Result = PossessorComponent->BeginPossess(verse::FExecutionContext::GetActiveContext(), DecidesContext, PossessableComponent.Get());
					return Result ? *Result : TOptional<EVerseTrue>{};
				});
		}
	}
}

void FPossessableComponentBridge::Bind()
{
	FActorEntityBridge::Bind();

	if (ensure(Pawn.IsValid()))
	{
		UObjectHelper = NewObject<UPossessableComponentBridgeHelper>();
		UObjectHelper->OnPawnControllerChange.BindSP(this, &FPossessableComponentBridge::HandlePawnControllerChanged);
		Pawn->ReceiveControllerChangedDelegate.AddDynamic(UObjectHelper.Get(), &UPossessableComponentBridgeHelper::HandlePawnControllerChanged);
	}
}

void FPossessableComponentBridge::UnBind()
{
	FActorEntityBridge::UnBind();

	if (Pawn.IsValid() && UObjectHelper)
	{
		Pawn->ReceiveControllerChangedDelegate.RemoveAll(UObjectHelper);
	}

	UObjectHelper = nullptr;
}

void FPossessableComponentBridge::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(UObjectHelper);
}

void FPossessableComponentBridge::HandlePawnControllerChanged(APawn* OwnerPawn, AController* OldController, AController* NewController)
{
	ensure(Pawn == OwnerPawn);
	if (OwnerPawn && OldController && PossessableComponent.IsValid())
	{
		verse::agent* OldAgent = verse::agent::GetAgentForController(OwnerPawn->GetWorld(), OldController);
		if (OldAgent == nullptr)
		{
			// An agent that no longer maps to its controller, such as a player who left, still possesses the entity.
			const TOptional<TNonNullPtr<verse::agent>>& PossessingAgent = PossessableComponent->GetPossessingAgent();
			if (PossessingAgent.IsSet() && IsValid(PossessingAgent.GetValue().Get()))
			{
				OldAgent = PossessingAgent.GetValue().Get();
			}
		}
		if (OldAgent)
		{
			if (verse::possessor_component* PossessorComponent = OldAgent->GetComponentByType<verse::possessor_component>())
			{
				UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), OwnerPawn);
				verse::FExecutionContext ActiveContext = verse::FExecutionContext::GetActiveContext();
			
				PossessorComponent->EndPossess(ActiveContext, PossessableComponent.Get());
			}
		}
		PossessableComponent = nullptr;
	}
	if (OwnerPawn && NewController && Entity.IsValid())
	{
		if (verse::agent* NewAgent = GetAgentForNewController(NewController))
		{
			ensure(PossessableComponent == nullptr);
			PossessableComponent = GetOrCreatePossessableComponent();
			verse::possessor_component* PossessorComponent = NewAgent->GetOrCreateComponentByType<verse::possessor_component>();
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), OwnerPawn);
			FDecidesContext::Transact([&](FDecidesContext DecidesContext)
				{
					TIfNoRuntimeError<TOptional<EVerseTrue>> Result = PossessorComponent->BeginPossess(verse::FExecutionContext::GetActiveContext(), DecidesContext, PossessableComponent.Get());
					return Result ? *Result : TOptional<EVerseTrue>{};
				});
		}
	}
}

verse::possessable_component* FPossessableComponentBridge::GetOrCreatePossessableComponent() const
{
	if (verse::possessable_component* ExistingComponent = Entity->GetComponentByType<verse::possessable_component>())
	{
		return ExistingComponent;
	}

	const UActorEntitySubsystem* Subsystem = UActorEntitySubsystem::Get(Pawn.Get());
	const TSubclassOf<verse::possessable_component> ComponentClass = Subsystem
		? Subsystem->GetDefaultPossessableComponentClass()
		: TSubclassOf<verse::possessable_component>(verse::possessable_component::StaticClass());
	return CastChecked<verse::possessable_component>(Entity->GetOrCreateComponentByType(ComponentClass), ECastCheckedType::NullAllowed);
}

verse::agent* FPossessableComponentBridge::GetAgentForNewController(AController* Controller) const
{
	const UWorld* World = Pawn.IsValid() ? Pawn->GetWorld() : nullptr;
	if (!Controller || !World)
	{
		return nullptr;
	}

	if (Entity.IsValid())
	{
		if (const verse::possessable_component* ExistingPossessableComponent = Entity->GetComponentByType<verse::possessable_component>())
		{
			const TOptional<TNonNullPtr<verse::agent>>& PossessingAgent = ExistingPossessableComponent->GetPossessingAgent();
			UVerseSimulationSubsystem* VerseSimulationSubsystem = UVerseSimulationSubsystem::GetFromWorld(World);
			if (PossessingAgent.IsSet() && VerseSimulationSubsystem && VerseSimulationSubsystem->BindNonPlayerAgentToController(*PossessingAgent.GetValue(), Controller))
			{
				return PossessingAgent.GetValue().Get();
			}
		}
	}

	return verse::agent::GetAgentForController(World, Controller);
}

void UPossessableComponentBridgeHelper::HandlePawnControllerChanged(APawn* OwnerPawn, AController* OldController, AController* NewController)
{
	OnPawnControllerChange.ExecuteIfBound(OwnerPawn, OldController, NewController);
}
