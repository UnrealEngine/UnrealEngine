// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CapsuleMeshEntityComponent.h"
#include "Entity.h"
#include "EntityReplicationUtil.h"
#include "EntityTestUtils.h"
#include "MeshEntityComponent.h"
#include "Origin.h"
#include "ParticleSystemEntityComponent.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "SoundComponent.h"
#include "TransformEntityComponent.h"

#include "Misc/AutomationTest.h"
#include "Tests/NetTestHelpers.h"
#include "UObject/CoreNet.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

BEGIN_DEFINE_SPEC(FEntityReplication_ComponentPushModel, "SceneGraph.Replication(EditorOnly).ComponentPushModel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	TSharedPtr<UE::Net::FTestWorlds> TestWorld;
	uint32 ClientId = 0;
	UWorld* ServerWorld = nullptr;

	/** Push model CVars are read when descriptors are built, so set them before calling this. */
	void CreateWorlds()
	{
		SetupNetTests.AddTempCVar(TEXT("net.IsPushModelEnabled"), 1);

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());
		SetupNetTests.OnTestWorldCreated(*TestWorld.Get());

		ClientId = TestWorld->ConnectNewClient();
		TestWorld->MovePlayerToLocation(ClientId, FVector(0.0));
		ServerWorld = TestWorld->Server.GetTestContext().World;
	}

	/** Spawns a replicated entity with a transform and a component of the given class. InitComponent runs before the entity joins the simulation. */
	verse::component* SpawnComponent(UClass* ComponentClass, TFunctionRef<void(verse::component&)> InitComponent)
	{
		verse::entity* Entity = NewObject<verse::entity>(ServerWorld);
		Entity->GetOrCreateComponentByType<verse::transform_component>();
		Entity->GetOrCreateComponentByType<verse::replication_component>();

		verse::component* Component = Entity->GetOrCreateComponentByType(TSubclassOf<verse::component>(ComponentClass));
		if (Component)
		{
			InitComponent(*Component);
		}

		ASimulationEntity::GetRootSimulationEntity(ServerWorld)->AddEntitiesNative({ Entity });
		return Component;
	}

	verse::component* SpawnComponent(UClass* ComponentClass)
	{
		return SpawnComponent(ComponentClass, [](verse::component&) {});
	}

	template<typename T>
	T* WaitForClientObject(T* ServerObject)
	{
		const bool bReplicated = TestWorld->TickUntil([this, ServerObject]()
		{
			return TestWorld->DoesReplicatedObjectExistOnClient(ServerObject, ClientId);
		});
		return bReplicated ? TestWorld->FindReplicatedObjectOnClient(ServerObject, ClientId) : nullptr;
	}

	static bool HasNetPushId(const UObject* Object)
	{
		return Object->GetNetPushIdDynamic() != uint64(int64(INDEX_NONE));
	}

	/** Replicated properties declared on Class itself. */
	static TArray<const FProperty*> GetDeclaredNetProperties(const UClass* Class)
	{
		TArray<const FProperty*> NetProperties;
		for (TFieldIterator<FProperty> It(Class, EFieldIteratorFlags::ExcludeSuper); It; ++It)
		{
			if (It->HasAnyPropertyFlags(CPF_Net))
			{
				NetProperties.Add(*It);
			}
		}
		return NetProperties;
	}

	/** Native Verse property names can be mangled, so match the end of the name. */
	static const FProperty* FindNetPropertyBySuffix(const UClass* Class, const TCHAR* VerseName)
	{
		for (TFieldIterator<FProperty> It(Class); It; ++It)
		{
			if (It->HasAnyPropertyFlags(CPF_Net) && It->GetName().EndsWith(VerseName))
			{
				return *It;
			}
		}
		return nullptr;
	}

	static bool HasSameValue(const FProperty& Property, const UObject* ServerObject, const UObject* ClientObject)
	{
		return Property.Identical(Property.ContainerPtrToValuePtr<void>(ServerObject), Property.ContainerPtrToValuePtr<void>(ClientObject));
	}

	/** Checks that each replicated property declared on DeclaringClass is registered on the ObjectClass default object with the expected push flag. */
	void TestDeclaredPropertiesRegistration(UClass* ObjectClass, const UClass* DeclaringClass, bool bExpectPushBased)
	{
		ObjectClass->SetUpRuntimeReplicationData();

		TArray<FLifetimeProperty> LifetimeProps;
		ObjectClass->GetDefaultObject()->GetLifetimeReplicatedProps(LifetimeProps);

		const TArray<const FProperty*> NetProperties = GetDeclaredNetProperties(DeclaringClass);
		TestTrue(FString::Printf(TEXT("%s declares replicated properties"), *DeclaringClass->GetName()), NetProperties.Num() > 0);

		for (const FProperty* Property : NetProperties)
		{
			const FLifetimeProperty* LifetimeProperty = LifetimeProps.FindByPredicate([Property](const FLifetimeProperty& Registered) { return Registered.RepIndex == Property->RepIndex; });
			const bool bIsPushBased = LifetimeProperty && LifetimeProperty->bIsPushBased;
			TestEqual(FString::Printf(TEXT("%s on %s is push-based"), *Property->GetName(), *ObjectClass->GetName()), bIsPushBased, bExpectPushBased);
		}
	}

	void TestConvertedClassesRegistration(bool bExpectPushBased)
	{
		TestDeclaredPropertiesRegistration(verse::transform_component::StaticClass(), verse::transform_component::StaticClass(), bExpectPushBased);
		TestDeclaredPropertiesRegistration(verse::mesh_component::StaticClass(), verse::mesh_component::StaticClass(), bExpectPushBased);
		TestDeclaredPropertiesRegistration(verse::sound_component::StaticClass(), verse::sound_component::StaticClass(), bExpectPushBased);
		TestDeclaredPropertiesRegistration(verse::particle_system_component::StaticClass(), verse::particle_system_component::StaticClass(), bExpectPushBased);
	}

END_DEFINE_SPEC(FEntityReplication_ComponentPushModel)

void FEntityReplication_ComponentPushModel::Define()
{
	BeforeEach([this]()
	{
		SetupNetTests.BeforeEach();
	});

	AfterEach([this]()
	{
		ServerWorld = nullptr;

		if (TestWorld.IsValid())
		{
			TestWorld->TickAll();
		}

		TestWorld = nullptr;
		SetupNetTests.AfterEach();
	});

	Describe("Registration", [this]()
	{
		It("Registers the replicated properties of the converted components push-based", [this]()
		{
			TestConvertedClassesRegistration(true);

			TArray<FLifetimeProperty> LifetimeProps;
			GetDefault<verse::transform_component>()->GetLifetimeReplicatedProps(LifetimeProps);
			const FProperty* LocalTransformProperty = FindNetPropertyBySuffix(verse::transform_component::StaticClass(), TEXT("LocalTransformInternal"));
			ENTITY_TEST_NOT_NULL(TEXT("LocalTransformInternal property"), LocalTransformProperty);
			const FLifetimeProperty* LocalTransformLifetimeProperty = LifetimeProps.FindByPredicate([LocalTransformProperty](const FLifetimeProperty& Registered) { return Registered.RepIndex == LocalTransformProperty->RepIndex; });
			ENTITY_TEST_NOT_NULL(TEXT("LocalTransformInternal registration"), LocalTransformLifetimeProperty);
			ENTITY_TEST_EQUAL(TEXT("LocalTransformInternal keeps its custom condition"), LocalTransformLifetimeProperty->Condition, COND_Custom);
		});

		It("Leaves the properties of native subclasses to their own registration", [this]()
		{
			TestDeclaredPropertiesRegistration(verse::capsule_mesh_component::StaticClass(), verse::mesh_component::StaticClass(), true);
			TestDeclaredPropertiesRegistration(verse::capsule_mesh_component::StaticClass(), verse::capsule_mesh_component::StaticClass(), false);
		});

		It("Registers nothing push-based on the converted components when Entity.Net.MakeVerseComponentPropertiesPushModel is disabled", [this]()
		{
			SetupNetTests.AddTempCVar(TEXT("Entity.Net.MakeVerseComponentPropertiesPushModel"), 0);

			TestConvertedClassesRegistration(false);
		});
	});

	Describe("Transform", [this]()
	{
		It("Replicates local transform changes", [this]()
		{
			CreateWorlds();

			verse::transform_component* ServerTransform = Cast<verse::transform_component>(SpawnComponent(verse::transform_component::StaticClass()));
			ENTITY_TEST_NOT_NULL(TEXT("Server transform component"), ServerTransform);
			ServerTransform->SetLocalFTransform(FTransform(FVector(100.0, 0.0, 0.0)));

			verse::transform_component* ClientTransform = WaitForClientObject(ServerTransform);
			ENTITY_TEST_NOT_NULL(TEXT("Client transform component"), ClientTransform);
			ENTITY_TEST_TRUE(TEXT("Server transform component has a push model ID"), HasNetPushId(ServerTransform));

			auto WaitForLocalTransform = [this, ServerTransform, ClientTransform]()
			{
				return TestWorld->TickUntil([ServerTransform, ClientTransform]()
				{
					return ClientTransform->GetLocalFTransform().Equals(ServerTransform->GetLocalFTransform());
				});
			};
			ENTITY_TEST_TRUE(TEXT("Initial transform replicated"), WaitForLocalTransform());

			ServerTransform->SetLocalFTransform(FTransform(FVector(200.0, 50.0, 0.0)));
			ENTITY_TEST_TRUE(TEXT("Local move replicated"), WaitForLocalTransform());

			ServerTransform->SetGlobalFTransform(FTransform(FRotator(0.0, 90.0, 0.0), FVector(200.0, 50.0, 10.0), FVector(2.0)));
			ENTITY_TEST_TRUE(TEXT("Global move replicated"), WaitForLocalTransform());

			ServerTransform->DisableTransformReplication();
			const FTransform ClientTransformWhileDisabled = ClientTransform->GetLocalFTransform();
			ServerTransform->SetLocalFTransform(FTransform(FVector(300.0, 0.0, 0.0)));
			TestWorld->TickAll(5);
			ENTITY_TEST_TRUE(TEXT("Move not replicated while transform replication is disabled"), ClientTransform->GetLocalFTransform().Equals(ClientTransformWhileDisabled));

			ServerTransform->EnableTransformReplication();
			ENTITY_TEST_TRUE(TEXT("Move replicated after transform replication is re-enabled"), WaitForLocalTransform());
		});

		It("Replicates an origin set at runtime", [this]()
		{
			CreateWorlds();

			verse::transform_component* ServerTargetTransform = Cast<verse::transform_component>(SpawnComponent(verse::transform_component::StaticClass()));
			verse::transform_component* ServerTransform = Cast<verse::transform_component>(SpawnComponent(verse::transform_component::StaticClass()));
			ENTITY_TEST_NOT_NULL(TEXT("Server target transform component"), ServerTargetTransform);
			ENTITY_TEST_NOT_NULL(TEXT("Server transform component"), ServerTransform);
			ServerTargetTransform->SetLocalFTransform(FTransform(FVector(500.0, 0.0, 0.0)));

			verse::transform_component* ClientTargetTransform = WaitForClientObject(ServerTargetTransform);
			verse::transform_component* ClientTransform = WaitForClientObject(ServerTransform);
			ENTITY_TEST_NOT_NULL(TEXT("Client target transform component"), ClientTargetTransform);
			ENTITY_TEST_NOT_NULL(TEXT("Client transform component"), ClientTransform);

			verse::entity_origin* ServerOrigin = NewObject<verse::entity_origin>(ServerTransform->GetEntity());
			ServerOrigin->SetEntityNative(ServerTargetTransform->GetEntity());
			ServerTransform->SetOrigin(ServerOrigin);

			const bool bOriginReplicated = TestWorld->TickUntil([ClientTransform]()
			{
				return ClientTransform->GetOrigin().IsSet();
			});
			ENTITY_TEST_TRUE(TEXT("Origin replicated"), bOriginReplicated);

			const bool bGlobalTransformConverged = TestWorld->TickUntil([ServerTransform, ClientTransform]()
			{
				return ClientTransform->GetGlobalFTransform().Equals(ServerTransform->GetGlobalFTransform());
			});
			ENTITY_TEST_TRUE(TEXT("Client global transform follows the origin"), bGlobalTransformConverged);

			ServerTransform->ResetOrigin();
			const bool bOriginResetReplicated = TestWorld->TickUntil([ClientTransform]()
			{
				return !ClientTransform->GetOrigin().IsSet();
			});
			ENTITY_TEST_TRUE(TEXT("Origin reset replicated"), bOriginResetReplicated);

			// Clients resolve the origin through OriginProxyInternal, so this fails if its reset isn't marked.
			const bool bGlobalTransformReset = TestWorld->TickUntil([ServerTransform, ClientTransform]()
			{
				return ClientTransform->GetGlobalFTransform().Equals(ServerTransform->GetGlobalFTransform());
			});
			ENTITY_TEST_TRUE(TEXT("Client global transform stops following the origin"), bGlobalTransformReset);
		});

		It("Unregisters an origin proxy that became garbage", [this]()
		{
			CreateWorlds();

			verse::transform_component* ServerTargetTransform = Cast<verse::transform_component>(SpawnComponent(verse::transform_component::StaticClass()));
			verse::transform_component* ServerTransform = Cast<verse::transform_component>(SpawnComponent(verse::transform_component::StaticClass()));
			ENTITY_TEST_NOT_NULL(TEXT("Server target transform component"), ServerTargetTransform);
			ENTITY_TEST_NOT_NULL(TEXT("Server transform component"), ServerTransform);
			const verse::replication_component* RepComp = ServerTransform->GetEntity()->GetComponentByType<verse::replication_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Server replication component"), RepComp);

			// An origin owned by the entity is its own proxy
			verse::entity_origin* ServerOrigin = NewObject<verse::entity_origin>(ServerTransform->GetEntity());
			ServerOrigin->SetEntityNative(ServerTargetTransform->GetEntity());
			ServerTransform->SetOrigin(ServerOrigin);
			ENTITY_TEST_TRUE(TEXT("Origin proxy registered"), RepComp->GetReplicatedSubObjects().IsRegistered(ServerOrigin));

			ServerOrigin->MarkAsGarbage();
			ServerTransform->ResetOrigin();
			ENTITY_TEST_FALSE(TEXT("Garbage origin proxy unregistered"), RepComp->GetReplicatedSubObjects().IsRegistered(ServerOrigin));
		});
	});

	Describe("Mesh", [this]()
	{
		It("Replicates native writes", [this]()
		{
			CreateWorlds();

			verse::mesh_component* ServerMesh = Cast<verse::mesh_component>(SpawnComponent(verse::mesh_component::StaticClass()));
			ENTITY_TEST_NOT_NULL(TEXT("Server mesh component"), ServerMesh);

			verse::mesh_component* ClientMesh = WaitForClientObject(ServerMesh);
			ENTITY_TEST_NOT_NULL(TEXT("Client mesh component"), ClientMesh);
			ENTITY_TEST_TRUE(TEXT("Server mesh component has a push model ID"), HasNetPushId(ServerMesh));

			ServerMesh->Disable();
			ServerMesh->SetCollidable(Eaccessor{}, false);
			ServerMesh->SetQueryable(Eaccessor{}, false);
			ServerMesh->SetVisible(Eaccessor{}, false);
			ServerMesh->SetWantsImplementation(false);

			const FProperty* WantsImplementationProperty = FindNetPropertyBySuffix(verse::mesh_component::StaticClass(), TEXT("bWantsImplementation"));
			ENTITY_TEST_NOT_NULL(TEXT("bWantsImplementation property"), WantsImplementationProperty);

			const bool bConverged = TestWorld->TickUntil([ClientMesh, ServerMesh, WantsImplementationProperty]()
			{
				return !ClientMesh->IsEnabled().IsSet()
					&& !ClientMesh->IsCollidable()
					&& !ClientMesh->IsQueryable(Eaccessor{})
					&& !ClientMesh->IsVisible()
					&& HasSameValue(*WantsImplementationProperty, ServerMesh, ClientMesh);
			});
			ENTITY_TEST_TRUE(TEXT("Client received the native writes"), bConverged);

			ServerMesh->Enable();
			ServerMesh->SetIsVisible(Eaccessor{}, true);
			const bool bReenabled = TestWorld->TickUntil([ClientMesh]()
			{
				return ClientMesh->IsEnabled().IsSet() && ClientMesh->IsVisible();
			});
			ENTITY_TEST_TRUE(TEXT("Client received the re-enable"), bReenabled);
		});

		It("Does not replicate a write until it is marked dirty", [this]()
		{
			// Validation would report the deliberate unmarked write and replicate it.
			SetupNetTests.AddTempCVar(TEXT("net.Iris.Poll.ValidatePushModel"), 0);
			CreateWorlds();

			verse::mesh_component* ServerMesh = Cast<verse::mesh_component>(SpawnComponent(verse::mesh_component::StaticClass()));
			ENTITY_TEST_NOT_NULL(TEXT("Server mesh component"), ServerMesh);

			verse::mesh_component* ClientMesh = WaitForClientObject(ServerMesh);
			ENTITY_TEST_NOT_NULL(TEXT("Client mesh component"), ClientMesh);
			TestWorld->TickAll(2);

			const FProperty* CollidableProperty = FindNetPropertyBySuffix(verse::mesh_component::StaticClass(), TEXT("CollidableInternal"));
			ENTITY_TEST_NOT_NULL(TEXT("CollidableInternal property"), CollidableProperty);

			const bool bUnmarkedValue = false;
			const void* CollidableValue = CollidableProperty->ContainerPtrToValuePtr<void>(ServerMesh);
			CollidableProperty->SetValue_InContainer(ServerMesh, &bUnmarkedValue);
			TestWorld->TickAll(5);
			ENTITY_TEST_TRUE(TEXT("Unmarked write was not replicated"), ClientMesh->IsCollidable());

			UE::Net::EntityReplicationUtil::MarkPropertyDirty(*ServerMesh, CollidableValue);
			const bool bConverged = TestWorld->TickUntil([ClientMesh]()
			{
				return !ClientMesh->IsCollidable();
			});
			ENTITY_TEST_TRUE(TEXT("Write replicated once marked dirty"), bConverged);
		});
	});

	Describe("Particle System", [this]()
	{
		It("Replicates native writes", [this]()
		{
			CreateWorlds();

			verse::particle_system_component* ServerParticles = Cast<verse::particle_system_component>(SpawnComponent(verse::particle_system_component::StaticClass()));
			ENTITY_TEST_NOT_NULL(TEXT("Server particle system component"), ServerParticles);

			verse::particle_system_component* ClientParticles = WaitForClientObject(ServerParticles);
			ENTITY_TEST_NOT_NULL(TEXT("Client particle system component"), ClientParticles);
			ENTITY_TEST_TRUE(TEXT("Server particle system component has a push model ID"), HasNetPushId(ServerParticles));

			const FProperty* StartCounterProperty = FindNetPropertyBySuffix(verse::particle_system_component::StaticClass(), TEXT("StartCounter"));
			ENTITY_TEST_NOT_NULL(TEXT("StartCounter property"), StartCounterProperty);

			const int64 InitialStartCounter = *StartCounterProperty->ContainerPtrToValuePtr<int64>(ServerParticles);
			ServerParticles->Play();
			ServerParticles->Stop();
			ENTITY_TEST_NOT_EQUAL(TEXT("Server play counter changed"), *StartCounterProperty->ContainerPtrToValuePtr<int64>(ServerParticles), InitialStartCounter);
			const bool bCounterConverged = TestWorld->TickUntil([StartCounterProperty, ServerParticles, ClientParticles]()
			{
				return HasSameValue(*StartCounterProperty, ServerParticles, ClientParticles);
			});
			ENTITY_TEST_TRUE(TEXT("Client received the play counter"), bCounterConverged);

			ServerParticles->Disable();
			ServerParticles->SetWantsImplementation(false);
			const FProperty* WantsImplementationProperty = FindNetPropertyBySuffix(verse::particle_system_component::StaticClass(), TEXT("bWantsImplementation"));
			ENTITY_TEST_NOT_NULL(TEXT("bWantsImplementation property"), WantsImplementationProperty);
			const bool bConverged = TestWorld->TickUntil([WantsImplementationProperty, ServerParticles, ClientParticles]()
			{
				return !ClientParticles->IsEnabled().IsSet() && HasSameValue(*WantsImplementationProperty, ServerParticles, ClientParticles);
			});
			ENTITY_TEST_TRUE(TEXT("Client received the disable"), bConverged);
		});
	});

	It("Polls without a push model ID when Entity.Net.MakeVerseComponentPropertiesPushModel is disabled", [this]()
	{
		SetupNetTests.AddTempCVar(TEXT("Entity.Net.MakeVerseComponentPropertiesPushModel"), 0);
		CreateWorlds();

		verse::mesh_component* ServerMesh = Cast<verse::mesh_component>(SpawnComponent(verse::mesh_component::StaticClass()));
		ENTITY_TEST_NOT_NULL(TEXT("Server mesh component"), ServerMesh);

		verse::mesh_component* ClientMesh = WaitForClientObject(ServerMesh);
		ENTITY_TEST_NOT_NULL(TEXT("Client mesh component"), ClientMesh);
		ENTITY_TEST_FALSE(TEXT("Server mesh component has no push model ID"), HasNetPushId(ServerMesh));

		const FProperty* CollidableProperty = FindNetPropertyBySuffix(verse::mesh_component::StaticClass(), TEXT("CollidableInternal"));
		ENTITY_TEST_NOT_NULL(TEXT("CollidableInternal property"), CollidableProperty);

		const bool bUnmarkedValue = false;
		CollidableProperty->SetValue_InContainer(ServerMesh, &bUnmarkedValue);
		const bool bConverged = TestWorld->TickUntil([ClientMesh]()
		{
			return !ClientMesh->IsCollidable();
		});
		ENTITY_TEST_TRUE(TEXT("Unmarked write replicated by polling"), bConverged);
	});
}

} // namespace FEntityTest

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
