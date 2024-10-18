// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorState/ActorEditorContextEditorState.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Subsystems/ActorEditorContextSubsystem.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ActorEditorContextEditorState)

#define LOCTEXT_NAMESPACE "ActorContextEditorState"

UActorEditorContextEditorState::UActorEditorContextEditorState(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, bApplyActorEditorContextOnLoad(true)
{
}

void UActorEditorContextEditorState::PostInitProperties()
{
	Super::PostInitProperties();

	if (!HasAnyFlags(RF_ClassDefaultObject | RF_NeedLoad))
	{
		ActorEditorContext = NewObject<AActor>(this);
	}
}

void UActorEditorContextEditorState::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);

	ActorEditorContext = NewObject<AActor>(this);
}

FText UActorEditorContextEditorState::GetCategoryText() const
{
	return FText(LOCTEXT("ActorEditorContextEditorStateCategoryText", "Actor Editor Context"));
}

UEditorState::FOperationResult UActorEditorContextEditorState::CaptureState()
{
	UWorld* CurrentWorld = GetStateWorld();

	// Store context to saved actor with EActorEditorContextAction::ApplyContext
	ActorEditorContext->SetFlags(RF_Transient);
	ActorEditorContext->Rename(nullptr, GetTransientPackage(), REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
	ActorEditorContext->MarkAsGarbage();

	UPackage* TempExternalActorPackage = CreatePackage(*FString::Printf(TEXT("/Temp/ActorEditorContextEditorState/%s"), *FGuid::NewGuid().ToString()));
	TempExternalActorPackage->SetFlags(RF_Transient);

	ActorEditorContext = NewObject<AActor>(CurrentWorld->PersistentLevel);
	ActorEditorContext->SetExternalPackage(TempExternalActorPackage);

	UActorEditorContextSubsystem::Get()->ApplyContext(ActorEditorContext);

	ActorEditorContext->SetExternalPackage(nullptr);
	ActorEditorContext->Rename(nullptr, this, REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);

	return FOperationResult(FOperationResult::Success);
}

UEditorState::FOperationResult UActorEditorContextEditorState::RestoreState() const
{
	UWorld* CurrentWorld = GetStateWorld();

	if (!bApplyActorEditorContextOnLoad)
	{
		return FOperationResult(FOperationResult::Skipped, LOCTEXT("RestoreStateSkipped_ApplyActorEditorContextOnLoad", "User manually disabled application of the actor editor context"));
	}

	// Actor Editor Context - Apply context from saved actor with EActorEditorContextAction::InitializeContextFromActor
	ActorEditorContext->Rename(nullptr, CurrentWorld->PersistentLevel, REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
	ActorEditorContext->SetExternalPackage(GetPackage());

	UActorEditorContextSubsystem::Get()->ResetContext();
	UActorEditorContextSubsystem::Get()->InitializeContextFromActor(ActorEditorContext);

	ActorEditorContext->SetExternalPackage(nullptr);
	ActorEditorContext->Rename(nullptr, const_cast<UActorEditorContextEditorState*>(this), REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);

	return FOperationResult(FOperationResult::Success);
}

#undef LOCTEXT_NAMESPACE
