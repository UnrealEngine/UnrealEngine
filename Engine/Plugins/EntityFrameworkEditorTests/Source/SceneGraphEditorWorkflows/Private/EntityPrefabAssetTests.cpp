// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Misc/AutomationTest.h"
#include "EntityTestUtils.h"
#include "ObjectTools.h"
#include "SceneGraphUtil.h"
#include "EntityPrefab.h"

#define LOCTEXT_NAMESPACE "EntityPrefabAssetTests"

/**
 * Tests for Entity Prefabs.
 */
namespace FEntityPrefabAssetTests
{
	static void MakeGloballyUniqueTestAssetPathName(const FString& Path, FString& PackageName, FString& Name)
	{
		Name = Name+FGuid::NewGuid().ToString(EGuidFormats::Digits);
		PackageName = Path / Name; 
	}

	BEGIN_DEFINE_SPEC(FEntityPrefabAssetTestFixture, "SceneGraph.EntityPrefabAsset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext = nullptr;
		UWorld*          World = nullptr;
		TArray<UObject*> Assets;

		void CreateEntity(verse::entity*& OutEntity, const FName& Name, verse::entity* Parent = nullptr)
		{
			OutEntity = nullptr;
			verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(Name).SetParentEntity(Parent));
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity to be valid."), Entity);
			OutEntity = Entity;
		}

		struct FTestNode
		{
			FTestNode(TNonNullPtr<verse::entity> Entity)
				: Name(Entity->GetFName())
			{
				Algo::CopyIf(Entity->GetEntities(), Children, [](TNonNullPtr<verse::entity> Child) { return !Child->HasAnyFlags(RF_Transient); });
			}

			bool operator==(const FName& OtherName) const
			{
				return Name == OtherName;
			}
			
			FName             Name;
			TArray<FTestNode> Children;
		};

		void TestPrefabHierarchyRecursive(bool& OutResult, const FTestNode& Node, TNotNull<verse::entity*> Instance, verse::entity* Parent)
		{
			OutResult = false;

			ENTITY_TEST_EQUAL(TEXT("Expecting instance name to be unchanged."), Node.Name, Instance->GetFName());
			verse::entity* Archetype = Cast<verse::entity>(Instance->GetArchetype());
			ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to have an entity archetype."), Archetype);
			
			if (Parent)
			{
				ENTITY_TEST_EQUAL(TEXT("Expecting instance to have correct parent."), Instance->GetParentNative(), Parent);
				ENTITY_TEST_TRUE(TEXT("Expecting archetype hierarchy to be correct."), Archetype->GetParentNative() == Parent->GetArchetype());
			}
			
			TArray<TNonNullPtr<verse::entity>> EntityChildren = Instance->GetEntities();
			EntityChildren.RemoveAll([](TNonNullPtr<verse::entity> Child) { return Child->HasAnyFlags(RF_Transient); });
			
			ENTITY_TEST_EQUAL(TEXT("Expecting instance to have same amount of children as before."), EntityChildren.Num(), Node.Children.Num());
			for (TNonNullPtr<verse::entity> EntityChild : EntityChildren)
			{
				const FTestNode* ChildNode = Node.Children.FindByKey(EntityChild->GetFName());
				ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to have same children as before."), ChildNode);
				TestPrefabHierarchyRecursive(OutResult, *ChildNode, EntityChild, Instance);
				if (!OutResult)
				{
					return;
				}
			}
			
			OutResult = true;
		}
	
		void TestPrefabHierarchy(bool& OutResult, const FTestNode& RootNode, TNotNull<verse::entity*> RootInstance, TNotNull<UEntityPrefab*> Prefab)
		{
			OutResult = false;

			ENTITY_TEST_TRUE(TEXT("Expecting instance to be generated from prefab."), RootInstance->GetClass()->ClassGeneratedBy == Prefab);
			TestPrefabHierarchyRecursive(OutResult, RootNode, RootInstance, nullptr);
		}
	
		void CreatePrefab(UEntityPrefab*& OutPrefab, verse::entity*& OutInstance, TNotNull<verse::entity*> Root, FString Name)
		{
			OutPrefab = nullptr;
			OutInstance = nullptr;
			
			const FTestNode RootNode(Root);
			
			FString PackageName;
			MakeGloballyUniqueTestAssetPathName(TEXT("/Game"), PackageName, Name);
			
			UEntityPrefab* Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(Name, PackageName);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting prefab to be valid."), Prefab);
			Assets.Add(Prefab);

			verse::entity* Instance = UE::SceneGraphUtil::CreatePrefabFromEntity(Root, Prefab);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to be valid."), Instance);

			bool Result;
			TestPrefabHierarchy(Result, RootNode, Instance, Prefab);
			if (!Result)
			{
				return;
			}
			
			OutPrefab = Prefab;
			OutInstance = Instance;
		}

		/** Root -> Branch -> Leaf */
		void CreatePrefabSimpleTree(UEntityPrefab*& OutPrefab, verse::entity*& OutInstance)
		{		
			OutPrefab = nullptr;
			OutInstance = nullptr;
			
			verse::entity* Root;
			CreateEntity(Root, "Root");
			if (!Root)
			{
				return;
			}
			
			verse::entity* Branch;
			CreateEntity(Branch, "Branch", Root);
			if (!Branch)
			{
				return;
			}
			
			verse::entity* Leaf;
			CreateEntity(Leaf, "Leaf", Branch);
			if (!Leaf)
			{
				return;
			}
			
			UEntityPrefab* Prefab;
			verse::entity* Instance;
			CreatePrefab(Prefab, Instance, Root, "SimpleTree");
			if (!Prefab || !Instance)
			{
				return;
			}

			OutPrefab = Prefab;
			OutInstance = Instance;
		}

		/** Outer -> (Root -> Branch -> Leaf) */
		void CreatePrefabNestedTree(UEntityPrefab*& OutPrefab, UEntityPrefab*& OutInnerPrefab, verse::entity*& OutInstance)
		{		
			OutPrefab = nullptr;
			OutInnerPrefab = nullptr;
			OutInstance = nullptr;

			UEntityPrefab* InnerPrefab;
			verse::entity* InnerInstance;
			CreatePrefabSimpleTree(InnerPrefab, InnerInstance);
			if (!InnerPrefab || !InnerInstance)
			{
				return;
			}
			
			verse::entity* OuterRoot;
			CreateEntity(OuterRoot, "OuterRoot");
			if (!OuterRoot)
			{
				return;
			}

			bool bAdded = UE::SceneGraphAPI::AddEntity(OuterRoot, InnerInstance);
			ENTITY_TEST_TRUE(TEXT("Expecting entity to be parented successfully."), bAdded);
			
			UEntityPrefab* OuterPrefab;
			verse::entity* Instance;
			CreatePrefab(OuterPrefab, Instance, OuterRoot, "NestedTree");
			if (!OuterPrefab || !Instance)
			{
				return;
			}

			OutPrefab = OuterPrefab;
			OutInnerPrefab = InnerPrefab;
			OutInstance = Instance;
		}
	END_DEFINE_SPEC(FEntityPrefabAssetTestFixture)

	void FEntityPrefabAssetTestFixture::Define()
	{
		BeforeEach([this]()
		{
			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			World = TestContext->TestWorld;
		});

		AfterEach([this]()
		{
			TestContext.Reset();
		
			ObjectTools::ForceDeleteObjects(Assets, false);
			Assets.Empty();
		});

		Describe("Create Asset", [this]()
		{
			It("Simple tree with three entities", [this]()
			{
				UEntityPrefab* Prefab;
				verse::entity* Instance;
				CreatePrefabSimpleTree(Prefab, Instance);
			});
		
			It("Nested tree with simple tree inside", [this]()
			{
				UEntityPrefab* Prefab;
				UEntityPrefab* InnerPrefab;
				verse::entity* Instance;
				CreatePrefabNestedTree(Prefab, InnerPrefab, Instance);
			});
		});
		
		Describe("Find Asset", [this]()
		{
			It("Find the prefab asset of entities of a simple tree", [this]()
			{
				UEntityPrefab* Prefab;
				verse::entity* Instance;
				CreatePrefabSimpleTree(Prefab, Instance);
				if (!Prefab || !Instance)
				{
					return;
				}

				UEntityPrefab* FoundPrefab;
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(Instance, false);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of instance root to be found."), FoundPrefab, Prefab);
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(Instance, true);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of instance root to be found (nested search)."), FoundPrefab, Prefab);

				verse::entity* InstanceChild = Instance->GetEntities().Last();
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(InstanceChild, false);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of instance child to be found."), FoundPrefab, Prefab);
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(InstanceChild, true);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of instance child to be found (nested search)."), FoundPrefab, Prefab);

				verse::entity* Archetype = Cast<verse::entity>(Instance->GetArchetype());
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(Archetype, false);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of archetype to be found."), FoundPrefab, Prefab);
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(Archetype, true);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of archetype to be found (nested search)."), FoundPrefab, Prefab);

				verse::entity* ArchetypeChild = Archetype->GetEntities().Last();
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(ArchetypeChild, false);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of archetype child to be found."), FoundPrefab, Prefab);
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(ArchetypeChild, true);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of archetype child to be found (nested search)."), FoundPrefab, Prefab);	
			});
	
			It("Find the prefab asset of entities of a nested tree", [this]()
			{
				UEntityPrefab* OuterPrefab = nullptr;
				UEntityPrefab* InnerPrefab = nullptr;
				verse::entity* Instance = nullptr;
				CreatePrefabNestedTree(OuterPrefab, InnerPrefab, Instance);
				if (!OuterPrefab || !InnerPrefab || !Instance)
				{
					return;
				}

				UEntityPrefab* FoundPrefab;
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(Instance, false);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer instance root to be found."), FoundPrefab, OuterPrefab);
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(Instance, true);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer instance root to be found (nested search)."), FoundPrefab, OuterPrefab);

				verse::entity* InstanceBranch = Instance->GetEntities().Last();
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(InstanceBranch, false);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer instance branch to be found."), FoundPrefab, OuterPrefab);
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(InstanceBranch, true);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer instance branch to be found (nested search)."), FoundPrefab, InnerPrefab);

				verse::entity* InstanceLeaf = InstanceBranch->GetEntities().Last();
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(InstanceLeaf, false);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer instance leaf to be found."), FoundPrefab, OuterPrefab);
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(InstanceLeaf, true);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer instance leaf to be found (nested search)."), FoundPrefab, InnerPrefab);

	

				verse::entity* Archetype = Cast<verse::entity>(Instance->GetArchetype());
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(Archetype, false);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer archetype root to be found."), FoundPrefab, OuterPrefab);
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(Archetype, true);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer archetype root to be found (nested search)."), FoundPrefab, OuterPrefab);

				verse::entity* ArchetypeBranch = Archetype->GetEntities().Last();
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(ArchetypeBranch, false);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer archetype branch to be found."), FoundPrefab, OuterPrefab);
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(ArchetypeBranch, true);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer archetype branch to be found (nested search)."), FoundPrefab, InnerPrefab);

				verse::entity* ArchetypeLeaf = ArchetypeBranch->GetEntities().Last();
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(ArchetypeLeaf, false);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer archetype leaf to be found."), FoundPrefab, OuterPrefab);
				FoundPrefab = UE::SceneGraphUtil::GetPrefab(ArchetypeLeaf, true);
				ENTITY_TEST_EQUAL(TEXT("Expecting entity prefab of outer archetype leaf to be found (nested search)."), FoundPrefab, InnerPrefab);	
			});
		});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER

