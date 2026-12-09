// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySkeletalAnimationTests.h"
#include "EntityEasingModifier.h"
#include "EntityTestSuite.skeletal_animation_test_event_sink.gen.ipp"
#include "EntityTestSuite.test_skeletal_animation.gen.ipp"
#include "EntityTestSuite.test_skeletal_animation_looping.gen.ipp"
#include "EntityTestSuite.test_skeletal_mesh_component.gen.ipp"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraph.has_skeletal_animation.gen.h"
#include "SimulationEntity.h"
#include "VerseModifierStackTestUtils.h"
#include "Misc/AutomationTest.h"
#include "Tests/EnsureScope.h"
#include "Utils/ContentScopeRepository.h"

namespace verse
{
TEST_SKELETAL_MESH_COMPONENT_IMPL()
TEST_SKELETAL_ANIMATION_IMPL()
TEST_SKELETAL_ANIMATION_LOOPING_IMPL()
}

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER && WITH_DEV_AUTOMATION_TESTS

namespace FEntityTest
{
BEGIN_DEFINE_SPEC(FSkeletalAnimation_Basic, "SceneGraph.SkeletalAnimation(EditorOnly).Basic", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

struct FTestEntity
{
	verse::entity* Entity = nullptr;
	verse::replication_component* ReplicationComponent = nullptr;
	verse::test_skeletal_mesh_component* MeshComponent = nullptr;
};

FSetupEntityNetTests SetupNetTests;

FTestEntity ServerEntity;
FTestEntity ClientEntity;
uint32 ClientId = 0;
TSharedPtr<UE::Net::FTestWorlds> TestWorld;

verse::simulation_entity* ServerSimulation = nullptr;
verse::simulation_entity* ClientSimulation = nullptr;

TArray<TUniquePtr<UE::Net::FScopedCVarOverrideInt>> TempCVars;

UE::Net::FTestWorldInstance::FContext ServerContext;
UE::Net::FTestWorldInstance::FContext ClientContext;

APawn* ServerPawn = nullptr;

//todo: can be removed when UE-385708 is fixed
TUniquePtr<FEnsureScope> ExpectedEnsureScope;

END_DEFINE_SPEC(FSkeletalAnimation_Basic)

void FSkeletalAnimation_Basic::Define()
{
	using namespace UE::Net;

	BeforeEach([this]()
	{
		// Disable false negative that can occur in some environments
		TempCVars.Add(MakeUnique<UE::Net::FScopedCVarOverrideInt>(TEXT("CommonUI.Debug.CheckGameViewportClientValid"), 0));

		// Use world time rather than GetSecondsSinceEpoch as we are running within a 'frame' and the transaction is not exited
		TempCVars.Add(MakeUnique<UE::Net::FScopedCVarOverrideInt>(TEXT("Entity.Modifiers.UseWorldTimeForEntityTimers"), 1));

		// Swallows the replication_component ensure that detects that a replicated physics_scene_component cannot be added to an entity
	    //TODO: Must be removed when UE-385708 is fixed
		AddExpectedMessagePlain(TEXT("already exist on this entity"), EAutomationExpectedMessageFlags::Contains, -1);
		AddExpectedErrorPlain(TEXT("RegisterComponentsToEntity failed to add"), EAutomationExpectedErrorFlags::Contains, -1);
		ExpectedEnsureScope = MakeUnique<FEnsureScope>([](const FEnsureHandlerArgs& Args)
		{
			return Args.Message != nullptr && FCString::Strstr(Args.Message, TEXT("Could not add components to entity")) != nullptr;
		});

		SetupNetTests.BeforeEach();

		// Set up server World
		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());

		UE::Net::FTestWorlds* TestPtr = TestWorld.Get();
		SetupNetTests.OnTestWorldCreated(*TestPtr);

		// Connect a client
		ClientId = TestWorld->ConnectNewClient();

		ServerContext = TestWorld->Server.GetTestContext();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();

		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
		ClientSimulation = ASimulationEntity::GetRootSimulationEntity(ClientContext.World);

		// Make sure the client's pawn is at location=zero
		{
			APlayerController* ServerPC = ServerContext.World->GetFirstPlayerController();
			ENTITY_TEST_NOT_NULL(TEXT("PlayerController not found on the server"), ServerPC);
		
			ServerPawn = ServerPC->GetPawn();
			ENTITY_TEST_NOT_NULL(TEXT("Client's pawn not found on the server"), ServerPawn);

			// Move the client's pawn to Zero
			TestWorld->MovePlayerToLocation(ClientId, FVector(0.0));
		}

		// Make an always relevant entity parented to the SimEntity
		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulation);
			ServerEntity.Entity = NewObject<verse::entity>(ServerContext.World);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create server entity"), ServerEntity.Entity);

			ServerSimulation->AddEntitiesNative({ ServerEntity.Entity });

			ServerEntity.ReplicationComponent = FEntityAutomationAccess::CreateComponent<verse::replication_component>(ServerEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create replication component on the server entity"), ServerEntity.ReplicationComponent);

			ServerEntity.MeshComponent = FEntityAutomationAccess::CreateComponent<verse::test_skeletal_mesh_component>(ServerEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create mesh component on the server"), ServerEntity.MeshComponent);
		}

		TestWorld->TickAll();

		// Instantiate the entity on the client
		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ClientSimulation);
			
			ClientEntity.Entity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity.Entity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create replication component and get the client entity"), ClientEntity.Entity);

			ClientEntity.ReplicationComponent = ClientEntity.Entity->GetComponentByType<verse::replication_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Unable to get the replication component on the client entity"), ClientEntity.ReplicationComponent);

			ClientEntity.MeshComponent = ClientEntity.Entity->GetComponentByType<verse::test_skeletal_mesh_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Unable to get mesh component on the client entity"), ClientEntity.MeshComponent);
		}

		// Ensure any loads are done for our mesh
		FlushAsyncLoading();
	});

	AfterEach([this]()
	{
		TempCVars.Reset();

		if (ServerEntity.Entity)
		{
			ServerEntity.Entity->RemoveFromParent();

			FEntityTestHelpers::RemoveTedsEntityData(ServerEntity.Entity);

			ServerEntity = {};
		}

		if (TestWorld.Get())
		{
			TestWorld->TickAll();
		}

		ClientEntity = {};

		TestWorld = nullptr;

		SetupNetTests.AfterEach();

		ExpectedEnsureScope.Reset();
	});

	Describe("Test skeletal animation replication", [this]()
	{
		auto ServerAddAnimationToMesh = [this](verse::test_skeletal_animation* InExistingAnimation = nullptr)
		{
			// Content scope is load-bearing: it determines the world in which a modifier is bound to for replication/Mass
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulation);
			verse::test_skeletal_animation* Animation = InExistingAnimation ? InExistingAnimation : NewObject<verse::test_skeletal_animation>();
			// Flush here to ensure that any animations finish their loading
			FlushAsyncLoading();
			TInterfaceInstance<verse::has_skeletal_animation> HasSkeletalAnimation(ServerEntity.MeshComponent);
			auto ModifierStack = HasSkeletalAnimation->GetSkeletalAnimation(verse::FExecutionContext::GetActiveContext());
			Animation->Cancelable = verse::FModifierStackTestUtils::AddModifier(*ModifierStack, Animation);
			return Animation;
		};

		It("Test replicated when added to stack", [this, ServerAddAnimationToMesh]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh();

			TestWorld->TickAll();

			verse::test_skeletal_animation* ClientAnimation = TestWorld->FindReplicatedObjectOnClient(ServerAnimation, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client animation not replicated when relevant"), ClientAnimation);
		});

		It("Test replicated when added, removed, then added again to stack", [this, ServerAddAnimationToMesh]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh();
			verse::FModifierStackTestUtils::CancelModifier(ServerAnimation->Cancelable);
			ServerAddAnimationToMesh(ServerAnimation);

			TestWorld->TickAll();

			verse::test_skeletal_animation* ClientAnimation = TestWorld->FindReplicatedObjectOnClient(ServerAnimation, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client animation not replicated when relevant"), ClientAnimation);
		});
			
		It("Test replicated when added, waiting, removing, then adding again to stack", [this, ServerAddAnimationToMesh]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh();

			TestWorld->TickAll();

			verse::FModifierStackTestUtils::CancelModifier(ServerAnimation->Cancelable);

			TestWorld->TickAll();

			ServerAddAnimationToMesh(ServerAnimation);

			TestWorld->TickAll();

			verse::test_skeletal_animation* ClientAnimation = TestWorld->FindReplicatedObjectOnClient(ServerAnimation, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client animation not replicated when relevant"), ClientAnimation);
		});
	});
}

struct FServerAddAnimationToMeshParams
{
	verse::test_skeletal_animation* ExistingAnimation = nullptr;
	bool bIsLooping = false;
};

BEGIN_DEFINE_SPEC(FSkeletalAnimation_Playback, "SceneGraph.SkeletalAnimation(EditorOnly).Playback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

struct FTestEntity
{
	verse::entity* Entity = nullptr;
	verse::replication_component* ReplicationComponent = nullptr;
	verse::test_skeletal_mesh_component* MeshComponent = nullptr;
};

FSetupEntityNetTests SetupNetTests;

FTestEntity ServerEntity;
FTestEntity ClientEntity;
uint32 ClientId = 0;
TSharedPtr<UE::Net::FTestWorlds> TestWorld;

verse::simulation_entity* ServerSimulation = nullptr;
verse::simulation_entity* ClientSimulation = nullptr;

TArray<TUniquePtr<UE::Net::FScopedCVarOverrideInt>> TempCVars;

UE::Net::FTestWorldInstance::FContext ServerContext;
UE::Net::FTestWorldInstance::FContext ClientContext;

APawn* ServerPawn = nullptr;

//todo: can be removed when UE-385708 is fixed
TUniquePtr<FEnsureScope> ExpectedEnsureScope;

// Rooted while subscribed so the sinks survive GC independent of their subscription chain.
TArray<verse::skeletal_animation_test_event_sink*> Sinks;


// Add a test animation to the server mesh's skeletal modifier stack, optionally as a looping (indefinite) anim.
verse::test_skeletal_animation* ServerAddAnimationToMesh(FServerAddAnimationToMeshParams Params = FServerAddAnimationToMeshParams())
{
	// Content scope is load-bearing: it determines the world a modifier is bound to for replication/Mass.
	UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulation);
	verse::test_skeletal_animation* Animation = nullptr;
	if (Params.ExistingAnimation)
	{
		Animation = Params.ExistingAnimation;
	}
	else if (Params.bIsLooping)
	{
		Animation = NewObject<verse::test_skeletal_animation_looping>();
	}
	else
	{
		Animation = NewObject<verse::test_skeletal_animation>();
	}
	TInterfaceInstance<verse::has_skeletal_animation> HasSkeletalAnimation(ServerEntity.MeshComponent);
	auto ModifierStack = HasSkeletalAnimation->GetSkeletalAnimation(verse::FExecutionContext::GetActiveContext());
	Animation->Cancelable = verse::FModifierStackTestUtils::AddModifier(*ModifierStack, Animation);
	return Animation;
}

// Create a rooted event sink subscribed to the supplied listenable. Must run under the server content scope
// or the subscription silently no-ops (event::SubscribeInternal requires an active content scope).
verse::skeletal_animation_test_event_sink* MakeSink(TInterfaceInstance<verse::listenable> Event)
{
	UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulation);
	verse::skeletal_animation_test_event_sink* Sink = NewObject<verse::skeletal_animation_test_event_sink>();
	Sink->AddToRoot();
	Sink->SubscribeTo(verse::FExecutionContext::GetActiveContext(), Event);
	Sinks.Add(Sink);
	return Sink;
}

END_DEFINE_SPEC(FSkeletalAnimation_Playback)

void FSkeletalAnimation_Playback::Define()
{
	using namespace UE::Net;

	BeforeEach([this]()
	{
		// Disable false negative that can occur in some environments
		TempCVars.Add(MakeUnique<UE::Net::FScopedCVarOverrideInt>(TEXT("CommonUI.Debug.CheckGameViewportClientValid"), 0));

		// Use world time rather than GetSecondsSinceEpoch as we are running within a 'frame' and the transaction is not exited
		TempCVars.Add(MakeUnique<UE::Net::FScopedCVarOverrideInt>(TEXT("Entity.Modifiers.UseWorldTimeForEntityTimers"), 1));

		// Swallows the replication_component ensure that detects that a replicated physics_scene_component cannot be added to an entity
	    //TODO: Must be removed when UE-385708 is fixed
		AddExpectedMessagePlain(TEXT("already exist on this entity"), EAutomationExpectedMessageFlags::Contains, -1);
		AddExpectedErrorPlain(TEXT("RegisterComponentsToEntity failed to add"), EAutomationExpectedErrorFlags::Contains, -1);
		ExpectedEnsureScope = MakeUnique<FEnsureScope>([](const FEnsureHandlerArgs& Args)
		{
			return Args.Message != nullptr && FCString::Strstr(Args.Message, TEXT("Could not add components to entity")) != nullptr;
		});

		SetupNetTests.BeforeEach();

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());

		UE::Net::FTestWorlds* TestPtr = TestWorld.Get();
		SetupNetTests.OnTestWorldCreated(*TestPtr);

		ClientId = TestWorld->ConnectNewClient();

		ServerContext = TestWorld->Server.GetTestContext();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();

		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
		ClientSimulation = ASimulationEntity::GetRootSimulationEntity(ClientContext.World);

		{
			APlayerController* ServerPC = ServerContext.World->GetFirstPlayerController();
			ENTITY_TEST_NOT_NULL(TEXT("PlayerController not found on the server"), ServerPC);

			ServerPawn = ServerPC->GetPawn();
			ENTITY_TEST_NOT_NULL(TEXT("Client's pawn not found on the server"), ServerPawn);

			TestWorld->MovePlayerToLocation(ClientId, FVector(0.0));
		}

		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulation);
			ServerEntity.Entity = NewObject<verse::entity>(ServerContext.World);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create server entity"), ServerEntity.Entity);

			ServerSimulation->AddEntitiesNative({ ServerEntity.Entity });

			ServerEntity.ReplicationComponent = FEntityAutomationAccess::CreateComponent<verse::replication_component>(ServerEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create replication component on the server entity"), ServerEntity.ReplicationComponent);

			ServerEntity.MeshComponent = FEntityAutomationAccess::CreateComponent<verse::test_skeletal_mesh_component>(ServerEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create mesh component on the server"), ServerEntity.MeshComponent);
		}

		TestWorld->TickAll();

		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ClientSimulation);

			ClientEntity.Entity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity.Entity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create replication component and get the client entity"), ClientEntity.Entity);

			ClientEntity.ReplicationComponent = ClientEntity.Entity->GetComponentByType<verse::replication_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Unable to get the replication component on the client entity"), ClientEntity.ReplicationComponent);

			ClientEntity.MeshComponent = ClientEntity.Entity->GetComponentByType<verse::test_skeletal_mesh_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Unable to get mesh component on the client entity"), ClientEntity.MeshComponent);
		}

		FlushAsyncLoading();
	});

	AfterEach([this]()
	{
		TempCVars.Reset();

		for (verse::skeletal_animation_test_event_sink* Sink : Sinks)
		{
			if (Sink)
			{
				Sink->RemoveFromRoot();
			}
		}
		Sinks.Reset();

		if (ServerEntity.Entity)
		{
			ServerEntity.Entity->RemoveFromParent();

			FEntityTestHelpers::RemoveTedsEntityData(ServerEntity.Entity);

			ServerEntity = {};
		}

		if (TestWorld.Get())
		{
			TestWorld->TickAll();
		}

		ClientEntity = {};

		TestWorld = nullptr;

		SetupNetTests.AfterEach();

		ExpectedEnsureScope.Reset();
	});

	Describe("Test skeletal animation playback", [this]()
	{
		It("Play sets playing state, fires PlayEvent, and replicates to the client", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh();
			TestWorld->TickAll();

			verse::skeletal_animation_test_event_sink* PlaySink = MakeSink(ServerAnimation->PlayEvent.Get());

			ServerAnimation->Play();

			ENTITY_TEST_TRUE(TEXT("Server animation should be playing after Play()"), (bool)ServerAnimation->bPlaying);
			ENTITY_TEST_TRUE(TEXT("Server IsPlaying should be true after Play()"), ServerAnimation->IsPlaying.Get());
			ENTITY_TEST_TRUE(TEXT("PlayEvent should fire exactly once"), PlaySink->Cpp_SignalCount == 1);

			TestWorld->TickAll();

			verse::test_skeletal_animation* ClientAnimation = TestWorld->FindReplicatedObjectOnClient(ServerAnimation, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client animation not replicated"), ClientAnimation);
			ENTITY_TEST_TRUE(TEXT("Play state should replicate to the client"), (bool)ClientAnimation->bPlaying);
		});

		It("Pause after play fires PauseEvent once and freezes GetSeconds", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh();
			TestWorld->TickAll();

			verse::skeletal_animation_test_event_sink* PauseSink = MakeSink(ServerAnimation->PauseEvent.Get());

			ServerAnimation->Play();
			TestWorld->TickUntil([&]() { return ServerAnimation->GetSeconds() > 0.0; });

			ServerAnimation->Pause();
			ENTITY_TEST_TRUE(TEXT("IsPlaying should be false after Pause()"), !ServerAnimation->IsPlaying.Get());
			ENTITY_TEST_TRUE(TEXT("PauseEvent should fire exactly once"), PauseSink->Cpp_SignalCount == 1);

			const double SecondsAtPause = ServerAnimation->GetSeconds();
			TestWorld->TickAll();
			TestWorld->TickAll();
			ENTITY_TEST_TRUE(TEXT("GetSeconds should be frozen while paused"), FMath::IsNearlyEqual(ServerAnimation->GetSeconds(), SecondsAtPause));

			verse::test_skeletal_animation* ClientAnimation = TestWorld->FindReplicatedObjectOnClient(ServerAnimation, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client animation not replicated"), ClientAnimation);
			ENTITY_TEST_TRUE(TEXT("Pause should not leave the client playing"), !(bool)ClientAnimation->bPlaying);
		});

		It("Stop after play fires StopEvent once and bumps current-seconds generation", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh();
			TestWorld->TickAll();

			verse::skeletal_animation_test_event_sink* StopSink = MakeSink(ServerAnimation->StopEvent.Get());

			ServerAnimation->Play();
			TestWorld->TickUntil([&]() { return ServerAnimation->GetSeconds() > 0.0; });

			ServerAnimation->Stop();
			ENTITY_TEST_TRUE(TEXT("IsPlaying should be false after Stop()"), !ServerAnimation->IsPlaying.Get());
			ENTITY_TEST_TRUE(TEXT("StopEvent should fire exactly once"), StopSink->Cpp_SignalCount == 1);

			TestWorld->TickAll();

			verse::test_skeletal_animation* ClientAnimation = TestWorld->FindReplicatedObjectOnClient(ServerAnimation, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client animation not replicated"), ClientAnimation);
			ENTITY_TEST_TRUE(TEXT("Stop should not leave the client playing"), !(bool)ClientAnimation->bPlaying);
		});

		It("Play is idempotent and Pause without Play is a no-op", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh();
			TestWorld->TickAll();

			verse::skeletal_animation_test_event_sink* PlaySink = MakeSink(ServerAnimation->PlayEvent.Get());
			verse::skeletal_animation_test_event_sink* PauseSink = MakeSink(ServerAnimation->PauseEvent.Get());

			ServerAnimation->Play();
			ServerAnimation->Play();
			ENTITY_TEST_TRUE(TEXT("PlayEvent should fire once even when Play() is called twice"), PlaySink->Cpp_SignalCount == 1);

			verse::test_skeletal_animation* OtherAnimation = ServerAddAnimationToMesh();
			TestWorld->TickAll();
			verse::skeletal_animation_test_event_sink* OtherPauseSink = MakeSink(OtherAnimation->PauseEvent.Get());
			OtherAnimation->Pause();
			ENTITY_TEST_TRUE(TEXT("PauseEvent should not fire when pausing an animation that never played"), OtherPauseSink->Cpp_SignalCount == 0);

			// Reference PauseSink so it is clearly retained for the duration of the test.
			ENTITY_TEST_TRUE(TEXT("Original pause sink should not have fired"), PauseSink->Cpp_SignalCount == 0);
		});

		It("GetSeconds advances while playing", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh();
			TestWorld->TickAll();

			ServerAnimation->Play();
			const bool bAdvanced = TestWorld->TickUntil([&]() { return ServerAnimation->GetSeconds() > 0.0; });
			ENTITY_TEST_TRUE(TEXT("GetSeconds should advance past zero while playing"), bAdvanced);
		});

		It("GetSeconds advances on client while playing", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh();
			TestWorld->TickAll();

			ServerAnimation->Play();

			verse::test_skeletal_animation* ClientAnimation = TestWorld->FindReplicatedObjectOnClient(ServerAnimation, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client animation not replicated"), ClientAnimation);
			const bool bAdvanced = TestWorld->TickUntil([&]() { return ClientAnimation->GetSeconds() > 0.0; });
			ENTITY_TEST_TRUE(TEXT("GetSeconds should advance past zero while playing"), bAdvanced);
		});

		It("GetSeconds loops while playing looped", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh({.bIsLooping = true});
			TestWorld->TickAll();

			ServerAnimation->Play();
			int32 MidPointCount = 0;
			double MidPoint = ServerAnimation->EndTime * 0.5;
			double PrevTime = ServerAnimation->GetSeconds();
			const bool bLooped = TestWorld->TickUntil([&]()
			{
				const float Time = ServerAnimation->GetSeconds();
				if (PrevTime <= MidPoint && Time > MidPoint)
				{
					MidPointCount++;
				}
				PrevTime = Time;
				return MidPointCount > 1;
			}, 240);
			ENTITY_TEST_TRUE(TEXT("GetSeconds should advance past halfway point multiple times when while playing looped"), bLooped);
		});

		It("PreFinishEvent returns a listenable and fires for a definite-duration animation", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh();
			TestWorld->TickAll();

			// test_skeletal_animation has Duration == 1.0; a large offset makes the event fire almost immediately.
			TOptional<TInterfaceInstance<verse::listenable>> PreFinish = ServerAnimation->PreFinishEvent(0.95);
			ENTITY_TEST_TRUE(TEXT("PreFinishEvent should return a listenable for a definite-duration animation"), PreFinish.IsSet());

			verse::skeletal_animation_test_event_sink* PreFinishSink = MakeSink(PreFinish.GetValue());

			ServerAnimation->Play();
			const bool bFired = TestWorld->TickUntil([&]() { return PreFinishSink->Cpp_SignalCount >= 1; });
			ENTITY_TEST_TRUE(TEXT("PreFinishEvent should fire before the animation finishes"), bFired);
		});

		It("PreFinishEvent fails for an indefinite (looping) animation", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = ServerAddAnimationToMesh({.bIsLooping = true});
			TestWorld->TickAll();

			TOptional<TInterfaceInstance<verse::listenable>> PreFinish = ServerAnimation->PreFinishEvent(0.1);
			ENTITY_TEST_TRUE(TEXT("PreFinishEvent should return empty for an indefinite-duration animation"), !PreFinish.IsSet());
		});
	});
}

BEGIN_DEFINE_SPEC(FSkeletalAnimation_Easing, "SceneGraph.SkeletalAnimation(EditorOnly).Easing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

struct FTestEntity
{
	verse::entity* Entity = nullptr;
	verse::replication_component* ReplicationComponent = nullptr;
	verse::test_skeletal_mesh_component* MeshComponent = nullptr;
};

FSetupEntityNetTests SetupNetTests;

FTestEntity ServerEntity;
FTestEntity ClientEntity;
uint32 ClientId = 0;
TSharedPtr<UE::Net::FTestWorlds> TestWorld;

verse::simulation_entity* ServerSimulation = nullptr;
verse::simulation_entity* ClientSimulation = nullptr;

TArray<TUniquePtr<UE::Net::FScopedCVarOverrideInt>> TempCVars;

UE::Net::FTestWorldInstance::FContext ServerContext;
UE::Net::FTestWorldInstance::FContext ClientContext;

APawn* ServerPawn = nullptr;

//todo: can be removed when UE-385708 is fixed
TUniquePtr<FEnsureScope> ExpectedEnsureScope;

TArray<TStrongObjectPtr<verse::skeletal_animation_test_event_sink>> Sinks;

// Create an easing_modifier wrapping a new animation as its Target, and add the easing_modifier to the
// server mesh's skeletal stack (the animation is created via the easing_modifier's target chain). The
// stack cancelable token (used to remove the modifier from the stack) is returned via OutCancelable.
verse::easing_modifier* ServerAddEasingModifier(verse::test_skeletal_animation*& OutAnimation, TInterfaceInstance<verse::cancelable>* OutCancelable = nullptr)
{
	UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulation);

	OutAnimation = NewObject<verse::test_skeletal_animation>();
	verse::easing_modifier* EasingModifier = NewObject<verse::easing_modifier>();
	EasingModifier->Target.Init(TInterfaceInstance<verse::modifier>(OutAnimation), EasingModifier);

	TInterfaceInstance<verse::has_skeletal_animation> HasSkeletalAnimation(ServerEntity.MeshComponent);
	auto ModifierStack = HasSkeletalAnimation->GetSkeletalAnimation(verse::FExecutionContext::GetActiveContext());
	TInterfaceInstance<verse::cancelable> Cancelable = verse::FModifierStackTestUtils::AddModifier(*ModifierStack, EasingModifier);
	if (OutCancelable)
	{
		*OutCancelable = Cancelable;
	}
	return EasingModifier;
}

verse::skeletal_animation_test_event_sink* MakeSink(TInterfaceInstance<verse::listenable> Event)
{
	UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulation);
	verse::skeletal_animation_test_event_sink* Sink = NewObject<verse::skeletal_animation_test_event_sink>();
	Sink->SubscribeTo(verse::FExecutionContext::GetActiveContext(), Event);
	Sinks.Add(TStrongObjectPtr<verse::skeletal_animation_test_event_sink>(Sink));
	return Sink;
}

END_DEFINE_SPEC(FSkeletalAnimation_Easing)

void FSkeletalAnimation_Easing::Define()
{
	using namespace UE::Net;

	BeforeEach([this]()
	{
		// Disable false negative that can occur in some environments
		TempCVars.Add(MakeUnique<UE::Net::FScopedCVarOverrideInt>(TEXT("CommonUI.Debug.CheckGameViewportClientValid"), 0));

		// Use world time rather than GetSecondsSinceEpoch as we are running within a 'frame' and the transaction is not exited
		TempCVars.Add(MakeUnique<UE::Net::FScopedCVarOverrideInt>(TEXT("Entity.Modifiers.UseWorldTimeForEntityTimers"), 1));

		// Swallows the replication_component ensure that detects that a replicated physics_scene_component cannot be added to an entity
	    //TODO: Must be removed when UE-385708 is fixed
		AddExpectedMessagePlain(TEXT("already exist on this entity"), EAutomationExpectedMessageFlags::Contains, -1);
		AddExpectedErrorPlain(TEXT("RegisterComponentsToEntity failed to add"), EAutomationExpectedErrorFlags::Contains, -1);
		ExpectedEnsureScope = MakeUnique<FEnsureScope>([](const FEnsureHandlerArgs& Args)
		{
			return Args.Message != nullptr && FCString::Strstr(Args.Message, TEXT("Could not add components to entity")) != nullptr;
		});

		SetupNetTests.BeforeEach();

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());

		UE::Net::FTestWorlds* TestPtr = TestWorld.Get();
		SetupNetTests.OnTestWorldCreated(*TestPtr);

		ClientId = TestWorld->ConnectNewClient();

		ServerContext = TestWorld->Server.GetTestContext();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();

		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
		ClientSimulation = ASimulationEntity::GetRootSimulationEntity(ClientContext.World);

		{
			APlayerController* ServerPC = ServerContext.World->GetFirstPlayerController();
			ENTITY_TEST_NOT_NULL(TEXT("PlayerController not found on the server"), ServerPC);

			ServerPawn = ServerPC->GetPawn();
			ENTITY_TEST_NOT_NULL(TEXT("Client's pawn not found on the server"), ServerPawn);

			TestWorld->MovePlayerToLocation(ClientId, FVector(0.0));
		}

		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulation);
			ServerEntity.Entity = NewObject<verse::entity>(ServerContext.World);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create server entity"), ServerEntity.Entity);

			ServerSimulation->AddEntitiesNative({ ServerEntity.Entity });

			ServerEntity.ReplicationComponent = FEntityAutomationAccess::CreateComponent<verse::replication_component>(ServerEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create replication component on the server entity"), ServerEntity.ReplicationComponent);

			ServerEntity.MeshComponent = FEntityAutomationAccess::CreateComponent<verse::test_skeletal_mesh_component>(ServerEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create mesh component on the server"), ServerEntity.MeshComponent);
		}

		TestWorld->TickAll();

		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ClientSimulation);

			ClientEntity.Entity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity.Entity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create replication component and get the client entity"), ClientEntity.Entity);

			ClientEntity.ReplicationComponent = ClientEntity.Entity->GetComponentByType<verse::replication_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Unable to get the replication component on the client entity"), ClientEntity.ReplicationComponent);

			ClientEntity.MeshComponent = ClientEntity.Entity->GetComponentByType<verse::test_skeletal_mesh_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Unable to get mesh component on the client entity"), ClientEntity.MeshComponent);
		}

		FlushAsyncLoading();
	});

	AfterEach([this]()
	{
		TempCVars.Reset();

		Sinks.Reset();

		if (ServerEntity.Entity)
		{
			ServerEntity.Entity->RemoveFromParent();

			FEntityTestHelpers::RemoveTedsEntityData(ServerEntity.Entity);

			ServerEntity = {};
		}

		if (TestWorld.Get())
		{
			TestWorld->TickAll();
		}

		ClientEntity = {};

		TestWorld = nullptr;

		SetupNetTests.AfterEach();

		ExpectedEnsureScope.Reset();
	});

	Describe("Test skeletal animation easing", [this]()
	{
		It("EaseIn requests an ease-in and fires the ease-in events", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = nullptr;
			verse::easing_modifier* EasingModifier = ServerAddEasingModifier(ServerAnimation);
			TestWorld->TickAll();

			verse::skeletal_animation_test_event_sink* EaseInSink = MakeSink(EasingModifier->EaseInEvent.Get());
			verse::skeletal_animation_test_event_sink* PostEaseInSink = MakeSink(EasingModifier->PostEaseInEvent.Get());

			// A zero-duration window makes the ease-in window collapse so both events fire promptly.
			verse::easing_window Window = EasingModifier->EaseInWindow.Get();
			Window.Duration = 0.0;
			Window.Offset = 0.0;
			EasingModifier->EaseIn(Window);

			// The ease becomes active once the modifier's mass entity has been created (during evaluation).
			const bool bActive = TestWorld->TickUntil([&]() { return EasingModifier->bIsEaseInActive; });
			ENTITY_TEST_TRUE(TEXT("Ease-in should become active after EaseIn()"), bActive);

			const bool bEaseInFired = TestWorld->TickUntil([&]() { return EaseInSink->Cpp_SignalCount != 0 && PostEaseInSink->Cpp_SignalCount != 0; });
			ENTITY_TEST_TRUE(TEXT("EaseInEvent and PostEaseInEvent should fire"), bEaseInFired);
		});

		It("EaseOut requests an ease-out and tears the modifier down via PostEaseOutEvent", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = nullptr;
			verse::easing_modifier* EasingModifier = ServerAddEasingModifier(ServerAnimation);
			TestWorld->TickAll();

			verse::skeletal_animation_test_event_sink* PostEaseOutSink = MakeSink(EasingModifier->PostEaseOutEvent.Get());

			// Ease in first, then ease out with a collapsed window.
			verse::easing_window InWindow = EasingModifier->EaseInWindow.Get();
			InWindow.Duration = 0.0;
			InWindow.Offset = 0.0;
			EasingModifier->EaseIn(InWindow);

			// Let the ease-in take effect before easing out.
			TestWorld->TickUntil([&]() { return EasingModifier->bIsEaseInActive; });

			verse::easing_window OutWindow = EasingModifier->EaseOutWindow.Get();
			OutWindow.Duration = 0.0;
			OutWindow.Offset = 0.0;
			EasingModifier->EaseOut(OutWindow);

			const bool bEaseOutActive = TestWorld->TickUntil([&]() { return EasingModifier->bIsEaseOutActive; });
			ENTITY_TEST_TRUE(TEXT("Ease-out should become active after EaseOut()"), bEaseOutActive);

			const bool bEasedOut = TestWorld->TickUntil([&]() { return PostEaseOutSink->Cpp_SignalCount != 0; });
			ENTITY_TEST_TRUE(TEXT("PostEaseOutEvent should fire"), bEasedOut);
		});

		It("EaseIn(window) overload overrides the ease-in window data", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = nullptr;
			verse::easing_modifier* EasingModifier = ServerAddEasingModifier(ServerAnimation);
			TestWorld->TickAll();

			verse::easing_window Window = EasingModifier->EaseInWindow.Get();
			Window.Duration = 0.25;
			Window.Offset = 0.1;
			EasingModifier->EaseIn(Window);

			ENTITY_TEST_TRUE(TEXT("EaseIn(window) should store the supplied duration"), FMath::IsNearlyEqual(EasingModifier->ClientData.SampledEaseInDuration, 0.25));
			ENTITY_TEST_TRUE(TEXT("EaseIn(window) should store the supplied offset"), FMath::IsNearlyEqual(EasingModifier->ClientData.SampledEaseInOffset, 0.1));
		});

		It("EaseOut(window) overload overrides the ease-out window data", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = nullptr;
			verse::easing_modifier* EasingModifier = ServerAddEasingModifier(ServerAnimation);
			TestWorld->TickAll();

			verse::easing_window Window = EasingModifier->EaseOutWindow.Get();
			Window.Duration = 0.3;
			Window.Offset = 0.05;
			EasingModifier->EaseOut(Window);

			ENTITY_TEST_TRUE(TEXT("EaseOut(window) should store the supplied duration"), FMath::IsNearlyEqual(EasingModifier->ClientData.SampledEaseOutDuration, 0.3));
			ENTITY_TEST_TRUE(TEXT("EaseOut(window) should store the supplied offset"), FMath::IsNearlyEqual(EasingModifier->ClientData.SampledEaseOutOffset, 0.05));
		});

		It("Play + EaseIn ease-in request replicates to the client", [this]()
		{
			verse::test_skeletal_animation* ServerAnimation = nullptr;
			verse::easing_modifier* EasingModifier = ServerAddEasingModifier(ServerAnimation);
			TestWorld->TickAll();

			ServerAnimation->Play();
			EasingModifier->EaseIn();

			TestWorld->TickAll();

			verse::easing_modifier* ClientEasingModifier = TestWorld->FindReplicatedObjectOnClient(EasingModifier, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Easing modifier should replicate to the client"), ClientEasingModifier);
			const bool bClientEasedIn = TestWorld->TickUntil([&]() { return ClientEasingModifier->bIsEaseInActive; });
			ENTITY_TEST_TRUE(TEXT("Ease-in request should replicate and activate on the client"), bClientEasedIn);
		});
	});
}

} // end namespace FEntityTest

#endif // #if WITH_AUTOMATION_WORKER && WITH_DEV_AUTOMATION_TESTS
#endif // #if WITH_EDITOR