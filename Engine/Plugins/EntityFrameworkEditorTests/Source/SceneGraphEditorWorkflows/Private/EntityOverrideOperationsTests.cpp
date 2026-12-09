// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Editor.h"
#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "ObjectTools.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "UObject/OverrideOperations.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "EntityOverrideOperationsTests"

/**
 * Unit tests for reinstance operations like Reset & Break prefab.
 */
namespace FEntityOverrideOperationsTests
{
	struct FEntityOverrideOperationsTestsGCObject : public FGCObject
	{
		FEntityOverrideOperationsTestsGCObject(class FEntityOverrideOperationsTestsFixture* InTest)
		: Test(InTest)
		{
		}

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			AddReferencedObjectsOrConfirmNull(&Collector);
		}

		virtual FString GetReferencerName() const override
		{
			return TEXT("EntityOverrideOperationsTests");
		}

		void AddReferencedObjectsOrConfirmNull(FReferenceCollector* Collector);

		FEntityOverrideOperationsTestsFixture* Test = nullptr;
	};
	
	static void MakeGloballyUniqueTestAssetPathName(const FString& Path, FString& PackageName, FString& Name)
	{
		Name = Name+FGuid::NewGuid().ToString(EGuidFormats::Digits);
		PackageName = Path / Name; 
	}
	
	BEGIN_DEFINE_SPEC(FEntityOverrideOperationsTestsFixture, "SceneGraph.EditorWorkflows.EntityOverrideOperations", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext = nullptr;
		UWorld* World = nullptr;
		TArray<UObject*> Assets;
		TUniquePtr<FEntityOverrideOperationsTestsGCObject> GCObject = nullptr;
		friend FEntityOverrideOperationsTestsGCObject;
	
		TObjectPtr<verse::entity> RootEntity = nullptr;
		
		void CreateEntity(verse::entity*& OutEntity, const FName& Name, verse::entity* Parent = nullptr)
		{
			OutEntity = nullptr;
			verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(Name).SetParentEntity(Parent));
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity to be valid."), Entity);
			OutEntity = Entity;
		}
	
		verse::entity* FindChildEntityStartingWith(TNotNull<verse::entity*> Parent, FString NamePrefix)
		{
			verse::entity* Result = nullptr;
			FForEachEntityHelper::ForEachEntity(Parent, [&Result, NamePrefix](TNotNull<verse::entity*> Child)
				{
					if (Child->GetName().StartsWith(NamePrefix, ESearchCase::CaseSensitive))
					{
						Result = Child;
					}
					return Result == nullptr;
				});
			return Result;
		}

		struct FComponentNode
		{
			FComponentNode(TNonNullPtr<verse::component> Component)
				: Name(Component->GetFName())
				, Class(Component->GetClass()->GetFName())
			{
				if (verse::property_component* PropertyComponent = Cast<verse::property_component>(Component.Get()))
				{
					Integer = PropertyComponent->Integer.Get();
					String = VerseStringToFString(PropertyComponent->String.Get());
				}
			}

			bool operator==(TNonNullPtr<verse::component> Component) const
			{
				return Name == Component->GetFName();
			}
			
			bool IsStateEqual(TNonNullPtr<verse::component> Component) const
			{
				if (Class != Component->GetClass()->GetFName())
				{
					return false;
				}
				
				if (verse::property_component* PropertyComponent = Cast<verse::property_component>(Component.Get()))
				{
					if (Integer != PropertyComponent->Integer.Get() || String != VerseStringToFString(PropertyComponent->String.Get()))
					{
						return false;
					}
				}
				
				return true;
			}
			
			FName Name;
			FName Class;
			
			int64 Integer;
			FString String;
		};
	
		struct FEntityNode
		{
			FEntityNode() = default;
			FEntityNode(TNonNullPtr<verse::entity> Entity)
				: Name(Entity->GetFName())
				, Class(Entity->GetClass()->GetFName())
			{
				Components.Reserve(Entity->GetComponentNum());
				Algo::CopyIf(Entity->GetComponents(), Components, [](TNonNullPtr<verse::component> Component) { return !Component->HasAnyFlags(RF_Transient); });
				Entities.Reserve(Entity->GetEntityNum());
				Algo::CopyIf(Entity->GetEntities(), Entities, [](TNonNullPtr<verse::entity> Child) { return !Child->HasAnyFlags(RF_Transient); });
			}

			bool operator==(TNonNullPtr<verse::entity> Entity) const
			{
				return Name == Entity->GetName();
			}
			
			bool IsStateEqual(TNonNullPtr<verse::entity> Entity) const
			{
				// @todo: compare properties?
				return Class == Entity->GetClass()->GetFName();
			}
			
			FName Name;
			FName Class;
			TArray<FComponentNode> Components;
			TArray<FEntityNode> Entities;
		};

		void TestPrefabHierarchyRecursive(bool& OutResult, const FEntityNode& Node, TNotNull<verse::entity*> Instance, bool bTestState, verse::entity* Parent = nullptr)
		{
			OutResult = false;

			ENTITY_TEST_EQUAL(TEXT("Expecting instance name to be unchanged."), Node.Name, Instance->GetFName());
			ENTITY_TEST_TRUE(TEXT("Expecting instance to have same state."), !bTestState || Node.IsStateEqual(Instance));
			verse::entity* Archetype = Cast<verse::entity>(Instance->GetArchetype());
			ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to have an entity archetype."), Archetype);
			
			if (Parent)
			{
				ENTITY_TEST_EQUAL(TEXT("Expecting instance to have correct parent."), Instance->GetParentNative(), Parent);
				ENTITY_TEST_TRUE(TEXT("Expecting archetype hierarchy to be correct."), Archetype->HasAnyFlags(RF_ClassDefaultObject) || Archetype->GetParentNative() == Parent->GetArchetype());
			}
			
			TArray<TNonNullPtr<verse::component>> EntityComponents = Instance->GetComponents();
			EntityComponents.RemoveAll([](TNonNullPtr<verse::component> Component) { return Component->HasAnyFlags(RF_Transient); });
			
			ENTITY_TEST_EQUAL(TEXT("Expecting instance to have same amount of components as before."), EntityComponents.Num(), Node.Components.Num());
			for (TNonNullPtr<verse::component> Component : EntityComponents)
			{
				const FComponentNode* ComponentNode = Node.Components.FindByKey(Component);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to have same components as before."), ComponentNode);
				ENTITY_TEST_TRUE(TEXT("Expecting component to have same state."), !bTestState || ComponentNode->IsStateEqual(Component));
			}
			
			TArray<TNonNullPtr<verse::entity>> Entities = Instance->GetEntities();
			Entities.RemoveAll([](TNonNullPtr<verse::entity> Child) { return Child->HasAnyFlags(RF_Transient); });
			
			ENTITY_TEST_EQUAL(TEXT("Expecting instance to have same amount of children as before."), Entities.Num(), Node.Entities.Num());
			for (TNonNullPtr<verse::entity> Child : Entities)
			{
				const FEntityNode* ChildNode = Node.Entities.FindByKey(Child);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to have same children as before."), ChildNode);
				TestPrefabHierarchyRecursive(OutResult, *ChildNode, Child, bTestState, Instance);
				if (!OutResult)
				{
					return;
				}
			}
			
			OutResult = true;
		}
	
		void CreatePrefab(UEntityPrefab*& OutPrefab, verse::entity*& OutInstance, TNotNull<verse::entity*> Root, FString Name)
		{
			OutPrefab = nullptr;
			OutInstance = nullptr;
			
			FEntityNode RootNode(Root);
			
			FString PackageName;
			MakeGloballyUniqueTestAssetPathName(TEXT("/Game"), PackageName, Name);
			
			UEntityPrefab* Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(Name, PackageName);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting prefab to be valid."), Prefab);
			Assets.Add(Prefab);

			verse::entity* Instance = UE::SceneGraphUtil::CreatePrefabFromEntity(Root, Prefab);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to be valid."), Instance);
			ENTITY_TEST_TRUE(TEXT("Expecting instance to be generated from prefab."), Instance->GetClass()->ClassGeneratedBy == Prefab);
			
			bool bResult;
			TestPrefabHierarchyRecursive(bResult, RootNode, Instance, false);
			if (!bResult)
			{
				return;
			}
			
			OutPrefab = Prefab;
			OutInstance = Instance;
		}
	
		/** SimpleTree
		 *    BranchA
		 *      LeafA -> property_component
		 *    BranchB
		 *      LeafB
		 */
		void CreatePrefabSimpleTree(UEntityPrefab*& OutPrefab, verse::entity*& OutInstance)
		{
			OutPrefab = nullptr;
			OutInstance = nullptr;
			
			verse::entity* Root;
			CreateEntity(Root, "SimpleTree");
			if (!Root)
			{
				return;
			}
			
			verse::entity* BranchA;
			CreateEntity(BranchA, "BranchA", Root);
			if (!BranchA)
			{
				return;
			}
			
			verse::entity* LeafA;
			CreateEntity(LeafA, "LeafA", BranchA);
			if (!LeafA)
			{
				return;
			}
			
			verse::property_component* ComponentA = UE::SceneGraphAPI::CreateComponent<verse::property_component>(LeafA);
			ENTITY_TEST_NOT_NULL(TEXT("Expected component to be created."), ComponentA);
			
			ComponentA->Integer.Init(1, ComponentA);
			ComponentA->String.Init(verse::string("1"), ComponentA);
			
			verse::entity* BranchB;
			CreateEntity(BranchB, "BranchB", Root);
			if (!BranchB)
			{
				return;
			}
			
			verse::entity* LeafB;
			CreateEntity(LeafB, "LeafB", BranchB);
			if (!LeafB)
			{
				return;
			}
			
			CreatePrefab(OutPrefab, OutInstance, Root, "SimpleTreePrefab");
		}

		/** SimpleTree
		 *    BranchA
		 *      LeafA -> property_component (modified)
		 *        AddedA1
		 *          AddedA2
		 *    BranchB - removed
		 *      LeafB - removed
		 *    Added1
		 *      Added2
		 */
		void CreatePrefabSimpleTreeWithOverrides(UEntityPrefab*& OutPrefab, verse::entity*& OutInstance, FEntityNode* OutPreOverridesNode = nullptr)
		{
			OutPrefab = nullptr;
			OutInstance = nullptr;			
			
			UEntityPrefab* Prefab;
			verse::entity* Instance;
			CreatePrefabSimpleTree(Prefab, Instance);
			if (!Prefab || !Instance)
			{
				return;
			}
			
			if (OutPreOverridesNode)
			{
				*OutPreOverridesNode = FEntityNode(Instance);
			}
			
			verse::entity* Added1;
			CreateEntity(Added1, "Added1", Instance);
			if (!Added1)
			{
				return;
			}
			
			verse::entity* Added2;
			CreateEntity(Added2, "Added2", Added1);
			if (!Added2)
			{
				return;
			}
			
			verse::entity* BranchB = FindChildEntityStartingWith(Instance, "BranchB");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity BranchB to exist."), BranchB);
			
			bool bResult = UE::SceneGraphAPI::RemoveOwnedEntity(Instance, BranchB);
			ENTITY_TEST_TRUE(TEXT("Expecting entity BranchB to be removed."), bResult);
			
			verse::entity* BranchA = FindChildEntityStartingWith(Instance, "BranchA");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity BranchA to exist."), BranchA);
			
			verse::entity* LeafA = FindChildEntityStartingWith(BranchA, "LeafA");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity LeafA to exist."), LeafA);
			
			verse::entity* AddedA1;
			CreateEntity(AddedA1, "AddedA1", LeafA);
			if (!AddedA1)
			{
				return;
			}
			
			verse::entity* AddedA2;
			CreateEntity(AddedA2, "AddedA2", AddedA1);
			if (!AddedA2)
			{
				return;
			}
			
			verse::property_component* Component = LeafA->GetComponentByType<verse::property_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Expecting component to exist."), Component);
			
			Component->Integer.Init(2, Component);
			Component->String.Init(verse::string("2"), Component);
			
			OutPrefab = Prefab;
			OutInstance = Instance;
		}

		/** OuterTree
		*     OuterChild
		*       SimpleTree...
		*/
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
			CreateEntity(OuterRoot, "OuterTree");
			if (!OuterRoot)
			{
				return;
			}
			
			verse::entity* OuterChild;
			CreateEntity(OuterChild, "OuterChild", OuterRoot);
			if (!OuterChild)
			{
				return;
			}

			bool bAdded = UE::SceneGraphAPI::AddEntity(OuterChild, InnerInstance);
			ENTITY_TEST_TRUE(TEXT("Expecting entity to be parented successfully."), bAdded);
			
			UEntityPrefab* OuterPrefab;
			verse::entity* Instance;
			CreatePrefab(OuterPrefab, Instance, OuterRoot, "OuterTreePrefab");
			if (!OuterPrefab || !Instance)
			{
				return;
			}

			OutPrefab = OuterPrefab;
			OutInnerPrefab = InnerPrefab;
			OutInstance = Instance;
		}
			
		/** OuterTree
		*     OuterChild
		*       SimpleTree
		*         BranchA
		*           LeafA -> property_component (modified)
		*             AddedA1
		*               AddedA2
		*         BranchB - removed
		*           LeafB - removed
		*     Added1
		*     Added2
		*
		* Overrides on the instance only
		 */
		void CreatePrefabNestedTreeWithOverrides(UEntityPrefab*& OutPrefab, UEntityPrefab*& OutInnerPrefab, verse::entity*& OutInstance, FEntityNode* OutPreOverridesNode = nullptr)
		{		
			OutPrefab = nullptr;
			OutInnerPrefab = nullptr;
			OutInstance = nullptr;

			UEntityPrefab* OuterPrefab;
			UEntityPrefab* InnerPrefab;
			verse::entity* Instance;
			CreatePrefabNestedTree(OuterPrefab, InnerPrefab, Instance);
			if (!OuterPrefab || !InnerPrefab || !Instance)
			{
				return;
			}
			
			if (OutPreOverridesNode)
			{
				*OutPreOverridesNode = FEntityNode(Instance);
			}
			
			verse::entity* Added1;
			CreateEntity(Added1, "Added1", Instance);
			if (!Added1)
			{
				return;
			}
			verse::entity* Added2;
			CreateEntity(Added2, "Added2", Added1);
			if (!Added2)
			{
				return;
			}
			
			verse::entity* OuterChild = FindChildEntityStartingWith(Instance, "OuterChild");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity OuterChild to exist."), OuterChild);
			verse::entity* SimpleTree = FindChildEntityStartingWith(OuterChild, "SimpleTree");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity SimpleTree to exist."), SimpleTree);
			
			verse::entity* BranchB = FindChildEntityStartingWith(SimpleTree, "BranchB");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity BranchB to exist."), BranchB);
			bool bResult = UE::SceneGraphAPI::RemoveOwnedEntity(SimpleTree, BranchB);
			ENTITY_TEST_TRUE(TEXT("Expecting entity BranchB to be removed."), bResult);
			
			verse::entity* BranchA = FindChildEntityStartingWith(SimpleTree, "BranchA");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity BranchA to exist."), BranchA);
			verse::entity* LeafA = FindChildEntityStartingWith(BranchA, "LeafA");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity LeafA to exist."), LeafA);
			verse::entity* AddedA1;
			CreateEntity(AddedA1, "AddedA1", LeafA);
			if (!AddedA1)
			{
				return;
			}
			verse::entity* AddedA2;
			CreateEntity(AddedA2, "AddedA2", AddedA1);
			if (!AddedA2)
			{
				return;
			}

			verse::property_component* Component = LeafA->GetComponentByType<verse::property_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Expecting component to exist."), Component);
			
			Component->Integer.Init(3, Component);
			Component->String.Init(verse::string("3"), Component);
			
			OutPrefab = OuterPrefab;
			OutInnerPrefab = InnerPrefab;
			OutInstance = Instance;
		}
			
		/** OuterTree
		*     OuterChild
		*       SimpleTree
		*         BranchA
		*           LeafA -> property_component (modified)
		*             AddedA1
		*               AddedA2
		*         BranchB - removed
		*           LeafB - removed
		*         
		* Overrides on SimpleTree prefab
		 */
		void CreatePrefabNestedTreeWithInheritedOverrides(UEntityPrefab*& OutPrefab, UEntityPrefab*& OutInnerPrefab, verse::entity*& OutInstance)
		{		
			OutPrefab = nullptr;
			OutInnerPrefab = nullptr;
			OutInstance = nullptr;

			UEntityPrefab* OuterPrefab;
			UEntityPrefab* InnerPrefab;
			verse::entity* Instance;
			CreatePrefabNestedTree(OuterPrefab, InnerPrefab, Instance);
			if (!OuterPrefab || !InnerPrefab || !Instance)
			{
				return;
			}
			
			TNotNull<verse::entity*> OuterCDO = OuterPrefab->GeneratedClass->GetDefaultObject<verse::entity>();
			
			verse::entity* OuterChild = FindChildEntityStartingWith(OuterCDO, "OuterChild");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity OuterChild to exist."), OuterChild);
			verse::entity* SimpleTree = FindChildEntityStartingWith(OuterChild, "SimpleTree");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity SimpleTree to exist."), SimpleTree);
			
			verse::entity* BranchB = FindChildEntityStartingWith(SimpleTree, "BranchB");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity BranchB to exist."), BranchB);
			bool bResult = UE::SceneGraphAPI::RemoveOwnedEntity(SimpleTree, BranchB);
			ENTITY_TEST_TRUE(TEXT("Expecting entity BranchB to be removed."), bResult);
			
			verse::entity* BranchA = FindChildEntityStartingWith(SimpleTree, "BranchA");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity BranchA to exist."), BranchA);
			verse::entity* LeafA = FindChildEntityStartingWith(BranchA, "LeafA");
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity LeafA to exist."), LeafA);
			verse::entity* AddedA1;
			CreateEntity(AddedA1, "AddedA1", LeafA);
			if (!AddedA1)
			{
				return;
			}
			verse::entity* AddedA2;
			CreateEntity(AddedA2, "AddedA2", AddedA1);
			if (!AddedA2)
			{
				return;
			}

			verse::property_component* Component = LeafA->GetComponentByType<verse::property_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Expecting component to exist."), Component);
			
			Component->Integer.Init(4, Component);
			Component->String.Init(verse::string("4"), Component);
			
			RootEntity = Instance;
			FKismetEditorUtilities::CompileBlueprint(OuterPrefab, EBlueprintCompileOptions::SkipSave);
			
			OutPrefab = OuterPrefab;
			OutInnerPrefab = InnerPrefab;
			OutInstance = RootEntity.Get();
		}
	END_DEFINE_SPEC(FEntityOverrideOperationsTestsFixture)

	void FEntityOverrideOperationsTestsGCObject::AddReferencedObjectsOrConfirmNull(FReferenceCollector* Collector)
	{
		auto AddOrConfirmNull = [this, Collector](auto& Object)
			{
				if (Collector)
				{
					Collector->AddReferencedObject(Object);
				}
				else
				{
					check(Object == nullptr);
				}
			};

		AddOrConfirmNull(Test->RootEntity);
	}
	
	void FEntityOverrideOperationsTestsFixture::Define()
	{
		BeforeEach([this]()
		{
			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			World = TestContext->TestWorld;
			GCObject = MakeUnique<FEntityOverrideOperationsTestsGCObject>(this);
				
			UE::SceneGraphUtil::GIsTestingRuntimeFlow = false; // We are testing in editor and want overrides.
		});

		AfterEach([this]()
		{
			RootEntity = nullptr;
			World = nullptr;
			TestContext.Reset();

			GCObject->AddReferencedObjectsOrConfirmNull(nullptr);
			GCObject.Reset();

			ObjectTools::ForceDeleteObjects(Assets, false);
			Assets.Empty();
		});
		
		Describe("Reset Prefab", [this]()
		{
			It("Simple Tree", [this]()
				{
					UEntityPrefab* Prefab;
					verse::entity* Instance;
					CreatePrefabSimpleTree(Prefab, Instance);
					if (!Prefab || !Instance)
					{
						return;
					}
					
					RootEntity = Instance;
					
					const FEntityNode Node(RootEntity.Get());
					{
						FScopedTransaction ScopedTransaction(LOCTEXT("ResetEntity", "ResetEntity"));
						UE::SceneGraphEditorUtil::ResetEntity(RootEntity, false);
					}
					ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to still exist."), RootEntity.Get());
					
					bool bResult;
					TestPrefabHierarchyRecursive(bResult, Node, RootEntity.Get(), true);
				});
				
			It("Simple Tree With Overrides", [this]()
				{
					UEntityPrefab* Prefab;
					verse::entity* Instance;
					FEntityNode PreOverridesNode;
					CreatePrefabSimpleTreeWithOverrides(Prefab, Instance, &PreOverridesNode);
					if (!Prefab || !Instance)
					{
						return;
					}
					
					RootEntity = Instance;
					
					const FEntityNode Node(RootEntity.Get());					
					{
						FScopedTransaction ScopedTransaction(LOCTEXT("ResetEntity", "ResetEntity"));
						UE::SceneGraphEditorUtil::ResetEntity(RootEntity, false);
					}
					ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to still exist."), RootEntity.Get());
					
					bool bResult;
					TestPrefabHierarchyRecursive(bResult, PreOverridesNode, RootEntity.Get(), true);
					if (!bResult)
					{
						return;
					}
					
					for (int32 Loop = 0; Loop <= 2; ++Loop)
					{
						bResult = GEditor->UndoTransaction();
						ENTITY_TEST_TRUE(TEXT("Expecting undo transaction to be successful."), bResult);
						ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to still exist."), RootEntity.Get());
						TestPrefabHierarchyRecursive(bResult, Node, RootEntity.Get(), true);
						if (!bResult)
						{
							return;
						}
						
						bResult = GEditor->RedoTransaction();
						ENTITY_TEST_TRUE(TEXT("Expecting redo transaction to be successful."), bResult);
						ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to still exist."), RootEntity.Get());
						TestPrefabHierarchyRecursive(bResult, PreOverridesNode, RootEntity.Get(), true);
						if (!bResult)
						{
							return;
						}
					}
				});
				
			It("Nested Tree", [this]()
				{
					UEntityPrefab* OuterPrefab;
					UEntityPrefab* InnerPrefab;
					verse::entity* Instance;
					CreatePrefabNestedTree(OuterPrefab, InnerPrefab, Instance);
					if (!OuterPrefab || !InnerPrefab || !Instance)
					{
						return;
					}
					
					RootEntity = Instance;
					
					const FEntityNode Node(RootEntity.Get());
					{
						FScopedTransaction ScopedTransaction(LOCTEXT("ResetEntity", "ResetEntity"));
						UE::SceneGraphEditorUtil::ResetEntity(RootEntity, false);
					}
					ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to still exist."), RootEntity.Get());
					
					bool bResult;
					TestPrefabHierarchyRecursive(bResult, Node, RootEntity.Get(), true);
				});
				
			It("Nested Tree With Overrides", [this]()
				{
					UEntityPrefab* OuterPrefab;
					UEntityPrefab* InnerPrefab;
					verse::entity* Instance;
					FEntityNode PreOverridesNode;
					CreatePrefabNestedTreeWithOverrides(OuterPrefab, InnerPrefab, Instance, &PreOverridesNode);
					if (!OuterPrefab || !InnerPrefab || !Instance)
					{
						return;
					}
					
					RootEntity = Instance;
					
					const FEntityNode Node(RootEntity.Get());					
					{
						FScopedTransaction ScopedTransaction(LOCTEXT("ResetEntity", "ResetEntity"));
						UE::SceneGraphEditorUtil::ResetEntity(RootEntity, false);
					}
					ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to still exist."), RootEntity.Get());
					
					bool bResult;
					TestPrefabHierarchyRecursive(bResult, PreOverridesNode, RootEntity.Get(), true);
					if (!bResult)
					{
						return;
					}
					
					for (int32 Loop = 0; Loop <= 2; ++Loop)
					{
						bResult = GEditor->UndoTransaction();
						ENTITY_TEST_TRUE(TEXT("Expecting undo transaction to be successful."), bResult);
						ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to still exist."), RootEntity.Get());
						TestPrefabHierarchyRecursive(bResult, Node, RootEntity.Get(), true);
						if (!bResult)
						{
							return;
						}
						
						bResult = GEditor->RedoTransaction();
						ENTITY_TEST_TRUE(TEXT("Expecting redo transaction to be successful."), bResult);
						ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to still exist."), RootEntity.Get());
						TestPrefabHierarchyRecursive(bResult, PreOverridesNode, RootEntity.Get(), true);
						if (!bResult)
						{
							return;
						}
					}
				});
				
			It("Nested Tree With Inherited Overrides", [this]()
				{
					UEntityPrefab* OuterPrefab;
					UEntityPrefab* InnerPrefab;
					verse::entity* Instance;
					FEntityNode PreOverridesNode;
					CreatePrefabNestedTreeWithInheritedOverrides(OuterPrefab, InnerPrefab, Instance);
					if (!OuterPrefab || !InnerPrefab || !Instance)
					{
						return;
					}
					
					RootEntity = Instance;
					
					const FEntityNode Node(RootEntity.Get());
					{
						FScopedTransaction ScopedTransaction(LOCTEXT("ResetEntity", "ResetEntity"));
						UE::SceneGraphEditorUtil::ResetEntity(RootEntity, false);
					}
					ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to still exist."), RootEntity.Get());
					
					bool bResult;
					TestPrefabHierarchyRecursive(bResult, Node, RootEntity.Get(), true);
				});
		});

		Describe("Break Prefab", [this]()
		{
			auto TestBreakPrefab = [this](TNotNull<verse::entity*> OldInstance)
				{
					UClass* PrefabClass = OldInstance->GetClass();
					UClass* SuperClass = verse::entity::StaticClass();
					check(PrefabClass && SuperClass);
					check(PrefabClass != SuperClass);
					
					verse::entity* NewInstance;
					const FEntityNode PrefabNode(OldInstance);
					{
						FScopedTransaction ScopedTransaction(LOCTEXT("BreakPrefab", "Break Prefab"));
						NewInstance = UE::SceneGraphEditorUtil::BreakPrefab(OldInstance);
					}
					ENTITY_TEST_TRUE(TEXT("Expecting new instance to exist."), IsValid(NewInstance));
					ENTITY_TEST_EQUAL(TEXT("Expecting new instance to have correct class."), NewInstance->GetClass(), SuperClass);
					ENTITY_TEST_FALSE(TEXT("Expecting old instance to be uninitialized."), OldInstance->IsInitialized());
					
					FEntityNode SuperNode = PrefabNode;
					SuperNode.Class = SuperClass->GetFName();
					
					bool bResult;
					TestPrefabHierarchyRecursive(bResult, SuperNode, NewInstance, true);
					if (!bResult)
					{
						return;
					}
					
					for (int32 Loop = 0; Loop <= 2; ++Loop)
					{
						bResult = GEditor->UndoTransaction();
						ENTITY_TEST_TRUE(TEXT("Expecting undo transaction to be successful."), bResult);
						ENTITY_TEST_TRUE(TEXT("Expecting old instance to be valid."), IsValid(OldInstance));
						ENTITY_TEST_EQUAL(TEXT("Expecting old instance to have correct class."), OldInstance->GetClass(), PrefabClass);
						ENTITY_TEST_FALSE(TEXT("Expecting new instance to be uninitialized."), NewInstance->IsInitialized());
						TestPrefabHierarchyRecursive(bResult, PrefabNode, OldInstance, true);
						if (!bResult)
						{
							return;
						}
						
						bResult = GEditor->RedoTransaction();
						ENTITY_TEST_TRUE(TEXT("Expecting redo transaction to be successful."), bResult);
						ENTITY_TEST_TRUE(TEXT("Expecting new instance to exist."), IsValid(NewInstance));
						ENTITY_TEST_EQUAL(TEXT("Expecting new instance to have correct class."), NewInstance->GetClass(), SuperClass);
						ENTITY_TEST_FALSE(TEXT("Expecting old instance to be uninitialized."), OldInstance->IsInitialized());
						TestPrefabHierarchyRecursive(bResult, SuperNode, NewInstance, true);
						if (!bResult)
						{
							return;
						}
					}
				};
				
			It("Simple Tree", [this, TestBreakPrefab]()
				{
					UEntityPrefab* Prefab;
					verse::entity* Instance;
					CreatePrefabSimpleTree(Prefab, Instance);
					if (!Prefab || !Instance)
					{
						return;
					}
					
					TestBreakPrefab(Instance);
				});
				
			It("Simple Tree With Overrides", [this, TestBreakPrefab]()
				{
					UEntityPrefab* Prefab;
					verse::entity* Instance;
					CreatePrefabSimpleTreeWithOverrides(Prefab, Instance);
					if (!Prefab || !Instance)
					{
						return;
					}

					TestBreakPrefab(Instance);
				});
				
			It("Nested Tree", [this, TestBreakPrefab]()
				{
					UEntityPrefab* OuterPrefab;
					UEntityPrefab* InnerPrefab;
					verse::entity* Instance;
					CreatePrefabNestedTree(OuterPrefab, InnerPrefab, Instance);
					if (!OuterPrefab || !InnerPrefab || !Instance)
					{
						return;
					}

					TestBreakPrefab(Instance);
				});
				
			It("Nested Tree With Overrides", [this, TestBreakPrefab]()
				{
					UEntityPrefab* OuterPrefab;
					UEntityPrefab* InnerPrefab;
					verse::entity* Instance;
					CreatePrefabNestedTreeWithOverrides(OuterPrefab, InnerPrefab, Instance);
					if (!OuterPrefab || !InnerPrefab || !Instance)
					{
						return;
					}

					TestBreakPrefab(Instance);
				});
				
			It("Nested Tree With Inherited Overrides", [this, TestBreakPrefab]()
				{
					UEntityPrefab* OuterPrefab;
					UEntityPrefab* InnerPrefab;
					verse::entity* Instance;
					CreatePrefabNestedTreeWithInheritedOverrides(OuterPrefab, InnerPrefab, Instance);
					if (!OuterPrefab || !InnerPrefab || !Instance)
					{
						return;
					}

					TestBreakPrefab(Instance);
				});
		});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER

