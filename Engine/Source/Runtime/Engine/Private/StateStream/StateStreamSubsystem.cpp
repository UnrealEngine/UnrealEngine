// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateStream/StateStreamSubsystem.h"

#include "StateStream/StateStreamGameInterface.h"
#include "StateStreamManager.h"
#include "StateStreamProducer.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "StateStream/StateStreamTypes.h"

bool UE::StateStream::FSceneUpdateScope::bActive = false;

bool UStateStreamSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	// A process that never renders gets null scenes, so no consumer would ever reclaim what the producer writes.
	// r.StateStream.EnableStateStream is read when the world is created: toggling it only affects later worlds.
	return UE::StateStream::IsStateStreamEnabled() && FApp::CanEverRender() && Super::ShouldCreateSubsystem(Outer);
}

void UStateStreamSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	StateStreamManager = MakeShared<UE::StateStream::FStateStreamManager>();

	// Constructing the producer only claims the lane: each declared stream is created when a consumer first
	// subscribes to it, so a world nothing reads produces nothing.
	GameProducer = MakeUnique<UE::StateStream::FStateStreamProducer>(
		StateStreamManager, UE::StateStream::FGameProducerType());

	GameProducer->BeginProducerTick();
}

void UStateStreamSubsystem::Deinitialize()
{
	Super::Deinitialize();

	if (UWorld* World = GetWorld())
	{
		if (GameProducer && GameProducer->IsInTick())
		{
			GameProducer->EndProducerTick(World->GetTimeSeconds(), UE::StateStream::ETickCloseMode::Force);
		}
	}

	// Destroying the producer releases its lane, so it has to go before the manager it borrows.
	GameProducer.Reset();

	// The scene's consumer keeps the manager, and so the streams, alive until the world finishes destroying.
	if (StateStreamManager)
	{
		StateStreamManager->DisableStreamHandleAccess();
	}
	StateStreamManager.Reset();
}

bool UStateStreamSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return Super::DoesSupportWorldType(WorldType) || WorldType == EWorldType::EditorPreview || WorldType == EWorldType::GamePreview || WorldType == EWorldType::GameRPC;
}

void UStateStreamSubsystem::SubmitProducerTicks()
{
	// The collection only drops this subsystem after every Deinitialize has run, so a scene update issued
	// during that teardown still finds it, with the producer already gone.
	UWorld* World = GetWorld();
	if (GameProducer && World)
	{
		CSV_CUSTOM_STAT(StateStream, SealsPerFrame, 1, ECsvCustomStatOp::Accumulate);

		// Closing the tick hands the snapshot to whatever consumer reads the producer's lane, and moves its
		// interpolation target to this tick's time.
		GameProducer->EndProducerTick(World->GetTimeSeconds());
		GameProducer->BeginProducerTick();
	}
}

UE::StateStream::IStateStream* UStateStreamSubsystem::InternalGetStateStream(const uint32 InterfaceId) const
{
	return StateStreamManager.IsValid() ? StateStreamManager->GetStreamPointer(InterfaceId) : nullptr;
}

bool UStateStreamSubsystem::HaveConsumersReachedLatestTick() const
{
	return !StateStreamManager.IsValid() || StateStreamManager->HaveConsumersReachedLatestTick();
}

