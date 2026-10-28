// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/AssetTypes.h"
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
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"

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

	/** Finds a class compiled from Verse content, or nullptr when that content isn't loaded. */
	static UClass* FindVerseContentClass(const UClass* BaseClass, const TCHAR* VerseName)
	{
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (Class->IsChildOf(BaseClass) && !Class->HasAnyClassFlags(CLASS_Native | CLASS_Abstract | CLASS_NewerVersionExists) && Class->GetName().Contains(VerseName))
			{
				return Class;
			}
		}
		return nullptr;
	}

	/** Calls a Verse method so the write goes through the Verse VM rather than native code. Argument fills the method's object parameter, if it has one. */
	static bool CallVerseMethod(UObject* Object, const TCHAR* MethodName, UObject* Argument = nullptr)
	{
		const UVerseClass* VerseClass = Cast<UVerseClass>(Object->GetClass());
		const FName* FunctionName = VerseClass ? VerseClass->DisplayNameToUENameFunctionMap.Find(FName(MethodName)) : nullptr;
		UFunction* Function = FunctionName ? Object->FindFunction(*FunctionName) : nullptr;
		if (Function == nullptr)
		{
			return false;
		}

		FStructOnScope Parameters(Function);
		if (Argument)
		{
			TFieldIterator<FObjectPropertyBase> ArgumentProperty(Function);
			if (!ArgumentProperty || !ArgumentProperty->HasAnyPropertyFlags(CPF_Parm) || ArgumentProperty->HasAnyPropertyFlags(CPF_ReturnParm))
			{
				return false;
			}
			ArgumentProperty->SetObjectPropertyValue_InContainer(Parameters.GetStructMemory(), Argument);
		}

		Object->ProcessEvent(Function, Parameters.GetStructMemory());
		return true;
	}

	/** Instance of push_model_generated_writer, whose methods write the vars of classes generated from real assets. Held strongly because the test worlds tick through garbage collection. */
	static TStrongObjectPtr<UObject> CreateGeneratedWriter()
	{
		UClass* WriterClass = FindVerseContentClass(UObject::StaticClass(), TEXT("push_model_generated_writer"));
		return TStrongObjectPtr<UObject>(WriterClass ? NewObject<UObject>(GetTransientPackage(), WriterClass) : nullptr);
	}

	/** Material slot values are asset objects that differ between server and client, so compare the asset they point at. */
	static FName GetAssetPath(const FObjectPropertyBase& Property, const UObject* Owner)
	{
		const UVerseAssetPtr* Asset = Cast<UVerseAssetPtr>(Property.GetObjectPropertyValue_InContainer(Owner));
		return Asset ? Asset->GetAssetPath() : NAME_None;
	}

	/** Calls a writer method on ServerObject, then checks that Property changed on the server and that the client receives it. */
	void TestVerseWriteReplicates(UObject* Writer, const TCHAR* MethodName, UObject* ServerObject, UObject* ClientObject, const FProperty* Property)
	{
		if (!TestNotNull(FString::Printf(TEXT("Property written by %s"), MethodName), Property)
			|| !TestTrue(FString::Printf(TEXT("Called %s"), MethodName), CallVerseMethod(Writer, MethodName, ServerObject))
			|| !TestFalse(FString::Printf(TEXT("%s changed the server value"), MethodName), HasSameValue(*Property, ServerObject, ClientObject)))
		{
			return;
		}

		const bool bConverged = TestWorld->TickUntil([Property, ServerObject, ClientObject]()
		{
			return HasSameValue(*Property, ServerObject, ClientObject);
		});
		TestTrue(FString::Printf(TEXT("Client received the write from %s"), MethodName), bConverged);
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

	void TestGeneratedClassesRegistration(bool bExpectPushBased)
	{
		UClass* GeneratedClasses[] =
		{
			FindVerseContentClass(verse::mesh_component::StaticClass(), TEXT("push_model_test_mesh_component")),
			FindVerseContentClass(verse::sound_component::StaticClass(), TEXT("push_model_test_sound_component")),
			FindVerseContentClass(verse::particle_system_component::StaticClass(), TEXT("NS_AllParameters")),
			FindVerseContentClass(verse::sound_component::StaticClass(), TEXT("MSS_PushModelTest")),
			FindVerseContentClass(verse::mesh_component::StaticClass(), TEXT("SM_PushModelTest")),
		};

		for (UClass* GeneratedClass : GeneratedClasses)
		{
			if (GeneratedClass)
			{
				TestDeclaredPropertiesRegistration(GeneratedClass, GeneratedClass, bExpectPushBased);
			}
			else
			{
				AddWarning(TEXT("A generated test class is missing; run with the VerseContent plugin enabled."));
			}
		}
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

		It("Registers the replicated properties of generated subclasses push-based", [this]()
		{
			TestGeneratedClassesRegistration(true);
		});

		It("Leaves the properties of native subclasses to their own registration", [this]()
		{
			TestDeclaredPropertiesRegistration(verse::capsule_mesh_component::StaticClass(), verse::mesh_component::StaticClass(), true);
			TestDeclaredPropertiesRegistration(verse::capsule_mesh_component::StaticClass(), verse::capsule_mesh_component::StaticClass(), false);
		});

		It("Registers nothing push-based when Entity.Net.MakeVerseComponentPropertiesPushModel is disabled", [this]()
		{
			SetupNetTests.AddTempCVar(TEXT("Entity.Net.MakeVerseComponentPropertiesPushModel"), 0);

			TestConvertedClassesRegistration(false);
			TestGeneratedClassesRegistration(false);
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

		It("Replicates Verse writes to generated subclass vars", [this]()
		{
			UClass* TestMeshClass = FindVerseContentClass(verse::mesh_component::StaticClass(), TEXT("push_model_test_mesh_component"));
			if (!TestMeshClass)
			{
				AddWarning(TEXT("push_model_test_mesh_component is missing; run with the VerseContent plugin enabled."));
				return;
			}

			CreateWorlds();

			verse::mesh_component* ServerMesh = Cast<verse::mesh_component>(SpawnComponent(TestMeshClass));
			ENTITY_TEST_NOT_NULL(TEXT("Server mesh component"), ServerMesh);

			verse::mesh_component* ClientMesh = WaitForClientObject(ServerMesh);
			ENTITY_TEST_NOT_NULL(TEXT("Client mesh component"), ClientMesh);
			ENTITY_TEST_TRUE(TEXT("Server mesh component has a push model ID"), HasNetPushId(ServerMesh));

			const FProperty* ValueProperty = TestMeshClass->FindPropertyByName(::Verse::Names::VersePropToUEFName(TEXT("PushTestValue")));
			const FProperty* ValuesProperty = TestMeshClass->FindPropertyByName(::Verse::Names::VersePropToUEFName(TEXT("PushTestValues")));
			ENTITY_TEST_NOT_NULL(TEXT("PushTestValue property"), ValueProperty);
			ENTITY_TEST_NOT_NULL(TEXT("PushTestValues property"), ValuesProperty);

			ENTITY_TEST_TRUE(TEXT("Called IncrementPushTestValue"), CallVerseMethod(ServerMesh, TEXT("IncrementPushTestValue")));
			ENTITY_TEST_FALSE(TEXT("Server PushTestValue changed"), HasSameValue(*ValueProperty, ServerMesh, TestMeshClass->GetDefaultObject()));
			const bool bValueConverged = TestWorld->TickUntil([ValueProperty, ServerMesh, ClientMesh]()
			{
				return HasSameValue(*ValueProperty, ServerMesh, ClientMesh);
			});
			ENTITY_TEST_TRUE(TEXT("Client received the Verse write to PushTestValue"), bValueConverged);

			ENTITY_TEST_TRUE(TEXT("Called AppendPushTestValue"), CallVerseMethod(ServerMesh, TEXT("AppendPushTestValue")));
			const bool bValuesConverged = TestWorld->TickUntil([ValuesProperty, ServerMesh, ClientMesh]()
			{
				return HasSameValue(*ValuesProperty, ServerMesh, ClientMesh);
			});
			ENTITY_TEST_TRUE(TEXT("Client received the Verse write to PushTestValues"), bValuesConverged);

			ENTITY_TEST_TRUE(TEXT("Called HideThroughVerse"), CallVerseMethod(ServerMesh, TEXT("HideThroughVerse")));
			ENTITY_TEST_FALSE(TEXT("Server mesh hidden"), ServerMesh->IsVisible());
			const bool bVisibleConverged = TestWorld->TickUntil([ClientMesh]()
			{
				return !ClientMesh->IsVisible();
			});
			ENTITY_TEST_TRUE(TEXT("Client received the Visible write made through its Verse setter"), bVisibleConverged);

			ENTITY_TEST_TRUE(TEXT("Called SetFirstPushTestValue"), CallVerseMethod(ServerMesh, TEXT("SetFirstPushTestValue")));
			ENTITY_TEST_FALSE(TEXT("Server PushTestValues element changed"), HasSameValue(*ValuesProperty, ServerMesh, ClientMesh));
			const bool bElementConverged = TestWorld->TickUntil([ValuesProperty, ServerMesh, ClientMesh]()
			{
				return HasSameValue(*ValuesProperty, ServerMesh, ClientMesh);
			});
			ENTITY_TEST_TRUE(TEXT("Client received the Verse write to an element of PushTestValues"), bElementConverged);

			const FProperty* VectorProperty = TestMeshClass->FindPropertyByName(::Verse::Names::VersePropToUEFName(TEXT("PushTestVector")));
			ENTITY_TEST_NOT_NULL(TEXT("PushTestVector property"), VectorProperty);
			ENTITY_TEST_TRUE(TEXT("Called SetPushTestVectorLeft"), CallVerseMethod(ServerMesh, TEXT("SetPushTestVectorLeft")));
			ENTITY_TEST_FALSE(TEXT("Server PushTestVector member changed"), HasSameValue(*VectorProperty, ServerMesh, ClientMesh));
			const bool bMemberConverged = TestWorld->TickUntil([VectorProperty, ServerMesh, ClientMesh]()
			{
				return HasSameValue(*VectorProperty, ServerMesh, ClientMesh);
			});
			ENTITY_TEST_TRUE(TEXT("Client received the Verse write to a member of PushTestVector"), bMemberConverged);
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

	Describe("Sound", [this]()
	{
		It("Replicates native and Verse writes", [this]()
		{
			UClass* TestSoundClass = FindVerseContentClass(verse::sound_component::StaticClass(), TEXT("push_model_test_sound_component"));
			if (!TestSoundClass)
			{
				AddWarning(TEXT("push_model_test_sound_component is missing; run with the VerseContent plugin enabled."));
				return;
			}

			CreateWorlds();

			verse::sound_component* ServerSound = Cast<verse::sound_component>(SpawnComponent(TestSoundClass, [](verse::component& Component)
			{
				verse::sound_component& Sound = static_cast<verse::sound_component&>(Component);
				Sound.DebugSetSoundAsset(NewObject<verse::metasound>(&Sound, NAME_None, RF_Transient));
				Sound.DebugSetAutoPlay(false);
			}));
			ENTITY_TEST_NOT_NULL(TEXT("Server sound component"), ServerSound);

			verse::sound_component* ClientSound = WaitForClientObject(ServerSound);
			ENTITY_TEST_NOT_NULL(TEXT("Client sound component"), ClientSound);
			ENTITY_TEST_TRUE(TEXT("Server sound component has a push model ID"), HasNetPushId(ServerSound));

			const FProperty* StartCounterProperty = FindNetPropertyBySuffix(verse::sound_component::StaticClass(), TEXT("StartCounter"));
			const FProperty* AutoPlayProperty = FindNetPropertyBySuffix(verse::sound_component::StaticClass(), TEXT("AutoPlay"));
			const FProperty* VolumeProperty = TestSoundClass->FindPropertyByName(::Verse::Names::VersePropToUEFName(TEXT("PushTestVolume")));
			ENTITY_TEST_NOT_NULL(TEXT("StartCounter property"), StartCounterProperty);
			ENTITY_TEST_NOT_NULL(TEXT("AutoPlay property"), AutoPlayProperty);
			ENTITY_TEST_NOT_NULL(TEXT("PushTestVolume property"), VolumeProperty);

			const int64 InitialStartCounter = *StartCounterProperty->ContainerPtrToValuePtr<int64>(ServerSound);
			ServerSound->Play();
			ENTITY_TEST_NOT_EQUAL(TEXT("Server play counter changed"), *StartCounterProperty->ContainerPtrToValuePtr<int64>(ServerSound), InitialStartCounter);
			ServerSound->DebugSetAutoPlay(true);
			const bool bCounterConverged = TestWorld->TickUntil([StartCounterProperty, AutoPlayProperty, ServerSound, ClientSound]()
			{
				return HasSameValue(*StartCounterProperty, ServerSound, ClientSound) && HasSameValue(*AutoPlayProperty, ServerSound, ClientSound);
			});
			ENTITY_TEST_TRUE(TEXT("Client received the play counter and AutoPlay"), bCounterConverged);

			ServerSound->Disable();
			const bool bDisabled = TestWorld->TickUntil([StartCounterProperty, ServerSound, ClientSound]()
			{
				return !ClientSound->IsEnabled().IsSet() && HasSameValue(*StartCounterProperty, ServerSound, ClientSound);
			});
			ENTITY_TEST_TRUE(TEXT("Client received the disable and the stop it implies"), bDisabled);

			ENTITY_TEST_TRUE(TEXT("Called IncrementPushTestVolume"), CallVerseMethod(ServerSound, TEXT("IncrementPushTestVolume")));
			const bool bVolumeConverged = TestWorld->TickUntil([VolumeProperty, ServerSound, ClientSound]()
			{
				return HasSameValue(*VolumeProperty, ServerSound, ClientSound);
			});
			ENTITY_TEST_TRUE(TEXT("Client received the Verse write to PushTestVolume"), bVolumeConverged);

			const FProperty* VolumesProperty = TestSoundClass->FindPropertyByName(::Verse::Names::VersePropToUEFName(TEXT("PushTestVolumes")));
			ENTITY_TEST_NOT_NULL(TEXT("PushTestVolumes property"), VolumesProperty);
			ENTITY_TEST_TRUE(TEXT("Called SetFirstPushTestVolume"), CallVerseMethod(ServerSound, TEXT("SetFirstPushTestVolume")));
			ENTITY_TEST_FALSE(TEXT("Server PushTestVolumes element changed"), HasSameValue(*VolumesProperty, ServerSound, ClientSound));
			const bool bElementConverged = TestWorld->TickUntil([VolumesProperty, ServerSound, ClientSound]()
			{
				return HasSameValue(*VolumesProperty, ServerSound, ClientSound);
			});
			ENTITY_TEST_TRUE(TEXT("Client received the Verse write to an element of PushTestVolumes"), bElementConverged);
		});
	});

	Describe("Generated asset classes", [this]()
	{
		It("Replicates Verse writes to a class generated from a Niagara system", [this]()
		{
			UClass* ParticlesClass = FindVerseContentClass(verse::particle_system_component::StaticClass(), TEXT("NS_AllParameters"));
			const TStrongObjectPtr<UObject> Writer = CreateGeneratedWriter();
			if (!ParticlesClass || !Writer)
			{
				AddWarning(TEXT("NS_AllParameters or push_model_generated_writer is missing; run with the VerseContent plugin enabled."));
				return;
			}

			CreateWorlds();

			verse::component* ServerParticles = SpawnComponent(ParticlesClass);
			ENTITY_TEST_NOT_NULL(TEXT("Server particle system component"), ServerParticles);

			verse::component* ClientParticles = WaitForClientObject(ServerParticles);
			ENTITY_TEST_NOT_NULL(TEXT("Client particle system component"), ClientParticles);
			ENTITY_TEST_TRUE(TEXT("Server particle system component has a push model ID"), HasNetPushId(ServerParticles));

			TestVerseWriteReplicates(Writer.Get(),TEXT("WriteParticleFloat"), ServerParticles, ClientParticles, FindNetPropertyBySuffix(ParticlesClass, TEXT("MyFloat")));
			TestVerseWriteReplicates(Writer.Get(),TEXT("WriteParticleVectorLeft"), ServerParticles, ClientParticles, FindNetPropertyBySuffix(ParticlesClass, TEXT("MyVector")));

			// The generator emits array parameters as accessor vars backed by a hidden replicated var.
			const FProperty* IntsProperty = FindNetPropertyBySuffix(ParticlesClass, TEXT("MyIntArray__Internal"));
			TestVerseWriteReplicates(Writer.Get(),TEXT("WriteParticleInts"), ServerParticles, ClientParticles, IntsProperty);
			TestVerseWriteReplicates(Writer.Get(),TEXT("WriteFirstParticleInt"), ServerParticles, ClientParticles, IntsProperty);
		});

		It("Replicates Verse writes to a class generated from a MetaSound", [this]()
		{
			UClass* SoundClass = FindVerseContentClass(verse::sound_component::StaticClass(), TEXT("MSS_PushModelTest"));
			const TStrongObjectPtr<UObject> Writer = CreateGeneratedWriter();
			if (!SoundClass || !Writer)
			{
				AddWarning(TEXT("MSS_PushModelTest or push_model_generated_writer is missing; run with the VerseContent plugin enabled."));
				return;
			}

			CreateWorlds();

			verse::component* ServerSound = SpawnComponent(SoundClass, [](verse::component& Component)
			{
				static_cast<verse::sound_component&>(Component).DebugSetAutoPlay(false);
			});
			ENTITY_TEST_NOT_NULL(TEXT("Server sound component"), ServerSound);

			verse::component* ClientSound = WaitForClientObject(ServerSound);
			ENTITY_TEST_NOT_NULL(TEXT("Client sound component"), ClientSound);
			ENTITY_TEST_TRUE(TEXT("Server sound component has a push model ID"), HasNetPushId(ServerSound));

			TestVerseWriteReplicates(Writer.Get(),TEXT("WriteSoundFloat"), ServerSound, ClientSound, FindNetPropertyBySuffix(SoundClass, TEXT("PushTestFloat")));
			TestVerseWriteReplicates(Writer.Get(),TEXT("WriteSoundInts"), ServerSound, ClientSound, FindNetPropertyBySuffix(SoundClass, TEXT("PushTestInts")));
			TestVerseWriteReplicates(Writer.Get(),TEXT("WriteFirstSoundFloat"), ServerSound, ClientSound, FindNetPropertyBySuffix(SoundClass, TEXT("PushTestFloats")));

			// Triggers are a hidden counter that the generated trigger method increments.
			TestVerseWriteReplicates(Writer.Get(),TEXT("TriggerSound"), ServerSound, ClientSound, FindNetPropertyBySuffix(SoundClass, TEXT("___PushTestTrigger")));
		});

		It("Replicates Verse writes to a class generated from a static mesh", [this]()
		{
			UClass* MeshClass = FindVerseContentClass(verse::mesh_component::StaticClass(), TEXT("SM_PushModelTest"));
			const TStrongObjectPtr<UObject> Writer = CreateGeneratedWriter();
			if (!MeshClass || !Writer)
			{
				AddWarning(TEXT("SM_PushModelTest or push_model_generated_writer is missing; run with the VerseContent plugin enabled."));
				return;
			}

			CreateWorlds();

			verse::component* ServerMesh = SpawnComponent(MeshClass);
			ENTITY_TEST_NOT_NULL(TEXT("Server mesh component"), ServerMesh);

			verse::component* ClientMesh = WaitForClientObject(ServerMesh);
			ENTITY_TEST_NOT_NULL(TEXT("Client mesh component"), ClientMesh);
			ENTITY_TEST_TRUE(TEXT("Server mesh component has a push model ID"), HasNetPushId(ServerMesh));

			const FObjectPropertyBase* PrimaryProperty = CastField<FObjectPropertyBase>(FindNetPropertyBySuffix(MeshClass, TEXT("PushTestPrimary")));
			const FObjectPropertyBase* SecondaryProperty = CastField<FObjectPropertyBase>(FindNetPropertyBySuffix(MeshClass, TEXT("PushTestSecondary")));
			ENTITY_TEST_NOT_NULL(TEXT("PushTestPrimary property"), PrimaryProperty);
			ENTITY_TEST_NOT_NULL(TEXT("PushTestSecondary property"), SecondaryProperty);

			const FName PrimaryPath = GetAssetPath(*PrimaryProperty, ServerMesh);
			ENTITY_TEST_NOT_EQUAL(TEXT("The material slots start with different materials"), GetAssetPath(*SecondaryProperty, ServerMesh), PrimaryPath);

			ENTITY_TEST_TRUE(TEXT("Called WriteMeshSecondary"), CallVerseMethod(Writer.Get(), TEXT("WriteMeshSecondary"), ServerMesh));
			ENTITY_TEST_EQUAL(TEXT("Server PushTestSecondary changed"), GetAssetPath(*SecondaryProperty, ServerMesh), PrimaryPath);
			const bool bConverged = TestWorld->TickUntil([SecondaryProperty, ClientMesh, PrimaryPath]()
			{
				return GetAssetPath(*SecondaryProperty, ClientMesh) == PrimaryPath;
			});
			ENTITY_TEST_TRUE(TEXT("Client received the Verse write to PushTestSecondary"), bConverged);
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
