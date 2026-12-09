// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraphMaterialsTest.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Assets/AssetTypes.h"
#include "Assets/VerseMaterialReflection.h"
#include "Colors/VerseColor.h"
#include "Component.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "EntityReplicationUtil.h"
#include "EntityVerseEngineSubsystem.h"
#include "ExecutionManager.h"
#include "HAL/IConsoleManager.h"
#include "LevelEntity.h"
#include "Mass/EntityView.h"
#include "MassSignalSubsystem.h"
#include "Materials/MaterialInterface.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraphMass/SceneGraphTestFixtures.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphPhysicsTests.h"
#include "TransformEntityComponent.h"
#include "VerseString.h"

#include "Tests/NetTestHelpers.h"
#include "UObject/TopLevelAssetPath.h"
#include "Utils/ContentScopeRepository.h"

#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMNames.h"

#include "EntityTestSuite.test_material_component.gen.ipp"
#include "EntityTestSuite.test_material.gen.ipp"
#include "EntityTestSuite.test_different_material_component.gen.ipp"
#include "EntityTestSuite.test_grouped_material.gen.ipp"
#include "EntityTestSuite.test_grouped_material_component.gen.ipp"
#include "EntityTestSuite.test_preserve_color_alpha_material.gen.ipp"

namespace verse
{
	
//------------------------------------------------------------------------

void test_material::OnRep_BaseColor()
{
	OnPropertyChangedFromVerse(FStringToVerseString(Verse::Names::UEPropToVerseName("BaseColor")));
}

//------------------------------------------------------------------------

void test_material_component::ChangeDynamicMaterial(test_material* NewMaterial)
{
	if (material::IsRootObjectReplicationEnabled() && IsSimulating().IsSet())
	{
		// Tell the material this entity won't be using this material anymore.
		if (DynamicMaterial.Get().IsSet())
		{
			test_material* Material = DynamicMaterial.Get().GetValue();
			Material->RemoveReplicationLink(Entity);
		}
	}

	if (NewMaterial)
	{
		DynamicMaterial.Set(TOptional<TNonNullPtr<test_material>>(NewMaterial), this);
	}
	else
	{
		DynamicMaterial.Set({}, this);
	}

	if (material::IsRootObjectReplicationEnabled() && IsSimulating().IsSet())
	{
		if (DynamicMaterial.Get().IsSet())
		{
			test_material* Material = DynamicMaterial.Get().GetValue();
			Material->CreateReplicationLink(Entity);
		}
	}
}

void test_material_component::OnBeginSimulation()
{
	Super::OnBeginSimulation();

	replication_component* RepComp = Entity->GetComponentByType<replication_component>();
	if (material::IsRootObjectReplicationEnabled() && RepComp && RepComp->IsReplicationEnabled())
	{
		SubobjectMaterial.Get()->CreateReplicationLink(Entity);

		EditableMaterial.Get()->CreateReplicationLink(Entity);

		if (DynamicMaterial.Get().IsSet())
		{
			DynamicMaterial.Get().GetValue()->CreateReplicationLink(Entity);
		}
	}
}

void test_material_component::OnEndSimulation()
{
	Super::OnEndSimulation();

	replication_component* RepComp = Entity->GetComponentByType<replication_component>();
	if (material::IsRootObjectReplicationEnabled() && RepComp && RepComp->IsReplicationEnabled())
	{
		SubobjectMaterial.Get()->RemoveReplicationLink(Entity);

		EditableMaterial.Get()->RemoveReplicationLink(Entity);

		if (DynamicMaterial.Get().IsSet())
		{
			DynamicMaterial.Get().GetValue()->RemoveReplicationLink(Entity);
		}
	}
}

//------------------------------------------------------------------------

void test_different_material_component::ChangeDynamicMaterial(test_material* NewMaterial)
{
	if (material::IsRootObjectReplicationEnabled() && IsSimulating().IsSet())
	{
		// Tell the material this entity won't be using this material anymore.
		if (DynamicMaterial.Get().IsSet())
		{
			test_material* Material = DynamicMaterial.Get().GetValue();
			Material->RemoveReplicationLink(Entity);
		}
	}

	if (NewMaterial)
	{
		DynamicMaterial.Set(TOptional<TNonNullPtr<test_material>>(NewMaterial), this);
	}
	else
	{
		DynamicMaterial.Set({}, this);
	}

	if (material::IsRootObjectReplicationEnabled() && IsSimulating().IsSet())
	{
		if (DynamicMaterial.Get().IsSet())
		{
			test_material* Material = DynamicMaterial.Get().GetValue();
			Material->CreateReplicationLink(Entity);
		}
	}
}

//------------------------------------------------------------------------

void test_grouped_material::OnRep_GroupedVerseAssetProperty(const FGroupedRepNotifyInfo& Info)
{
	GroupedRepNotifyProperties.Add(Info.Property ? Info.Property->GetFName() : NAME_None);
	Super::OnRep_GroupedVerseAssetProperty(Info);
}

//------------------------------------------------------------------------

void test_grouped_material_component::OnBeginSimulation()
{
	Super::OnBeginSimulation();

	replication_component* RepComp = Entity->GetComponentByType<replication_component>();
	if (material::IsRootObjectReplicationEnabled() && RepComp && RepComp->IsReplicationEnabled() && DynamicMaterial.Get().IsSet())
	{
		DynamicMaterial.Get().GetValue()->CreateReplicationLink(Entity);
	}
}

void test_grouped_material_component::OnEndSimulation()
{
	Super::OnEndSimulation();

	replication_component* RepComp = Entity->GetComponentByType<replication_component>();
	if (material::IsRootObjectReplicationEnabled() && RepComp && RepComp->IsReplicationEnabled() && DynamicMaterial.Get().IsSet())
	{
		DynamicMaterial.Get().GetValue()->RemoveReplicationLink(Entity);
	}
}

} // namespace verse

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

// Outside SceneGraph.Replication(EditorOnly), which FortniteGame excludes: this only inspects the compiled classes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMaterialsPreserveColorAlpha, "SceneGraph.Materials.PreserveColorAlpha", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSceneGraphMaterialsPreserveColorAlpha::RunTest(const FString& Parameters)
{
	const auto FindColorProperty = [](const UClass* Class, const TCHAR* VerseName)
	{
		return Class->FindPropertyByName(Verse::Names::VersePropToUEFName(FString(VerseName)));
	};

	// Colors marked the way material reflection marks them for content uploaded at 44.00 or later.
	const UClass* MaterialClass = verse::test_preserve_color_alpha_material::StaticClass();
	const FProperty* PlainColorProperty = FindColorProperty(MaterialClass, TEXT("PlainColor"));
	if (TestNotNull(TEXT("PlainColor property exists"), PlainColorProperty))
	{
		TestTrue(TEXT("PlainColor is flagged CPF_GroupedRepNotify"), PlainColorProperty->HasAnyPropertyFlags(CPF_GroupedRepNotify));
		TestEqual(TEXT("PlainColor RepNotify is the preserving grouped asset RepNotify"), PlainColorProperty->GetRepNotifyFunc(), GET_FUNCTION_NAME_CHECKED(UVerseAssetPtr, OnRep_GroupedVerseAssetPropertyPreserveColorAlpha));
		TestTrue(TEXT("PlainColor keeps the material's alpha"), verse::MaterialReflection::ShouldPreserveColorAlpha(PlainColorProperty));
	}

	const FProperty* GeneratedColorProperty = FindColorProperty(MaterialClass, TEXT("GeneratedColor"));
	if (TestNotNull(TEXT("GeneratedColor property exists"), GeneratedColorProperty))
	{
		TestNotNull(TEXT("GeneratedColor RepNotify resolves to its generated OnRep"), MaterialClass->FindFunctionByName(GeneratedColorProperty->GetRepNotifyFunc()));
		TestTrue(TEXT("GeneratedColor keeps the material's alpha"), verse::MaterialReflection::ShouldPreserveColorAlpha(GeneratedColorProperty));
	}

	// Its OnRep calls the setter that getter/setter reflection generates for content uploaded at 44.00 or later.
	const FProperty* StorageColorProperty = FindColorProperty(MaterialClass, TEXT("StorageColor"));
	if (TestNotNull(TEXT("StorageColor property exists"), StorageColorProperty))
	{
		TestNotNull(TEXT("StorageColor RepNotify resolves to its generated OnRep"), MaterialClass->FindFunctionByName(StorageColorProperty->GetRepNotifyFunc()));
		TestTrue(TEXT("StorageColor keeps the material's alpha"), verse::MaterialReflection::ShouldPreserveColorAlpha(StorageColorProperty));
	}

	// Colors marked as older content is.
	const FProperty* GroupedColorProperty = FindColorProperty(verse::test_grouped_material::StaticClass(), TEXT("BaseColor"));
	if (TestNotNull(TEXT("test_grouped_material BaseColor property exists"), GroupedColorProperty))
	{
		TestFalse(TEXT("Grouped RepNotify color writes alpha 1"), verse::MaterialReflection::ShouldPreserveColorAlpha(GroupedColorProperty));
	}

	const FProperty* RepNotifyColorProperty = FindColorProperty(verse::test_material::StaticClass(), TEXT("BaseColor"));
	if (TestNotNull(TEXT("test_material BaseColor property exists"), RepNotifyColorProperty))
	{
		TestFalse(TEXT("RepNotify color writes alpha 1"), verse::MaterialReflection::ShouldPreserveColorAlpha(RepNotifyColorProperty));
	}

	return true;
}

BEGIN_DEFINE_SPEC(FSceneGraphMaterials, "SceneGraph.Replication(EditorOnly).Materials", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	struct FTestEntity
	{
		verse::entity* Entity = nullptr;
		verse::test_material_component* TestComponent = nullptr;

		verse::test_material* SubObjectMat = nullptr;
		verse::material* EditableMat = nullptr;
	};

	FSetupEntityNetTests SetupNetTests;

	FTestEntity ServerEntity;
	FTestEntity ClientEntity;
	uint32 ClientId = 0;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;
END_DEFINE_SPEC(FSceneGraphMaterials)

void FSceneGraphMaterials::Define()
{
	BeforeEach([this]()
	{
		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.AddTempCVar(TEXT("Verse.Assets.RootObjectReplication"), true);
		SetupNetTests.BeforeEach();

		// Set up server World
		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>();
		UE::Net::FTestWorlds* TestPtr = TestWorld.Get();
		SetupNetTests.OnTestWorldCreated(*TestPtr);

		// Connect a client
		TestWorld->CreateAndConnectClient();

		ServerContext = TestWorld->Server.GetTestContext();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();

		// Startup server entity
		{
			ServerEntity.Entity = NewObject<verse::entity>(ServerContext.World);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create server entity"), ServerEntity.Entity);

			verse::simulation_entity* SimulationEntity = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
			ENTITY_TEST_NOT_NULL(TEXT("Server simulation entity exists"), SimulationEntity);
			SimulationEntity->AddEntitiesNative({ ServerEntity.Entity });

			ServerEntity.TestComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::test_material_component>(ServerEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create test component on the server entity"), ServerEntity.TestComponent);
		}

		// Instantiate the entity on the client
		{
			TestWorld->TickAll();

			ClientEntity.Entity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity.Entity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create replication component and get the client entity"), ClientEntity.Entity);

			ClientEntity.TestComponent = ClientEntity.Entity->GetComponentByType<verse::test_material_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Unable to get the test component on the client entity"), ClientEntity.TestComponent);
		}
	});

	AfterEach([this]()
	{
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
	});

	Describe("Material property replication", [this]()
	{
		It("Test material property replication when controlled by a component", [this]()
		{
			// Test changing a property on both a dynamically instantiated and default subobject material and ensuring it updates correctly on the client
			{
				auto ColorIsTheSameFunc = [&](verse::test_material* ServerMaterial, verse::test_material* ClientMaterial)
				{
					verse::color ServerColor{ 1.0, 0.0, 0.0 };
					verse::color ClientColor{ 0.0, 1.0, 0.0 };

					{
						UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(ServerEntity.Entity));
						ServerMaterial->GetColor(verse::FExecutionContext::GetActiveContext(), ServerColor);
					}

					{
						UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(ClientEntity.Entity));
						ClientMaterial->GetColor(verse::FExecutionContext::GetActiveContext(), ClientColor);
					}

					return (ServerColor.R == ClientColor.R) && (ServerColor.G == ClientColor.G) && (ServerColor.B == ClientColor.B);
				};

				// Make sure the client material was initialized correctly
				ENTITY_TEST_TRUE(TEXT("Server dynamic material incorrectly initialized"), ServerEntity.TestComponent->DynamicMaterial.Get().IsSet());
				verse::test_material* ServerMaterial = ServerEntity.TestComponent->DynamicMaterial.Get().GetValue().Get();

				auto TOptionalPtr = ClientEntity.TestComponent->DynamicMaterial.Get().GetPtrOrNull();
				ENTITY_TEST_NOT_NULL(TEXT("TPtr is not null"), TOptionalPtr);
				ENTITY_TEST_TRUE(TEXT("Client dynamic material incorrectly initialized"), ClientEntity.TestComponent->DynamicMaterial.Get().IsSet());
				ENTITY_TEST_TRUE(TEXT("Client dynamic material is valid"), ClientEntity.TestComponent->DynamicMaterial.Get().GetValue().IsInitialized());

				verse::test_material* ClientMaterial = ClientEntity.TestComponent->DynamicMaterial.Get().GetValue().Get();
				ENTITY_TEST_TRUE(TEXT("Initial client color of DynamicMaterial is not the same as the server"), ColorIsTheSameFunc(ServerMaterial, ClientMaterial));

				verse::test_material* ServerSubObjectMaterial = ServerEntity.TestComponent->SubobjectMaterial.Get().Get();

				ENTITY_TEST_TRUE(TEXT("CLient subobject material should be valid"), ClientEntity.TestComponent->SubobjectMaterial.Get().IsInitialized());
				verse::test_material* ClientSubObjectMaterial = ClientEntity.TestComponent->SubobjectMaterial.Get().Get();

				ENTITY_TEST_TRUE(TEXT("Initial client color of SubobjectMaterial is not the same as the server"), ColorIsTheSameFunc(ServerSubObjectMaterial, ClientSubObjectMaterial));

				{
					// Change the color on both the dynamic and subobject materials on the server
					UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(ServerEntity.Entity));
					ServerEntity.TestComponent->ChangeDynamicColor(verse::FExecutionContext::GetActiveContext());
					ServerEntity.TestComponent->ChangeSubobjectColor(verse::FExecutionContext::GetActiveContext());
				}

				TestWorld->TickAll();

				// Make sure the client material was updated correctly
				ENTITY_TEST_TRUE(TEXT("Replicated client color of DynamicMaterial is not the same as the server"), ColorIsTheSameFunc(ServerEntity.TestComponent->DynamicMaterial.Get().GetValue().Get(), ClientEntity.TestComponent->DynamicMaterial.Get().GetValue().Get()));
				ENTITY_TEST_TRUE(TEXT("Replicated client color of SubobjectMaterial is not the same as the server"), ColorIsTheSameFunc(ServerEntity.TestComponent->SubobjectMaterial.Get().Get(), ClientEntity.TestComponent->SubobjectMaterial.Get().Get()));
			}


			// Test to make sure a material's asset path is correctly initialized on the client when instantiated through spawning a prefab on the server
			{
				FAssetRegistryModule& AssetRegistryModule = FModuleManager::GetModuleChecked<FAssetRegistryModule>("AssetRegistry");
				IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

				FString PackagePath = TEXT("/EntityFrameworkTests/MaterialsTest");
				FString PrefabAssetName = TEXT("Prefab_MaterialsTest");
				FString MaterialAssetName = TEXT("Material_MaterialsTest");

				FSoftObjectPath PrefabAssetPath = FSoftObjectPath(FTopLevelAssetPath(*(PackagePath / PrefabAssetName), *PrefabAssetName));
				FSoftObjectPath MaterialAssetPath = FSoftObjectPath(FTopLevelAssetPath(*(PackagePath / MaterialAssetName), *MaterialAssetName));

				FAssetData PrefabAssetData = AssetRegistry.GetAssetByObjectPath(PrefabAssetPath, true);

				UEntityPrefab* EntityPrefab = Cast<UEntityPrefab>(PrefabAssetData.GetAsset());
				ENTITY_TEST_NOT_NULL(TEXT("Unable to find prefab for test"), EntityPrefab);

				TSubclassOf<verse::entity> EntityClass = EntityPrefab->GeneratedClass.Get();
				ENTITY_TEST_NOT_NULL(TEXT("Prefab entity class is null"), EntityPrefab);

				FTestEntity ServerPrefabEntity;
				FTestEntity ClientPrefabEntity;

				verse::simulation_entity* ServerSimEntity = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
				ENTITY_TEST_NOT_NULL(TEXT("Server simulation entity exists"), ServerSimEntity);

				ServerPrefabEntity.Entity = ServerSimEntity->CreateEntityNative(EntityClass);
				ENTITY_TEST_NOT_NULL(TEXT("Unable to create server prefab"), ServerPrefabEntity.Entity);

				ServerPrefabEntity.TestComponent = ServerPrefabEntity.Entity->GetComponentByType<verse::test_material_component>();
				ENTITY_TEST_NOT_NULL(TEXT("Unable to get the test component on the server prefab"), ServerPrefabEntity.TestComponent);

				TestWorld->TickAll();

				ClientPrefabEntity.Entity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerPrefabEntity.Entity, ClientId));
				ENTITY_TEST_NOT_NULL(TEXT("Unable to get the client prefab"), ClientPrefabEntity.Entity);

				ClientPrefabEntity.TestComponent = ClientPrefabEntity.Entity->GetComponentByType<verse::test_material_component>();
				ENTITY_TEST_NOT_NULL(TEXT("Unable to get test component on the client prefab"), ClientPrefabEntity.TestComponent);

				verse::material* ClientMaterial = ClientPrefabEntity.TestComponent->EditableMaterial.Get();
				UE_LOGF(LogNet, Display, "Client material: %ls (%ls)", *GetNameSafe(ClientMaterial), *ClientMaterial->GetSoftObjectPath().ToString());

				verse::material* ServerMaterial = ServerPrefabEntity.TestComponent->EditableMaterial.Get();
				UE_LOGF(LogNet, Display, "Server material: %ls (%ls)", *GetNameSafe(ServerMaterial), *ServerMaterial->GetSoftObjectPath().ToString());

				ENTITY_TEST_EQUAL(TEXT("Asset path is not correctly initialized on the client"), ClientPrefabEntity.TestComponent->EditableMaterial.Get()->GetSoftObjectPath().ToString(), MaterialAssetPath.ToString());
			}
		});

		It("Test material property replication with a GroupedRepNotify", [this]()
		{
			const FProperty* BaseColorProperty = verse::test_grouped_material::StaticClass()->FindPropertyByName(Verse::Names::VersePropToUEFName(FString(TEXT("BaseColor"))));
			ENTITY_TEST_NOT_NULL(TEXT("BaseColor property exists"), BaseColorProperty);
			ENTITY_TEST_TRUE(TEXT("BaseColor is flagged CPF_GroupedRepNotify"), BaseColorProperty->HasAnyPropertyFlags(CPF_GroupedRepNotify));
			ENTITY_TEST_EQUAL(TEXT("BaseColor RepNotify is the grouped asset RepNotify"), BaseColorProperty->GetRepNotifyFunc(), GET_FUNCTION_NAME_CHECKED(UVerseAssetPtr, OnRep_GroupedVerseAssetProperty));

			verse::test_grouped_material_component* ServerComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::test_grouped_material_component>(ServerEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create the grouped material component on the server entity"), ServerComponent);

			TestWorld->TickAll();

			verse::test_grouped_material_component* ClientComponent = ClientEntity.Entity->GetComponentByType<verse::test_grouped_material_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Unable to get the grouped material component on the client entity"), ClientComponent);

			verse::test_grouped_material* ServerMaterial = ServerComponent->GetDynamicMaterial();
			ENTITY_TEST_NOT_NULL(TEXT("Server grouped material exists"), ServerMaterial);
			verse::test_grouped_material* ClientMaterial = ClientComponent->GetDynamicMaterial();
			ENTITY_TEST_NOT_NULL(TEXT("Client grouped material was replicated"), ClientMaterial);

			auto GetColor = [](verse::test_grouped_material* Material, verse::entity* Entity)
			{
				verse::color Color{ -1.0, -1.0, -1.0 };
				UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(Entity));
				Material->GetColor(verse::FExecutionContext::GetActiveContext(), Color);
				return Color;
			};

			auto IsSameColor = [](const verse::color& A, const verse::color& B)
			{
				return (A.R == B.R) && (A.G == B.G) && (A.B == B.B);
			};

			ENTITY_TEST_TRUE(TEXT("Initial client color matches the server"), IsSameColor(GetColor(ServerMaterial, ServerEntity.Entity), GetColor(ClientMaterial, ClientEntity.Entity)));
			ENTITY_TEST_EQUAL(TEXT("Grouped RepNotify called once on initial replication"), ClientMaterial->GroupedRepNotifyProperties.Num(), 1);
			ENTITY_TEST_EQUAL(TEXT("Grouped RepNotify received BaseColor on initial replication"), ClientMaterial->GroupedRepNotifyProperties[0], BaseColorProperty->GetFName());

			ClientMaterial->GroupedRepNotifyProperties.Reset();
			{
				UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(ServerEntity.Entity));
				ServerComponent->ChangeDynamicColor(verse::FExecutionContext::GetActiveContext());
			}

			TestWorld->TickAll();

			ENTITY_TEST_TRUE(TEXT("Changed client color matches the server"), IsSameColor(GetColor(ServerMaterial, ServerEntity.Entity), GetColor(ClientMaterial, ClientEntity.Entity)));
			ENTITY_TEST_EQUAL(TEXT("Grouped RepNotify called once after a change"), ClientMaterial->GroupedRepNotifyProperties.Num(), 1);
			ENTITY_TEST_EQUAL(TEXT("Grouped RepNotify received BaseColor after a change"), ClientMaterial->GroupedRepNotifyProperties[0], BaseColorProperty->GetFName());
		});
	});
}

BEGIN_DEFINE_SPEC(FSceneGraphMaterials_Shared, "SceneGraph.Replication(EditorOnly).Materials", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	struct FTestEntity
	{
		verse::entity* Entity = nullptr;
		verse::test_material_component* TestComponent = nullptr;
		verse::test_different_material_component* OtherTestComponent = nullptr;

		verse::test_material* GetDynamicMat() const
		{
			return TestComponent ? TestComponent->GetDynamicMaterial() : nullptr;
		}

		verse::test_material* SubObjectMat = nullptr;
		verse::material* EditableMat = nullptr;

		bool IsValid() const
		{
			return Entity != nullptr && TestComponent != nullptr && OtherTestComponent != nullptr;
		}
	};

	FSetupEntityNetTests SetupNetTests;

	uint32 ClientId = 0;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;

	void CreateTestEntities(FTestEntity& OutServerEntity, FTestEntity& OutClientEntity, bool bWithTransform=false)
	{
		FTestEntity ServerEntity;

		ServerEntity.Entity = NewObject<verse::entity>(ServerContext.World);
		ServerEntity.TestComponent = ServerEntity.Entity->CreateComponentNative<verse::test_material_component>();
		ServerEntity.OtherTestComponent = ServerEntity.Entity->CreateComponentNative<verse::test_different_material_component>();

		ServerEntity.SubObjectMat = ServerEntity.TestComponent->SubobjectMaterial.Get();
		ServerEntity.EditableMat = ServerEntity.TestComponent->EditableMaterial.Get().Get();

		if (bWithTransform)
		{
			verse::transform_component* ServerTransform = ServerEntity.Entity->GetOrCreateComponentByType<verse::transform_component>();
			ServerTransform->SetGlobalFTransform(FTransform::Identity);
		}

		ASimulationEntity::GetRootSimulationEntity(ServerContext.World)->AddEntitiesNative({ ServerEntity.Entity });

		TestWorld->TickUntil([&]()
		{
			return TestWorld->DoesReplicatedObjectExistOnClient(ServerEntity.Entity);
		});

		FTestEntity ClientEntity;

		ClientEntity.Entity = TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerEntity.Entity, ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("ClientEntity found on the client"), ClientEntity.Entity);

		ClientEntity.TestComponent = ClientEntity.Entity->GetComponentByType<verse::test_material_component>();
		ENTITY_TEST_NOT_NULL(TEXT("ClientEntity has a test material component"), ClientEntity.TestComponent);

		ClientEntity.OtherTestComponent = ClientEntity.Entity->GetComponentByType<verse::test_different_material_component>();
		ENTITY_TEST_NOT_NULL(TEXT("ClientEntity has a second test material component"), ClientEntity.OtherTestComponent);

		ClientEntity.SubObjectMat = ClientEntity.TestComponent->SubobjectMaterial.Get();
		ClientEntity.EditableMat = ClientEntity.TestComponent->EditableMaterial.Get().Get();

		ENTITY_TEST_NOT_NULL(TEXT("ClientEntity dynamic material exists"), ClientEntity.GetDynamicMat());
		ENTITY_TEST_NOT_NULL(TEXT("ClientEntity subobject material exists"), ClientEntity.SubObjectMat);
		ENTITY_TEST_NOT_NULL(TEXT("ClientEntity editable material exists"), ClientEntity.EditableMat);

		// Write the entities if everything passed.
		OutServerEntity = ServerEntity;
		OutClientEntity = ClientEntity;
	};

END_DEFINE_SPEC(FSceneGraphMaterials_Shared)

void FSceneGraphMaterials_Shared::Define()
{
	BeforeEach([this]()
	{
		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.BeforeEach();

		// Set up server World
		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>();
		UE::Net::FTestWorlds* TestPtr = TestWorld.Get();
		SetupNetTests.OnTestWorldCreated(*TestPtr);

		// Connect a client
		TestWorld->CreateAndConnectClient();

		ServerContext = TestWorld->Server.GetTestContext();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();
	});

	AfterEach([this]()
	{
		TestWorld = nullptr;

		SetupNetTests.AfterEach();
	});

	Describe("Material property replication", [this]()
	{
		Describe({/*"Using VerseAssetReplicator",*/ "Using NetRootObjectAdapter"}, [this](int32 iterator)
		{
			It("Test material property shared across different entities", [this, iterator]()
			{
				// The VerseAssetReplicator simply does not work well. If it happens to replicate before the entities, it will be unable to instantiate stable subobjects and thus replication will simply break.
				// Disabling the test using it because the only reliable method is to use the NetRootObjectAdapter path.
				/*
				// Test 0: use the old VerseAssetReplicator
				// Test 1: use the new NetRootObjectAdapter
				if (iterator == 0)
				{
					SetupNetTests.AddTempCVar(TEXT("Verse.Assets.RootObjectReplication"), false);
				}
				else*/
				{
					SetupNetTests.AddTempCVar(TEXT("Verse.Assets.RootObjectReplication"), true);
				}

				FTestEntity ServerEntityA;
				FTestEntity ClientEntityA;
				CreateTestEntities(ServerEntityA, ClientEntityA);
				ENTITY_TEST_TRUE(TEXT("EntityA should be created"), ServerEntityA.IsValid() && ClientEntityA.IsValid());

				FTestEntity ServerEntityB;
				FTestEntity ClientEntityB;
				CreateTestEntities(ServerEntityB, ClientEntityB);
				ENTITY_TEST_TRUE(TEXT("EntityB should be created"), ServerEntityB.IsValid() && ClientEntityB.IsValid());

				auto ChangeColor = [&](const FTestEntity& TestEntity, int32 Color)
				{
					UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(TestEntity.Entity));
				
					// Red (default starting color)
					if (Color == 0)
					{
						TestEntity.TestComponent->ChangeDynamicColorToRed(verse::FExecutionContext::GetActiveContext());
					}
					// Green
					else if (Color == 1)
					{
						TestEntity.TestComponent->ChangeDynamicColor(verse::FExecutionContext::GetActiveContext());
					}				
					// Blue
					else if (Color == 2)
					{
						TestEntity.TestComponent->ChangeDynamicColorToBlue(verse::FExecutionContext::GetActiveContext());
					}
				};

				auto GetColor = [&](const FTestEntity& TestEntity, verse::color& OutColor)
				{
					UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(TestEntity.Entity));

					ENTITY_TEST_NOT_NULL(TEXT("Expecting a dynamic material to be set"), TestEntity.GetDynamicMat());
					TestEntity.GetDynamicMat()->GetColor(verse::FExecutionContext::GetActiveContext(), OutColor);
				};

				auto IsSameColor = [&](const FTestEntity& lhs, const FTestEntity& rhs)
				{
					verse::color LeftColor;
					GetColor(lhs, LeftColor);

					verse::color RightColor;
					GetColor(rhs, RightColor);

					return LeftColor == RightColor;
				};


				// Test the initial colors
				{
					ChangeColor(ServerEntityA, 1 /*green*/);

					TestWorld->TickAll(5);

					ENTITY_TEST_TRUE(TEXT("EntityA color replicated correctly"), IsSameColor(ServerEntityA, ClientEntityA));

					ENTITY_TEST_TRUE(TEXT("EntityB color replicated correctly"), IsSameColor(ServerEntityB, ClientEntityB));

					ENTITY_TEST_FALSE(TEXT("EntityA color is different from EntityB on server"), IsSameColor(ServerEntityA, ServerEntityB));

					ENTITY_TEST_FALSE(TEXT("EntityA color is different from EntityB on client"), IsSameColor(ClientEntityA, ClientEntityB));
				}

				// Make EntityB share the same material as EntityA
				{
					ServerEntityB.TestComponent->ChangeDynamicMaterial(ServerEntityA.GetDynamicMat());

					TestWorld->TickAll(5);
				
					ENTITY_TEST_TRUE(TEXT("EntityA color is identical to EntityB on server"), IsSameColor(ServerEntityA, ServerEntityB));

					ENTITY_TEST_TRUE(TEXT("EntityA color is identical to EntityB on client"), IsSameColor(ClientEntityA, ClientEntityB));

					ENTITY_TEST_TRUE(TEXT("Client entities share the same material"), ClientEntityA.GetDynamicMat() == ClientEntityB.GetDynamicMat());
				}

				// Changing color on one entity should cause a change to all
				{
					ChangeColor(ServerEntityA, 2 /*blue*/);

					ENTITY_TEST_TRUE(TEXT("EntityA color is identical to EntityB on server"), IsSameColor(ServerEntityA, ServerEntityB));

					TestWorld->TickAll(5);

					ENTITY_TEST_TRUE(TEXT("EntityA color replicated correctly"), IsSameColor(ServerEntityA, ClientEntityA));

					ENTITY_TEST_TRUE(TEXT("EntityB color replicated correctly"), IsSameColor(ServerEntityB, ClientEntityB));

					ENTITY_TEST_TRUE(TEXT("EntityA color is identical to EntityB on client"), IsSameColor(ClientEntityA, ClientEntityB));
				}

				// Remove and destroy the parents and tick one last time
				{
					ServerEntityA.Entity->RemoveFromParent();
					ServerEntityB.Entity->RemoveFromParent();

					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

					TestWorld->TickAll();
				}
			});
		});

		It("Same Material linked multiple times", [this]()
		{
			SetupNetTests.AddTempCVar(TEXT("Verse.Assets.RootObjectReplication"), true);

			FTestEntity ServerEntityA;
			FTestEntity ClientEntityA;
			CreateTestEntities(ServerEntityA, ClientEntityA);
			ENTITY_TEST_TRUE(TEXT("EntityA should be created"), ServerEntityA.IsValid() && ClientEntityA.IsValid());

			FTestEntity ServerEntityB;
			FTestEntity ClientEntityB;
			constexpr bool bAddTransform = true;
			CreateTestEntities(ServerEntityB, ClientEntityB, bAddTransform);
			ENTITY_TEST_TRUE(TEXT("EntityB should be created"), ServerEntityB.IsValid() && ClientEntityB.IsValid());

			// Move the entity out of relevancy range of the player
			{
				ServerEntityB.Entity->GetComponentByType<verse::transform_component>()->SetGlobalFTransform(FTransform{ FVector(200000.0) });

				TestWorld->TickAllUntil([&]()
				{
					return	TestWorld->DoesReplicatedObjectExistOnClient(ServerEntityB.Entity) == false && 
							TestWorld->DoesReplicatedObjectExistOnClient(ServerEntityB.GetDynamicMat()) == false;
				});

				ENTITY_TEST_FALSE(TEXT("EntityB should no longer be relevant"), TestWorld->DoesReplicatedObjectExistOnClient(ServerEntityB.Entity));

				ENTITY_TEST_FALSE(TEXT("EntityB dynamic material should not be replicated to the client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerEntityB.GetDynamicMat()));
			}

			// Give EntityA the dynamic material of EntityB
			{
				ServerEntityA.TestComponent->ChangeDynamicMaterial(ServerEntityB.GetDynamicMat());
				ServerEntityA.OtherTestComponent->ChangeDynamicMaterial(ServerEntityB.GetDynamicMat());

				TestWorld->TickAll();

				ENTITY_TEST_TRUE(TEXT("EntityB's material should now be replicated to the client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerEntityB.GetDynamicMat()));

				ENTITY_TEST_NOT_NULL(TEXT("ClientEntityA first component dynamic material should exist"), ClientEntityA.TestComponent->GetDynamicMaterial());

				ENTITY_TEST_NOT_NULL(TEXT("ClientEntityA second component dynamic material should exist"), ClientEntityA.OtherTestComponent->GetDynamicMaterial());

				ENTITY_TEST_TRUE(TEXT("EntityA dynamic material should be the one from EntityB"), ClientEntityA.TestComponent->GetDynamicMaterial() == TestWorld->FindReplicatedObjectOnClient<verse::test_material>(ServerEntityB.TestComponent->GetDynamicMaterial()));
			}

			// Remove the material from one component
			{
				ServerEntityA.TestComponent->ChangeDynamicMaterial(nullptr);

				TestWorld->TickAll(30);

				ENTITY_TEST_TRUE(TEXT("EntityB's material should still be replicated to the client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerEntityB.GetDynamicMat()));

				ENTITY_TEST_NULL(TEXT("ClientEntityA first component dynamic material should be null"), ClientEntityA.TestComponent->GetDynamicMaterial());

				ENTITY_TEST_NOT_NULL(TEXT("ClientEntityA second component dynamic material should exist"), ClientEntityA.OtherTestComponent->GetDynamicMaterial());
			}

			// Remove the material from the second component
			{
				ServerEntityA.OtherTestComponent->ChangeDynamicMaterial(nullptr);

				TestWorld->TickAllUntil([&]()
				{
					return TestWorld->DoesReplicatedObjectExistOnClient(ServerEntityB.GetDynamicMat()) == false;
				});

				ENTITY_TEST_FALSE(TEXT("EntityB's material should no longer be replicated to the client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerEntityB.GetDynamicMat()));

				ENTITY_TEST_NULL(TEXT("ClientEntityA second component dynamic material should be null"), ClientEntityA.OtherTestComponent->GetDynamicMaterial());
			}
		});
	});
}

BEGIN_DEFINE_SPEC(FSceneGraphMaterialsLatePath, "SceneGraph.Replication(EditorOnly).Materials.Late path",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	FSetupEntityNetTests SetupNetTests;
	uint32 ClientId = 0;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;
	UE::Net::FTestWorldInstance::FContext ServerContext;
	// Set at code priority like the SceneGraph.Mass tests do: a console priority override would make their own override of these be ignored.
	TOptional<SceneGraphTestFixtures::FScopedBoolCVar> MassRendering;
	TOptional<SceneGraphTestFixtures::FScopedBoolCVar> MassEntities;
	static constexpr const TCHAR* MaterialPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");
END_DEFINE_SPEC(FSceneGraphMaterialsLatePath)

void FSceneGraphMaterialsLatePath::Define()
{
	BeforeEach([this]()
	{
		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.AddTempCVar(TEXT("Verse.Assets.RootObjectReplication"), true);
		// The client mesh publishes its materials to Mass, which is where the test reads them back.
		MassRendering.Emplace(UE::SceneGraphConfig::MassRenderingEnabledCVarName, true);
		MassEntities.Emplace(TEXT("SceneGraph.CreateMassEntity"), true);
		SetupNetTests.BeforeEach();

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>();
		SetupNetTests.OnTestWorldCreated(*TestWorld);
		TestWorld->CreateAndConnectClient();
		ServerContext = TestWorld->Server.GetTestContext();
	});

	AfterEach([this]()
	{
		TestWorld = nullptr;
		SetupNetTests.AfterEach();
		MassEntities.Reset();
		MassRendering.Reset();
	});

	const auto TestLatePath = [this](const bool bUseDynamicInstance)
	{
		constexpr int32 TicksToApplyReference = 2;

		// A material class without parameters only gets a dynamic material instance under this cvar, which is read when the material is created.
		IConsoleVariable* AlwaysUseMIDs = IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.Material.AlwaysUseMIDs"));
		ENTITY_TEST_NOT_NULL(TEXT("The dynamic material instance cvar exists"), AlwaysUseMIDs);
		const bool bPreviousAlwaysUseMIDs = AlwaysUseMIDs->GetBool();
		AlwaysUseMIDs->Set(bUseDynamicInstance);
		ON_SCOPE_EXIT
		{
			AlwaysUseMIDs->Set(bPreviousAlwaysUseMIDs);
		};

		UMaterialInterface* ExpectedMaterial = LoadObject<UMaterialInterface>(nullptr, MaterialPath);
		ENTITY_TEST_NOT_NULL(TEXT("The test material loads"), ExpectedMaterial);

		verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
		ASimulationEntity::GetRootSimulationEntity(ServerContext.World)->AddEntitiesNative({ ServerEntity });
		verse::mesh_component* ServerMesh = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::test_physics_cube_mesh_component>(ServerEntity);
		ENTITY_TEST_NOT_NULL(TEXT("The server entity has a mesh component"), ServerMesh);

		// The material replicates without a path, so the client holds it before its path.
		verse::material* ServerMaterial = NewObject<verse::material>(ServerContext.World);
		ServerMaterial->CreateReplicationLink(ServerEntity);

		const auto AreMeshAndMaterialOnClient = [this, ServerMesh, ServerMaterial]()
		{
			return TestWorld->DoesReplicatedObjectExistOnClient(ServerMesh, ClientId)
				&& TestWorld->DoesReplicatedObjectExistOnClient(ServerMaterial, ClientId);
		};
		TestWorld->TickUntil(AreMeshAndMaterialOnClient);
		ENTITY_TEST_TRUE(TEXT("The mesh and the material replicated to the client"), AreMeshAndMaterialOnClient());

		verse::mesh_component* ClientMesh = Cast<verse::mesh_component>(TestWorld->FindReplicatedObjectOnClient(ServerMesh, ClientId));
		ENTITY_TEST_NOT_NULL(TEXT("The mesh component exists on the client"), ClientMesh);
		verse::material* ClientMaterial = Cast<verse::material>(TestWorld->FindReplicatedObjectOnClient(ServerMaterial, ClientId));
		ENTITY_TEST_NOT_NULL(TEXT("The material exists on the client"), ClientMaterial);
		verse::entity* ClientEntity = ClientMesh->GetEntity();
		ENTITY_TEST_NOT_NULL(TEXT("The client mesh has its entity"), ClientEntity);

		TestWorld->TickUntil([ClientEntity]()
		{
			return ClientEntity->IsSimulating();
		});
		ENTITY_TEST_TRUE(TEXT("The client entity is simulating"), ClientEntity->IsSimulating());
		ENTITY_TEST_TRUE(TEXT("The client material has no path yet"), ClientMaterial->GetSoftObjectPath().IsNull());

		// What a replicated slot reference does on a client: the slot takes the material before its path.
		ClientMesh->SetMaterial(TObjectPtr<verse::material>(ClientMaterial), 0);
		TestWorld->TickAll(TicksToApplyReference);

		const FMassEntityView ViewBeforePath = UE::SceneGraphAPI::Mass::GetEntityView(ClientEntity);
		ENTITY_TEST_TRUE(TEXT("The client mesh has a Mass entity"), ViewBeforePath.IsValid());
		if (!bUseDynamicInstance)
		{
			ENTITY_TEST_NULL(TEXT("A material without its path leaves no override on the client mesh"),
				ViewBeforePath.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>());
		}

		// A dynamic material instance keeps its pointer and takes the material of the path in place, so the mesh has nothing to rebuild for it.
		int32 NumRebuildSignals = 0;
		UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(ClientMesh->GetWorld());
		ENTITY_TEST_NOT_NULL(TEXT("The client world has a Mass signal subsystem"), SignalSubsystem);
		const FDelegateHandle RebuildSignalHandle = SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::MeshVisualPropertyChanged).AddLambda(
			[&NumRebuildSignals](FName /*SignalName*/, TConstArrayView<FMassEntityHandle> /*Entities*/)
			{
				++NumRebuildSignals;
			});
		ON_SCOPE_EXIT
		{
			SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::MeshVisualPropertyChanged).Remove(RebuildSignalHandle);
		};

		ServerMaterial->SetAssetPath(MaterialPath);
		TestWorld->TickUntil([ClientMaterial]()
		{
			return !ClientMaterial->GetSoftObjectPath().IsNull();
		});
		TestWorld->TickAll(TicksToApplyReference);
		ENTITY_TEST_TRUE(TEXT("The client material received its path"), ClientMaterial->GetSoftObjectPath() == FSoftObjectPath(MaterialPath));

		const FMassEntityView ViewAfterPath = UE::SceneGraphAPI::Mass::GetEntityView(ClientEntity);
		const FMassOverrideMaterialsFragment* OverrideFragment = ViewAfterPath.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>();
		ENTITY_TEST_NOT_NULL(TEXT("The client mesh published its override once the material path arrived"), OverrideFragment);
		ENTITY_TEST_TRUE(TEXT("The override names the slot"), OverrideFragment->OverrideMaterials.IsValidIndex(0));
		if (bUseDynamicInstance)
		{
			ENTITY_TEST_TRUE(TEXT("The client mesh renders the dynamic material instance"),
				OverrideFragment->OverrideMaterials[0].Get() == ClientMaterial->GetMaterialInterface());
			ENTITY_TEST_EQUAL(TEXT("The client mesh did not rebuild when the path of its dynamic material instance arrived"), NumRebuildSignals, 0);
		}
		else
		{
			ENTITY_TEST_TRUE(TEXT("The client mesh renders the material the path names"),
				OverrideFragment->OverrideMaterials[0].Get() == ExpectedMaterial);
			ENTITY_TEST_EQUAL(TEXT("The client mesh rebuilt once when the path of its material arrived"), NumRebuildSignals, 1);
		}

		ServerMaterial->RemoveReplicationLink(ServerEntity);
		ServerEntity->RemoveFromParent();
	};

	It("A client mesh resolves a slot material again when its path arrives after the reference", [TestLatePath]()
	{
		TestLatePath(false);
	});

	It("A client mesh keeps its dynamic material instance when its path arrives after the reference", [TestLatePath]()
	{
		TestLatePath(true);
	});

	It("A consumer that rebinds to another material stops listening to the first one", [this]()
	{
		verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
		ASimulationEntity::GetRootSimulationEntity(ServerContext.World)->AddEntitiesNative({ ServerEntity });
		verse::mesh_component* ServerMesh = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::test_physics_cube_mesh_component>(ServerEntity);
		ENTITY_TEST_NOT_NULL(TEXT("The server entity has a mesh component"), ServerMesh);

		// Both materials replicate without a path, so the client holds them before their paths.
		verse::material* ServerMaterials[] = { NewObject<verse::material>(ServerContext.World), NewObject<verse::material>(ServerContext.World) };
		for (verse::material* ServerMaterial : ServerMaterials)
		{
			ServerMaterial->CreateReplicationLink(ServerEntity);
		}

		const auto AreMeshAndMaterialsOnClient = [this, ServerMesh, &ServerMaterials]()
		{
			return TestWorld->DoesReplicatedObjectExistOnClient(ServerMesh, ClientId)
				&& TestWorld->DoesReplicatedObjectExistOnClient(ServerMaterials[0], ClientId)
				&& TestWorld->DoesReplicatedObjectExistOnClient(ServerMaterials[1], ClientId);
		};
		TestWorld->TickUntil(AreMeshAndMaterialsOnClient);
		ENTITY_TEST_TRUE(TEXT("The mesh and the materials replicated to the client"), AreMeshAndMaterialsOnClient());

		// Any object of the client world can listen, and the mesh component is one.
		UObject* Listener = TestWorld->FindReplicatedObjectOnClient(ServerMesh, ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("The listener exists on the client"), Listener);
		verse::material* FirstMaterial = Cast<verse::material>(TestWorld->FindReplicatedObjectOnClient(ServerMaterials[0], ClientId));
		verse::material* SecondMaterial = Cast<verse::material>(TestWorld->FindReplicatedObjectOnClient(ServerMaterials[1], ClientId));
		ENTITY_TEST_NOT_NULL(TEXT("The first material exists on the client"), FirstMaterial);
		ENTITY_TEST_NOT_NULL(TEXT("The second material exists on the client"), SecondMaterial);

		const TSharedRef<int32> NumNotifications = MakeShared<int32>(0);
		const auto Bind = [Listener, NumNotifications](UVerseAssetPtr& Asset)
		{
			Asset.GetOnAssetPathNameReplicated().AddWeakLambda(Listener, [NumNotifications]()
			{
				++(*NumNotifications);
			});
		};

		FVerseAssetFirstPathBindings Bindings;
		UVerseAssetPtr* FirstAssets[] = { FirstMaterial };
		Bindings.Rebind(Listener, FirstAssets, Bind);
		ENTITY_TEST_TRUE(TEXT("The consumer listens to the first material"), FirstMaterial->GetOnAssetPathNameReplicated().IsBoundToObject(Listener));

		UVerseAssetPtr* SecondAssets[] = { SecondMaterial };
		Bindings.Rebind(Listener, SecondAssets, Bind);
		ENTITY_TEST_TRUE(TEXT("The consumer no longer listens to the first material"), !FirstMaterial->GetOnAssetPathNameReplicated().IsBoundToObject(Listener));
		ENTITY_TEST_TRUE(TEXT("The consumer listens to the second material"), SecondMaterial->GetOnAssetPathNameReplicated().IsBoundToObject(Listener));

		for (verse::material* ServerMaterial : ServerMaterials)
		{
			ServerMaterial->SetAssetPath(MaterialPath);
		}
		TestWorld->TickUntil([FirstMaterial, SecondMaterial]()
		{
			return !FirstMaterial->GetSoftObjectPath().IsNull() && !SecondMaterial->GetSoftObjectPath().IsNull();
		});
		ENTITY_TEST_TRUE(TEXT("Both materials received their path"), !FirstMaterial->GetSoftObjectPath().IsNull() && !SecondMaterial->GetSoftObjectPath().IsNull());
		ENTITY_TEST_EQUAL(TEXT("Only the path of the material in use reached the consumer"), *NumNotifications, 1);

		for (verse::material* ServerMaterial : ServerMaterials)
		{
			ServerMaterial->RemoveReplicationLink(ServerEntity);
		}
		ServerEntity->RemoveFromParent();
	});
}

} // end namespace FEntityTest


#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR