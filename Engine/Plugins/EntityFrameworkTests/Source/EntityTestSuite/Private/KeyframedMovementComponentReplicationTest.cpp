// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "KeyframedMovementComponent.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "TransformEntityComponent.h"

#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "SpatialMath/Transform.h"
#include "Tests/NetTestHelpers.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

BEGIN_DEFINE_SPEC(FEntityReplication_KeyframedMovementComponent, "SceneGraph.Replication(EditorOnly).KeyframedMovementComponent", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	struct FTestEntity
	{
		verse::entity* Entity = nullptr;
		verse::transform_component* TransformComponent = nullptr;
		verse::keyframed_movement_component* KeyframedMovementComponent = nullptr;

		FTransform GetLocalTransform() const
		{
			return TransformComponent ? TransformComponent->GetLocalFTransform() : FTransform::Identity;
		}
	};

	FSetupEntityNetTests SetupNetTests;

	uint32 ClientId = 0;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;

	verse::simulation_entity* ServerSimulation = nullptr;

	const FTransform StartTransform{ FVector(100.0, 0.0, 0.0) };
	const FTransform MovedTransform{ FVector(0.0, 50.0, 0.0) };

	static constexpr double KeyframeDurationSeconds = 2.0;
	static constexpr int32 TicksWhilePlaying = 10;
	static constexpr int32 TicksToSettle = 10;

	FTestEntity CreateServerEntity(verse::entity* Parent, const FTransform& InitialLocalTransform)
	{
		FTestEntity Result;
		Result.Entity = NewObject<verse::entity>(ServerContext.World);
		Result.Entity->CreateComponentNative<verse::replication_component>();
		Result.TransformComponent = Result.Entity->GetOrCreateComponentByType<verse::transform_component>();
		Result.TransformComponent->SetLocalFTransform(InitialLocalTransform);
		Result.KeyframedMovementComponent = Result.Entity->CreateComponentNative<verse::keyframed_movement_component>();

		Parent->AddEntitiesNative({ Result.Entity });

		return Result;
	}

	FTestEntity FindClientEntity(const FTestEntity& ServerEntity, uint32 InClientId) const
	{
		FTestEntity Result;
		Result.Entity = TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerEntity.Entity, InClientId);
		if (Result.Entity)
		{
			Result.TransformComponent = Result.Entity->GetComponentByType<verse::transform_component>();
			Result.KeyframedMovementComponent = Result.Entity->GetComponentByType<verse::keyframed_movement_component>();
		}
		return Result;
	}

	TArray<TNonNullPtr<verse::keyframed_movement_delta>> MakeForwardKeyframes(verse::entity* Owner, double DurationSeconds = KeyframeDurationSeconds) const
	{
		verse::keyframed_movement_delta* Delta = NewObject<verse::keyframed_movement_delta>(Owner);
		Delta->Transform.Init(VerseSpatialMath::CreateFromFTransform(FTransform(FQuat::Identity, FVector(1000.0, 0.0, 0.0), FVector::ZeroVector)), Delta);
		Delta->Duration.Init(DurationSeconds, Delta);
		Delta->Easing.Init(NewObject<verse::linear_easing_function>(Delta), Delta);

		TArray<TNonNullPtr<verse::keyframed_movement_delta>> Keyframes;
		Keyframes.Emplace(Delta);
		return Keyframes;
	}

	void PlayLooping(const FTestEntity& ServerEntity)
	{
		verse::loop_keyframed_movement_playback_mode* PlaybackMode = NewObject<verse::loop_keyframed_movement_playback_mode>(ServerEntity.Entity);

		ServerEntity.KeyframedMovementComponent->SetKeyframes(MakeForwardKeyframes(ServerEntity.Entity), TNonNullPtr<verse::keyframed_movement_playback_mode>(PlaybackMode));
		ServerEntity.KeyframedMovementComponent->Play();
	}

	template<typename PlaybackModeType>
	void PlayWithKeyframeDuration(const FTestEntity& ServerEntity, double DurationSeconds)
	{
		PlaybackModeType* PlaybackMode = NewObject<PlaybackModeType>(ServerEntity.Entity);

		/** The component warns of a negative duration as it uses 0.0 instead. */
		if (DurationSeconds < 0.0)
		{
			AddExpectedMessagePlain(TEXT("has invalid duration"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		}
		ServerEntity.KeyframedMovementComponent->SetKeyframes(MakeForwardKeyframes(ServerEntity.Entity, DurationSeconds), TNonNullPtr<verse::keyframed_movement_playback_mode>(PlaybackMode));
		ServerEntity.KeyframedMovementComponent->Play();
	}

	/**
	 * Plays a single keyframe of the given duration and checks that the server and the client both keep playing
	 * and hold ExpectedTransform. A zero-length repeating animation holds a single pose rather than advancing.
	 */
	template<typename PlaybackModeType>
	void TestAnimationWithKeyframeDuration(double DurationSeconds, const FTransform& ExpectedTransform)
	{
		FTestEntity ServerEntity = CreateServerEntity(ServerSimulation, StartTransform);

		TestWorld->TickAll();

		FTestEntity ClientEntity = FindClientEntity(ServerEntity, ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("Client entity exists"), ClientEntity.Entity);
		ENTITY_TEST_NOT_NULL(TEXT("Client transform component exists"), ClientEntity.TransformComponent);
		ENTITY_TEST_NOT_NULL(TEXT("Client keyframed movement component exists"), ClientEntity.KeyframedMovementComponent);

		// From here on only the client's own animation tick can move the client entity.
		ServerEntity.TransformComponent->DisableTransformReplication();

		PlayWithKeyframeDuration<PlaybackModeType>(ServerEntity, DurationSeconds);

		TestWorld->TickAll(TicksWhilePlaying);

		ENTITY_TEST_TRUE(TEXT("Server animation is still playing"), ServerEntity.KeyframedMovementComponent->IsPlaying().IsSet());
		ENTITY_TEST_TRUE(TEXT("Client animation is playing"), ClientEntity.KeyframedMovementComponent->IsPlaying().IsSet());
		ENTITY_TEST_TRUE(TEXT("Server holds the expected pose"), ServerEntity.GetLocalTransform().Equals(ExpectedTransform));
		ENTITY_TEST_TRUE(TEXT("Client holds the expected pose"), ClientEntity.GetLocalTransform().Equals(ExpectedTransform));
	}

	FTransform PlayThenStop(const FTestEntity& ServerEntity)
	{
		verse::oneshot_keyframed_movement_playback_mode* PlaybackMode = NewObject<verse::oneshot_keyframed_movement_playback_mode>(ServerEntity.Entity);

		ServerEntity.KeyframedMovementComponent->SetKeyframes(MakeForwardKeyframes(ServerEntity.Entity), TNonNullPtr<verse::keyframed_movement_playback_mode>(PlaybackMode));
		ServerEntity.KeyframedMovementComponent->Play();

		TestWorld->TickAll(TicksWhilePlaying);

		ServerEntity.KeyframedMovementComponent->Stop(0.0);

		return ServerEntity.GetLocalTransform();
	}

	FTransform PlayOneShotToEnd(const FTestEntity& ServerEntity)
	{
		verse::oneshot_keyframed_movement_playback_mode* PlaybackMode = NewObject<verse::oneshot_keyframed_movement_playback_mode>(ServerEntity.Entity);

		ServerEntity.KeyframedMovementComponent->SetKeyframes(MakeForwardKeyframes(ServerEntity.Entity), TNonNullPtr<verse::keyframed_movement_playback_mode>(PlaybackMode));
		ServerEntity.KeyframedMovementComponent->Play();

		const float TickDeltaSeconds = TestWorld->GetTickDeltaSeconds();
		const int32 MaxTicks = FMath::CeilToInt32(2.0 * KeyframeDurationSeconds / TickDeltaSeconds);
		TestWorld->TickAllUntil([&ServerEntity]()
		{
			return !ServerEntity.KeyframedMovementComponent->IsPlaying().IsSet();
		}, TickDeltaSeconds, MaxTicks);

		return ServerEntity.GetLocalTransform();
	}

	bool IsEntityOnClient(const FTestEntity& ServerEntity) const
	{
		return TestWorld->DoesReplicatedObjectExistOnClient(ServerEntity.Entity, ClientId);
	}

END_DEFINE_SPEC(FEntityReplication_KeyframedMovementComponent)

void FEntityReplication_KeyframedMovementComponent::Define()
{
	using namespace UE::Net;

	BeforeEach([this]()
	{
		SetupNetTests.BeforeEach();

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());
		SetupNetTests.OnTestWorldCreated(*TestWorld.Get());

		ClientId = TestWorld->ConnectNewClient();

		ServerContext = TestWorld->Server.GetTestContext();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();

		// Change the netdriver relevant timeout from 5secs to 1 frame so relevancy is lost as soon as an entity is culled.
		ServerContext.NetDriver->RelevantTimeout = TestWorld->GetTickDeltaSeconds();

		TestWorld->MovePlayerToLocation(ClientId, FVector::ZeroVector);

		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
	});

	AfterEach([this]()
	{
		TestWorld = nullptr;
		ServerSimulation = nullptr;

		SetupNetTests.AfterEach();
	});

	Describe("Cached HaltAt command", [this]()
	{
		It("Is applied on a client that was present when the animation stopped", [this]()
		{
			FTestEntity ServerEntity = CreateServerEntity(ServerSimulation, StartTransform);

			TestWorld->TickAll();

			FTestEntity ClientEntity = FindClientEntity(ServerEntity, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client entity exists"), ClientEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Client transform component exists"), ClientEntity.TransformComponent);
			ENTITY_TEST_NOT_NULL(TEXT("Client keyframed movement component exists"), ClientEntity.KeyframedMovementComponent);
			ENTITY_TEST_TRUE(TEXT("Client starts at the replicated transform"), ClientEntity.GetLocalTransform().Equals(StartTransform));

			// From here on the only thing that can move the client entity is the keyframed movement component's own replicated commands.
			ServerEntity.TransformComponent->DisableTransformReplication();

			const FTransform HaltTransform = PlayThenStop(ServerEntity);
			ENTITY_TEST_FALSE(TEXT("Animation moved the server entity before it was stopped"), HaltTransform.Equals(StartTransform));

			TestWorld->TickAllUntil([&ClientEntity, &HaltTransform]()
			{
				return ClientEntity.GetLocalTransform().Equals(HaltTransform);
			});

			ENTITY_TEST_TRUE(TEXT("Client halted at the server's halt transform through the HaltAt command"), ClientEntity.GetLocalTransform().Equals(HaltTransform));

			// A direct move on the server does not reach the client, which proves the halt transform above came from the keyframed movement component.
			ServerEntity.TransformComponent->SetLocalFTransform(MovedTransform);

			TestWorld->TickAll(TicksToSettle);

			ENTITY_TEST_TRUE(TEXT("Client stays at the halt transform while transform replication is disabled"), ClientEntity.GetLocalTransform().Equals(HaltTransform));
		});

		It("Does not override the replicated transform on a join in progress client", [this]()
		{
			FTestEntity ServerEntity = CreateServerEntity(ServerSimulation, StartTransform);

			TestWorld->TickAll();

			const FTransform HaltTransform = PlayThenStop(ServerEntity);
			ENTITY_TEST_FALSE(TEXT("Halt transform differs from the transform the entity is moved to afterwards"), HaltTransform.Equals(MovedTransform));

			// Let the connected client process the HaltAt before the entity is moved again.
			TestWorld->TickAll(TicksToSettle);

			// Move the halted entity directly. This is the change a stale HaltAt must not undo.
			ServerEntity.TransformComponent->SetLocalFTransform(MovedTransform);

			TestWorld->TickAll();

			FTestEntity ClientEntity = FindClientEntity(ServerEntity, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client entity exists"), ClientEntity.Entity);
			ENTITY_TEST_TRUE(TEXT("Connected client follows the direct move"), ClientEntity.GetLocalTransform().Equals(MovedTransform));

			// A client joining now receives the cached HaltAt together with the entity's initial replicated state.
			const int32 JipClientId = TestWorld->ConnectNewClient();
			TestWorld->MovePlayerToLocation(JipClientId, FVector::ZeroVector);

			TestWorld->TickAll(TicksToSettle);

			FTestEntity JipClientEntity = FindClientEntity(ServerEntity, JipClientId);
			ENTITY_TEST_NOT_NULL(TEXT("JIP client entity exists"), JipClientEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("JIP client keyframed movement component exists"), JipClientEntity.KeyframedMovementComponent);
			ENTITY_TEST_FALSE(TEXT("JIP client did not apply the stale halt transform"), JipClientEntity.GetLocalTransform().Equals(HaltTransform));
			ENTITY_TEST_TRUE(TEXT("JIP client is at the replicated transform"), JipClientEntity.GetLocalTransform().Equals(MovedTransform));

			ENTITY_TEST_TRUE(TEXT("Connected client is still at the replicated transform"), ClientEntity.GetLocalTransform().Equals(MovedTransform));
		});

		It("Does not override the replicated transform when the entity becomes relevant again", [this]()
		{
			FTestEntity ServerEntity = CreateServerEntity(ServerSimulation, StartTransform);

			TestWorld->TickAll();

			ENTITY_TEST_TRUE(TEXT("Client entity exists"), IsEntityOnClient(ServerEntity));

			const FTransform HaltTransform = PlayThenStop(ServerEntity);
			ENTITY_TEST_FALSE(TEXT("Halt transform differs from the transform the entity is moved to afterwards"), HaltTransform.Equals(MovedTransform));

			// Let the connected client process the HaltAt before the entity is culled.
			TestWorld->TickAll(TicksToSettle);

			// Cull the entity for the client by moving it far away with a short cull distance.
			const double NetCullDistance = 100.0;
			ServerEntity.Entity->GetComponentByType<verse::replication_component>()->SetNetCullDistance(NetCullDistance);
			ServerEntity.TransformComponent->SetLocalFTransform(FTransform{ FVector(10.0 * NetCullDistance, 0.0, 0.0) });

			TestWorld->TickAllUntil([this, &ServerEntity]()
			{
				return !IsEntityOnClient(ServerEntity);
			});

			ENTITY_TEST_FALSE(TEXT("Client entity was culled"), IsEntityOnClient(ServerEntity));

			// Bring the entity back into range at a transform that differs from where it halted.
			ServerEntity.TransformComponent->SetLocalFTransform(MovedTransform);

			TestWorld->TickAllUntil([this, &ServerEntity]()
			{
				return IsEntityOnClient(ServerEntity);
			});

			TestWorld->TickAll(TicksToSettle);

			FTestEntity ClientEntity = FindClientEntity(ServerEntity, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client entity is relevant again"), ClientEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Client keyframed movement component exists"), ClientEntity.KeyframedMovementComponent);
			ENTITY_TEST_FALSE(TEXT("Client did not apply the stale halt transform"), ClientEntity.GetLocalTransform().Equals(HaltTransform));
			ENTITY_TEST_TRUE(TEXT("Client is at the replicated transform"), ClientEntity.GetLocalTransform().Equals(MovedTransform));
		});

		It("Does not override the replicated transform when the entity is re-added under a different parent", [this]()
		{
			verse::entity* ServerParentA = NewObject<verse::entity>(ServerContext.World, TEXT("ParentA"));
			ServerParentA->CreateComponentNative<verse::replication_component>();
			verse::entity* ServerParentB = NewObject<verse::entity>(ServerContext.World, TEXT("ParentB"));
			ServerParentB->CreateComponentNative<verse::replication_component>();
			ServerSimulation->AddEntitiesNative({ ServerParentA, ServerParentB });

			FTestEntity ServerEntity = CreateServerEntity(ServerParentA, StartTransform);

			// Keep the entity alive while it is out of the graph.
			TStrongObjectPtr<verse::entity> StrongServerEntity(ServerEntity.Entity);

			TestWorld->TickAll();

			// A detached server entity has no world, so the client side has to be polled through the instance that exists now.
			const TWeakObjectPtr<verse::entity> WeakClientEntityBeforeRemoval = FindClientEntity(ServerEntity, ClientId).Entity;
			ENTITY_TEST_TRUE(TEXT("Client entity exists"), WeakClientEntityBeforeRemoval.IsValid());

			const FTransform HaltTransform = PlayThenStop(ServerEntity);
			ENTITY_TEST_FALSE(TEXT("Halt transform differs from the transform the entity is moved to afterwards"), HaltTransform.Equals(MovedTransform));

			// Let the connected client process the HaltAt before the entity leaves the graph.
			TestWorld->TickAll(TicksToSettle);

			// Take the entity out of the graph so the client tears down its instance.
			ServerEntity.Entity->RemoveFromParent();

			TestWorld->TickAllUntil([&WeakClientEntityBeforeRemoval]()
			{
				return !WeakClientEntityBeforeRemoval.IsValid() || !WeakClientEntityBeforeRemoval->IsInitialized();
			});

			ENTITY_TEST_TRUE(TEXT("Client entity was removed"), !WeakClientEntityBeforeRemoval.IsValid() || !WeakClientEntityBeforeRemoval->IsInitialized());

			// Move the entity while it is detached, then add it back under the other parent.
			ServerEntity.TransformComponent->SetLocalFTransform(MovedTransform);
			ServerParentB->AddEntitiesNative({ ServerEntity.Entity });

			TestWorld->TickAll(TicksToSettle);

			FTestEntity ClientEntity = FindClientEntity(ServerEntity, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client entity exists again"), ClientEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Client keyframed movement component exists"), ClientEntity.KeyframedMovementComponent);
			ENTITY_TEST_TRUE(TEXT("Client entity is under the new parent"), ClientEntity.Entity->GetParentNative() == TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerParentB, ClientId));
			ENTITY_TEST_FALSE(TEXT("Client did not apply the stale halt transform"), ClientEntity.GetLocalTransform().Equals(HaltTransform));
			ENTITY_TEST_TRUE(TEXT("Client is at the replicated transform"), ClientEntity.GetLocalTransform().Equals(MovedTransform));
		});
	});

	Describe("Cached PlayFrom command", [this]()
	{
		It("Does not override the replicated transform when the entity of a finished one-shot is re-added under a different parent", [this]()
		{
			verse::entity* ServerParentA = NewObject<verse::entity>(ServerContext.World, TEXT("ParentA"));
			ServerParentA->CreateComponentNative<verse::replication_component>();
			verse::entity* ServerParentB = NewObject<verse::entity>(ServerContext.World, TEXT("ParentB"));
			ServerParentB->CreateComponentNative<verse::replication_component>();
			ServerSimulation->AddEntitiesNative({ ServerParentA, ServerParentB });

			FTestEntity ServerEntity = CreateServerEntity(ServerParentA, StartTransform);

			// Keep the entity alive while it is out of the graph.
			TStrongObjectPtr<verse::entity> StrongServerEntity(ServerEntity.Entity);

			TestWorld->TickAll();

			// A detached server entity has no world, so the client side has to be polled through the instance that exists now.
			const TWeakObjectPtr<verse::entity> WeakClientEntityBeforeRemoval = FindClientEntity(ServerEntity, ClientId).Entity;
			ENTITY_TEST_TRUE(TEXT("Client entity exists"), WeakClientEntityBeforeRemoval.IsValid());

			// A one-shot that finishes on its own sends no HaltAt, so the PlayFrom stays cached as the component's last command.
			const FTransform EndTransform = PlayOneShotToEnd(ServerEntity);
			ENTITY_TEST_FALSE(TEXT("One-shot finished on the server"), ServerEntity.KeyframedMovementComponent->IsPlaying().IsSet());
			ENTITY_TEST_FALSE(TEXT("Animation moved the server entity before it finished"), EndTransform.Equals(StartTransform));
			ENTITY_TEST_FALSE(TEXT("End transform differs from the transform the entity is moved to afterwards"), EndTransform.Equals(MovedTransform));

			// Let the connected client finish the animation before the entity leaves the graph.
			TestWorld->TickAll(TicksToSettle);

			// Take the entity out of the graph so the client tears down its instance.
			ServerEntity.Entity->RemoveFromParent();

			TestWorld->TickAllUntil([&WeakClientEntityBeforeRemoval]()
			{
				return !WeakClientEntityBeforeRemoval.IsValid() || !WeakClientEntityBeforeRemoval->IsInitialized();
			});

			ENTITY_TEST_TRUE(TEXT("Client entity was removed"), !WeakClientEntityBeforeRemoval.IsValid() || !WeakClientEntityBeforeRemoval->IsInitialized());

			// Move the entity while it is detached, then add it back under the other parent.
			ServerEntity.TransformComponent->SetLocalFTransform(MovedTransform);
			ServerParentB->AddEntitiesNative({ ServerEntity.Entity });

			TestWorld->TickAll(TicksToSettle);

			FTestEntity ClientEntity = FindClientEntity(ServerEntity, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client entity exists again"), ClientEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Client keyframed movement component exists"), ClientEntity.KeyframedMovementComponent);
			ENTITY_TEST_TRUE(TEXT("Client entity is under the new parent"), ClientEntity.Entity->GetParentNative() == TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerParentB, ClientId));
			ENTITY_TEST_FALSE(TEXT("Client did not apply the finished animation's last keyframe"), ClientEntity.GetLocalTransform().Equals(EndTransform));
			ENTITY_TEST_TRUE(TEXT("Client is at the replicated transform"), ClientEntity.GetLocalTransform().Equals(MovedTransform));
		});
	});

	Describe("Animation tick", [this]()
	{
		It("Keeps playing on a client whose entity ends and begins simulation again", [this]()
		{
			FTestEntity ServerEntity = CreateServerEntity(ServerSimulation, StartTransform);

			TestWorld->TickAll();

			FTestEntity ClientEntity = FindClientEntity(ServerEntity, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client entity exists"), ClientEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Client transform component exists"), ClientEntity.TransformComponent);
			ENTITY_TEST_NOT_NULL(TEXT("Client keyframed movement component exists"), ClientEntity.KeyframedMovementComponent);

			// From here on only the client's own animation tick can move the client entity.
			ServerEntity.TransformComponent->DisableTransformReplication();

			PlayLooping(ServerEntity);

			TestWorld->TickAll(TicksWhilePlaying);

			const FTransform BeforeCycle = ClientEntity.GetLocalTransform();
			ENTITY_TEST_FALSE(TEXT("Client animates after receiving the play command"), BeforeCycle.Equals(StartTransform));

			// The lifecycle an entity goes through when it changes simulation scope; the server sends no new command.
			FEntityAutomationAccess::NotifyEndSimulation(ClientEntity.Entity);
			FEntityAutomationAccess::NotifyBeginSimulation(ClientEntity.Entity);

			TestWorld->TickAll(TicksWhilePlaying);

			const FTransform AfterCycle = ClientEntity.GetLocalTransform();
			ENTITY_TEST_FALSE(TEXT("Client keeps animating after its entity begins simulation again"), AfterCycle.Equals(BeforeCycle));

			TestWorld->TickAll(TicksWhilePlaying);

			ENTITY_TEST_FALSE(TEXT("Client is still animating"), ClientEntity.GetLocalTransform().Equals(AfterCycle));
		});
	});

	Describe("Client server time estimate", [this]()
	{
		It("Does not seek before the start of the animation when the estimate steps back", [this]()
		{
			FTestEntity ServerEntity = CreateServerEntity(ServerSimulation, StartTransform);

			TestWorld->TickAll();

			FTestEntity ClientEntity = FindClientEntity(ServerEntity, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client entity exists"), ClientEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Client keyframed movement component exists"), ClientEntity.KeyframedMovementComponent);

			AGameStateBase* ClientGameState = ClientContext.World->GetGameState();
			ENTITY_TEST_NOT_NULL(TEXT("Client game state exists"), ClientGameState);

			// ServerWorldTimeSecondsDelta is protected; it is what OnRep_ReplicatedWorldTimeSecondsDouble moves when it corrects the client's estimate.
			FFloatProperty* ServerWorldTimeDeltaProperty = FindFProperty<FFloatProperty>(AGameStateBase::StaticClass(), "ServerWorldTimeSecondsDelta");
			ENTITY_TEST_NOT_NULL(TEXT("ServerWorldTimeSecondsDelta property exists"), ServerWorldTimeDeltaProperty);

			// From here on only the client's own animation tick can move the client entity.
			ServerEntity.TransformComponent->DisableTransformReplication();

			PlayLooping(ServerEntity);

			TestWorld->TickAllUntil([&ClientEntity]()
			{
				return ClientEntity.KeyframedMovementComponent->IsPlaying().IsSet();
			});
			ENTITY_TEST_TRUE(TEXT("Client applied the play command"), ClientEntity.KeyframedMovementComponent->IsPlaying().IsSet());

			// Pull the estimate back further than the time played so far, as a downward correction does just after a play from the start.
			// Seeking to a negative time trips the ensures in SeekTo and InterpolateAndApply, which fail this test.
			const float ServerWorldTimeDelta = ServerWorldTimeDeltaProperty->GetPropertyValue_InContainer(ClientGameState);
			ServerWorldTimeDeltaProperty->SetPropertyValue_InContainer(ClientGameState, ServerWorldTimeDelta - static_cast<float>(KeyframeDurationSeconds));

			TestWorld->TickAll();

			ENTITY_TEST_TRUE(TEXT("Client animation is still playing"), ClientEntity.KeyframedMovementComponent->IsPlaying().IsSet());
			ENTITY_TEST_TRUE(TEXT("Client holds the start of the animation"), ClientEntity.GetLocalTransform().Equals(StartTransform));
		});
	});

	Describe("Invalid keyframe durations", [this]()
	{
		// Zero-length animations hold one pose: a loop the end of its first keyframe, a ping-pong the start pose.
		const FTransform EndOfFirstKeyframe(StartTransform.GetTranslation() + FVector(1000.0, 0.0, 0.0));

		It("Loops keyframes whose durations are all zero", [this, EndOfFirstKeyframe]()
		{
			TestAnimationWithKeyframeDuration<verse::loop_keyframed_movement_playback_mode>(0.0, EndOfFirstKeyframe);
		});

		It("Loops keyframes with a negative total duration", [this, EndOfFirstKeyframe]()
		{
			TestAnimationWithKeyframeDuration<verse::loop_keyframed_movement_playback_mode>(-1.0, EndOfFirstKeyframe);
		});

		It("Ping-pongs keyframes with a negative total duration", [this]()
		{
			TestAnimationWithKeyframeDuration<verse::pingpong_keyframed_movement_playback_mode>(-1.0, StartTransform);
		});
	});
}

}

#endif //WITH_AUTOMATION_WORKER
#endif //WITH_EDITOR
