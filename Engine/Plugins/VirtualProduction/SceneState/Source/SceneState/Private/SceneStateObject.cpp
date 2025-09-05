// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateObject.h"
#include "PropertyBindingDataView.h"
#include "SceneStateEvent.h"
#include "SceneStateEventStream.h"
#include "SceneStateExecutionContextRegistry.h"
#include "SceneStateGeneratedClass.h"
#include "SceneStatePlayer.h"
#include "SceneStateTemplateData.h"

USceneStateObject::USceneStateObject()
{
	ContextRegistry = MakeShared<UE::SceneState::FExecutionContextRegistry>();

	EventStream = CreateDefaultSubobject<USceneStateEventStream>(TEXT("EventStream"));
}

FString USceneStateObject::GetContextName() const
{
	if (USceneStatePlayer* Player = Cast<USceneStatePlayer>(GetOuter()))
	{
		return Player->GetContextName();
	}
	return FString();
}

FConstSharedStruct USceneStateObject::GetSharedTemplateData() const
{
	return SharedTemplateData;
}

UObject* USceneStateObject::GetContextObject() const
{
	if (USceneStatePlayer* Player = Cast<USceneStatePlayer>(GetOuter()))
	{
		return Player->GetContextObject();
	}
	return nullptr;
}

bool USceneStateObject::IsActive() const
{
	if (const FSceneState* RootState = GetRootState())
	{
		const FSceneStateInstance* RootStateInstance = RootExecutionContext.FindStateInstance(*RootState);
		return RootStateInstance && RootStateInstance->Status == UE::SceneState::EExecutionStatus::Running;
	}
	return false;
}

void USceneStateObject::Setup()
{
	if (const USceneStateGeneratedClass* GeneratedClass = Cast<USceneStateGeneratedClass>(GetClass()))
	{
		SharedTemplateData = GeneratedClass->GetSharedTemplateData();
	}
	RootExecutionContext.Setup(this);
}

void USceneStateObject::Enter()
{
	if (EventStream)
	{
		EventStream->Register();
	}

	if (const FSceneState* RootState = GetRootState())
	{
		ReceiveEnter();
		RootState->Enter(RootExecutionContext);
	}
}

void USceneStateObject::Tick(float InDeltaSeconds)
{
	if (const FSceneState* RootState = GetRootState())
	{
		ReceiveTick(InDeltaSeconds);
		RootState->Tick(RootExecutionContext, InDeltaSeconds);
	}
}

void USceneStateObject::Exit()
{
	if (const FSceneState* RootState = GetRootState())
	{
		ReceiveExit();
		RootState->Exit(RootExecutionContext);
	}

	if (EventStream)
	{
		EventStream->Unregister();
	}

	SharedTemplateData.Reset();
	RootExecutionContext.Reset();
}

TSharedRef<UE::SceneState::FExecutionContextRegistry> USceneStateObject::GetContextRegistry() const
{
	return ContextRegistry.ToSharedRef();
}

UWorld* USceneStateObject::GetWorld() const
{
	if (UObject* Context = GetContextObject())
	{
		return Context->GetWorld();
	}
	return nullptr;
}

void USceneStateObject::BeginDestroy()
{
	Super::BeginDestroy();
	SharedTemplateData.Reset();
    RootExecutionContext.Reset();
}

const FSceneState* USceneStateObject::GetRootState() const
{
	if (const FSceneStateTemplateData* TemplateData = GetSharedTemplateData().GetPtr<const FSceneStateTemplateData>())
	{
		return TemplateData->GetRootState();
	}
	return nullptr;
}
