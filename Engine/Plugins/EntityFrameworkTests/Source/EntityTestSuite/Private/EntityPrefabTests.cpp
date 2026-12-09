// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PrefabTestBase.h"

#include "Entity.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverrideEventHelper.h"
#include "VerseVM/VVMNames.h"

#define LOCTEXT_NAMESPACE "EntityPrefabTests"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

namespace FPrefabTests
{

// TODO: Make this run in non EditorContext as well once the ALevelEntity::CreatePrefabFromEntity function supports that.
BEGIN_DEFINE_DERIVED_SPEC(FEntityPrefabTestsFixture, FPrefabTestsBaseFixture,
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_DERIVED_SPEC(FEntityPrefabTestsFixture)

void FEntityPrefabTestsFixture::Define()
{
	DefineCommonSetup(TEXT("Entity"), [this]()
	{
		Describe("Nested prefabs", [this]()
		{
			BeforeEach([this]()
			{
				CreateNestedPrefab(OuterPrefab, InnerPrefab);
			});


			It("No child entities on inner prefab entity", [this]()
			{
				InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
				ENTITY_TEST_EQUAL(TEXT("Inner instance should have no child entities."), FEntityAutomationAccess::GetNumOwnedEntities(InnerInstance), 0);

				OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
				ENTITY_TEST_EQUAL(TEXT("Outer instance should have one sub-entity."), OuterInstance->GetEntities().Num(), 1);

				for (const TNonNullPtr<verse::entity> SubEntity : OuterInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on outer instance should have no child entities."), FEntityAutomationAccess::GetNumOwnedEntities(SubEntity), 0);
				}

				FString SavedInfo = SaveFunc(*OuterInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded outer instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded outer instance should have one sub-entity."), ReloadedInstance->GetEntities().Num(), 1);
				for (const TNonNullPtr<verse::entity> SubEntity : ReloadedInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on reloaded outer instance should have no child entities."), FEntityAutomationAccess::GetNumOwnedEntities(SubEntity), 0);
				}
			});

			It("Adding test_prefab_entity to inner prefab propagates to outer sub-entity", [this]()
			{
				MutatePrefab(InnerPrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::AddEntity(CDO, NewObject<verse::test_prefab_entity>(CDO, TEXT("InnerChild"), RF_Transactional | RF_Public | RF_ArchetypeObject));
				});

				InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
				ENTITY_TEST_EQUAL(TEXT("Inner instance should have one child entity."), FEntityAutomationAccess::GetNumOwnedEntities(InnerInstance), 1);
				ENTITY_TEST_NOT_NULL(TEXT("Inner instance should have a test_prefab_entity."), Cast<verse::test_prefab_entity>(InnerInstance->GetEntities()[0].Get()));

				OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
				ENTITY_TEST_EQUAL(TEXT("Outer instance should have one sub-entity."), OuterInstance->GetEntities().Num(), 1);

				for (const TNonNullPtr<verse::entity> SubEntity : OuterInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on outer instance should have one child entity."), FEntityAutomationAccess::GetNumOwnedEntities(SubEntity), 1);
					ENTITY_TEST_NOT_NULL(TEXT("Sub-entity on outer instance should have a test_prefab_entity."), Cast<verse::test_prefab_entity>(SubEntity->GetEntities()[0].Get()));
				}

				FString SavedInfo = SaveFunc(*OuterInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded outer instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded outer instance should have one sub-entity."), ReloadedInstance->GetEntities().Num(), 1);
				for (const TNonNullPtr<verse::entity> SubEntity : ReloadedInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on reloaded outer instance should have one child entity."), FEntityAutomationAccess::GetNumOwnedEntities(SubEntity), 1);
					ENTITY_TEST_NOT_NULL(TEXT("Sub-entity on reloaded outer instance should have a test_prefab_entity."), Cast<verse::test_prefab_entity>(SubEntity->GetEntities()[0].Get()));
				}
			});

			It("Adding test_prefab_entity to inner prefab, removing it on outer sub-entity", [this]()
			{
				MutatePrefab(InnerPrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::AddEntity(CDO, NewObject<verse::test_prefab_entity>(CDO, TEXT("InnerChild"), RF_Transactional | RF_Public | RF_ArchetypeObject));
				});

				MutatePrefab(OuterPrefab, [](verse::entity* CDO)
				{
					for (TNonNullPtr<verse::entity> SubEntity : CDO->GetEntities())
					{
						for (TNonNullPtr<verse::entity> Child : SubEntity->GetEntities())
						{
							if (verse::test_prefab_entity* TestEntity = Cast<verse::test_prefab_entity>(Child.Get()))
							{
								UE::SceneGraphAPI::RemoveOwnedEntity(SubEntity, TestEntity);
								break;
							}
						}
					}
				});

				InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
				ENTITY_TEST_EQUAL(TEXT("Inner instance should still have one child entity."), FEntityAutomationAccess::GetNumOwnedEntities(InnerInstance), 1);

				OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
				ENTITY_TEST_EQUAL(TEXT("Outer instance should have one sub-entity."), OuterInstance->GetEntities().Num(), 1);

				for (const TNonNullPtr<verse::entity> SubEntity : OuterInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on outer instance should have no child entities (removed by outer prefab)."), FEntityAutomationAccess::GetNumOwnedEntities(SubEntity), 0);
				}

				FString SavedInfo = SaveFunc(*OuterInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded outer instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded outer instance should have one sub-entity."), ReloadedInstance->GetEntities().Num(), 1);
				for (const TNonNullPtr<verse::entity> SubEntity : ReloadedInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on reloaded outer instance should have no child entities."), FEntityAutomationAccess::GetNumOwnedEntities(SubEntity), 0);
				}
			});

			It("TestInt override on outer sub-entity's child survives save/load", [this]()
			{
				constexpr int64 InnerTestIntValue = 0;
				constexpr int64 OuterOverrideTestIntValue = 99;

				MutatePrefab(InnerPrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::AddEntity(CDO, NewObject<verse::test_prefab_entity>(CDO, TEXT("InnerChild"), RF_Transactional | RF_Public | RF_ArchetypeObject));
				});

				MutatePrefab(OuterPrefab, [&](verse::entity* CDO)
				{
					FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
					FProperty* TestIntProperty = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);

					for (TNonNullPtr<verse::entity> SubEntity : CDO->GetEntities())
					{
						for (TNonNullPtr<verse::entity> Child : SubEntity->GetEntities())
						{
							if (verse::test_prefab_entity* TestEntity = Cast<verse::test_prefab_entity>(Child.Get()))
							{
								TestEntity->TestInt.Init(OuterOverrideTestIntValue, TestEntity);

								FEditPropertyChain Chain;
								AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
								AddPropertyToEditChain(Chain, TestIntProperty);
								FPropertyChangedEvent Event(TestIntProperty);
								TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
								ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
								Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
								Event.ObjectIteratorIndex = 0;
								UE::SendOverridePropertyEvent(SubEntity, Event, Chain);
								break;
							}
						}
					}
				});

				InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
				ENTITY_TEST_EQUAL(TEXT("Inner instance should have one child entity."), FEntityAutomationAccess::GetNumOwnedEntities(InnerInstance), 1);
				if (verse::test_prefab_entity* InnerChild = Cast<verse::test_prefab_entity>(InnerInstance->GetEntities()[0].Get()))
				{
					ENTITY_TEST_EQUAL(TEXT("Inner instance child should have original TestInt."), InnerChild->TestInt, InnerTestIntValue);
				}

				OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
				ENTITY_TEST_EQUAL(TEXT("Outer instance should have one sub-entity."), OuterInstance->GetEntities().Num(), 1);
				for (const TNonNullPtr<verse::entity> SubEntity : OuterInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on outer instance should have one child entity."), FEntityAutomationAccess::GetNumOwnedEntities(SubEntity), 1);
					if (verse::test_prefab_entity* OuterChild = Cast<verse::test_prefab_entity>(SubEntity->GetEntities()[0].Get()))
					{
						ENTITY_TEST_EQUAL(TEXT("Sub-entity child should have outer override TestInt."), OuterChild->TestInt, OuterOverrideTestIntValue);
					}
				}

				FString SavedInfo = SaveFunc(*OuterInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded outer instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded outer instance should have one sub-entity."), ReloadedInstance->GetEntities().Num(), 1);
				for (const TNonNullPtr<verse::entity> SubEntity : ReloadedInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on reloaded outer instance should have one child entity."), FEntityAutomationAccess::GetNumOwnedEntities(SubEntity), 1);
					if (verse::test_prefab_entity* ReloadedChild = Cast<verse::test_prefab_entity>(SubEntity->GetEntities()[0].Get()))
					{
						ENTITY_TEST_EQUAL(TEXT("Sub-entity child on reloaded should have outer override TestInt."), ReloadedChild->TestInt, OuterOverrideTestIntValue);
					}
				}
			});
		}); // Nested prefabs

		Describe("Inherited prefabs", [this]()
		{
			BeforeEach([this]()
			{
				CreateInheritedPrefab(DerivedPrefab, BasePrefab);
			});

			It("No sub-entities on base prefab - derived has none", [this]()
			{
				BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
				ENTITY_TEST_EQUAL(TEXT("Base instance should have no sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(BaseInstance), 0);

				DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
				ENTITY_TEST_EQUAL(TEXT("Derived instance should have no sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(DerivedInstance), 0);

				FString SavedInfo = SaveFunc(*DerivedInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have no sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 0);
			});

			It("Adding sub-entity to base prefab - derived inherits it", [this]()
			{
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::AddEntity(CDO, NewObject<verse::test_prefab_entity>(CDO, TEXT("OwnedEntitiesArray1"), RF_Transactional | RF_Public | RF_ArchetypeObject));
				});

				BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
				ENTITY_TEST_EQUAL(TEXT("Base instance should have one sub-entity."), FEntityAutomationAccess::GetNumOwnedEntities(BaseInstance), 1);

				DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
				ENTITY_TEST_EQUAL(TEXT("Derived instance should have one sub-entity (inherited from base)."), FEntityAutomationAccess::GetNumOwnedEntities(DerivedInstance), 1);

				FString SavedInfo = SaveFunc(*DerivedInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have one sub-entity."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 1);
			});

			It("Adding sub-entity to base, removing it from derived", [this]()
			{
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::AddEntity(CDO, NewObject<verse::test_prefab_entity>(CDO, TEXT("OwnedEntitiesArray1"), RF_Transactional | RF_Public | RF_ArchetypeObject));
				});

				MutatePrefab(DerivedPrefab, [](verse::entity* CDO)
				{
					TArray<TNonNullPtr<verse::entity>> SubEntities = CDO->GetEntities();
					if (!SubEntities.IsEmpty())
					{
						UE::SceneGraphAPI::RemoveOwnedEntity(CDO, SubEntities[0]);
					}
				});

				BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
				ENTITY_TEST_EQUAL(TEXT("Base instance should have one sub-entity."), FEntityAutomationAccess::GetNumOwnedEntities(BaseInstance), 1);

				DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
				ENTITY_TEST_EQUAL(TEXT("Derived instance should have no sub-entities (removed override)."), FEntityAutomationAccess::GetNumOwnedEntities(DerivedInstance), 0);

				FString SavedInfo = SaveFunc(*DerivedInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have no sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 0);
			});

			It("Adding sub-entity to derived only", [this]()
			{
				MutatePrefab(DerivedPrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::AddEntity(CDO, NewObject<verse::test_prefab_entity>(CDO, TEXT("OwnedEntitiesArray1"), RF_Transactional | RF_Public | RF_ArchetypeObject));
				});

				BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
				ENTITY_TEST_EQUAL(TEXT("Base instance should have no sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(BaseInstance), 0);

				DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
				ENTITY_TEST_EQUAL(TEXT("Derived instance should have one sub-entity."), FEntityAutomationAccess::GetNumOwnedEntities(DerivedInstance), 1);

				FString SavedInfo = SaveFunc(*DerivedInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have one sub-entity."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 1);
			});

			It("Adding sub-entity to base and second sub-entity to derived - derived has both", [this]()
			{
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::AddEntity(CDO, NewObject<verse::test_prefab_entity>(CDO, TEXT("OwnedEntitiesArray1"), RF_Transactional | RF_Public | RF_ArchetypeObject));
				});

				MutatePrefab(DerivedPrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::AddEntity(CDO, NewObject<verse::test_prefab_entity>(CDO, TEXT("OwnedEntitiesArray2"), RF_Transactional | RF_Public | RF_ArchetypeObject));
				});

				BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
				ENTITY_TEST_EQUAL(TEXT("Base instance should have one sub-entity."), FEntityAutomationAccess::GetNumOwnedEntities(BaseInstance), 1);

				DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
				ENTITY_TEST_EQUAL(TEXT("Derived instance should have two sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(DerivedInstance), 2);

				FString SavedInfo = SaveFunc(*DerivedInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have two sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
			});
		}); // Inherited prefabs

		Describe("Engine Port", [this]()
		{
			BeforeEach([this]()
			{
				verse::entity* LocalInstance = nullptr;
				CreateSimplePrefab(BasePrefab, LocalInstance);

				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::AddEntity(CDO, NewObject<verse::test_prefab_entity>(CDO, TEXT("OwnedEntitiesArray1"), RF_Transactional | RF_Public | RF_ArchetypeObject));
					UE::SceneGraphAPI::AddEntity(CDO, NewObject<verse::test_prefab_entity>(CDO, TEXT("OwnedEntitiesArray11"), RF_Transactional | RF_Public | RF_ArchetypeObject));
				});

				Instance = CreateEntity(BasePrefab, TEXT("Instance"));
			});


			It("Int", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(TEXT("OwnedEntities"));
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* TestIntProperty = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the TestInt property"), TestIntProperty);

				// Verify initial state
				ENTITY_TEST_EQUAL(TEXT("Instance should have two sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
				verse::test_prefab_entity* SubEntity = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
				ENTITY_TEST_NOT_NULL(TEXT("Instance should have a verse::test_prefab_entity at [0]."), SubEntity);
				ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should initially be 0."), SubEntity->TestInt, InitialTestIntValue);
				verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
				ENTITY_TEST_NOT_NULL(TEXT("Instance should have a verse::test_prefab_entity at [1]."), Entity1);
				ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should initially be 0."), Entity1->TestInt, InitialTestIntValue);

				// Build event/chain for OwnedEntities[0]->TestInt
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);
				AddPropertyToEditChain(InstChain, TestIntProperty);
				FPropertyChangedEvent InstEvent(TestIntProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(TEXT("OwnedEntities"), 0);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ObjectIteratorIndex = 0;

				// Mark OwnedEntities[0]->TestInt as overridden on Instance (no value change)
				UE::SendOverridePropertyEvent(Instance, InstEvent, InstChain);

				{
					// Verify override operation is Replace
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Expecting the override operation to be Replace"), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Expecting the overridden operation to not be inherited"), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Expecting the override operation to be None for empty chain"), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
				ENTITY_TEST_EQUAL(TEXT("Expecting the overridden state to be HasOverrides"), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				// Save the Instance
				FString SavedInfo;
				SavedInfo = SaveFunc(*Instance);

				// Change BasePrefab CDO: set TestInt = NewTestIntValue
				MutatePrefab(BasePrefab, [&](verse::entity* CDO)
				{
					verse::test_prefab_entity* CDOSubEntity = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(CDOSubEntity, TEXT("Expecting to find the test sub-entity at index 0 on CDO"));
					CDOSubEntity->TestInt.Init(NewTestIntValue, CDOSubEntity);

					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					AddPropertyToEditChain(Chain, TestIntProperty);
					FPropertyChangedEvent Event(TestIntProperty);
					TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
					ArrayIndex.Add(OwnedEntitiesProperty, 0);
					Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
					Event.ObjectIteratorIndex = 0;
					UE::SendOverridePropertyEvent(CDO, Event, Chain);
				});

				{
					// Check re-instantiated Instance: override preserved, still has initial value
					ENTITY_TEST_EQUAL(TEXT("Instance should still have two sub-entities after base mutation."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
					verse::test_prefab_entity* ReSubEntity = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should still be valid after base mutation."), ReSubEntity);
					ENTITY_TEST_EQUAL(TEXT("Instance[0] should still have initial TestInt (override preserved)."), ReSubEntity->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* ReSubEntity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should still be valid after base mutation."), ReSubEntity1);
					ENTITY_TEST_EQUAL(TEXT("Instance[1] should still have initial TestInt (not overridden)."), ReSubEntity1->TestInt, InitialTestIntValue);

					{
						// Verify override operation still Replace
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Expecting the override operation to still be Replace"), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
						ENTITY_TEST_FALSE(TEXT("Expecting the overridden operation to not be inherited"), bInherited);
					}

					{
						// Clear overrides, then compile to propagate new CDO values
						ENTITY_TEST_EQUAL(TEXT("Expecting overridden state to be HasOverrides before clear"), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("Expecting overridden state to be NoOverrides after clear+compile"), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);

						verse::test_prefab_entity* ClearedComp = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity should still be valid after override clear."), ClearedComp);
						ENTITY_TEST_EQUAL(TEXT("Instance should now have new TestInt after clearing overrides."), ClearedComp->TestInt, NewTestIntValue);
					}
				}

				{
					// Check newly created instance from BasePrefab
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					verse::test_prefab_entity* NewInstComp = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("New instance should have a sub-entity."), NewInstComp);
					ENTITY_TEST_EQUAL(TEXT("New instance should have new TestInt value."), NewInstComp->TestInt, NewTestIntValue);
				}

				// Load back the saved instance (saved before CDO change): verify override preserved
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded Instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have two sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
				verse::test_prefab_entity* ReloadedComp = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded sub-entity[0] should be valid."), ReloadedComp);
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance[0] should have initial TestInt (override preserved)."), ReloadedComp->TestInt, InitialTestIntValue);
				verse::test_prefab_entity* ReloadedComp1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded sub-entity[1] should be valid."), ReloadedComp1);
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance[1] should have initial TestInt (not overridden)."), ReloadedComp1->TestInt, InitialTestIntValue);

				// Save it again to reload a second time
				FString SavedInfo2 = SaveFunc(*ReloadedInstance);

				{
					// Verify override operation on reloaded
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Expecting override operation to be Replace on reloaded"), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Expecting overridden operation to not be inherited on reloaded"), bInherited);
				}

				{
					// Clear overrides on reloaded
					ENTITY_TEST_EQUAL(TEXT("Reloaded overridden state should be HasOverrides"), FOverridableManager::Get().GetOverriddenState(ReloadedInstance), EOverriddenState::HasOverrides);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded overridden state should be NoOverrides after clear+compile"), FOverridableManager::Get().GetOverriddenState(ReloadedInstance), EOverriddenState::NoOverrides);

					verse::test_prefab_entity* ClearedReloadedComp = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Cleared reloaded sub-entity should be valid."), ClearedReloadedComp);
					ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have new TestInt after override clear."), ClearedReloadedComp->TestInt, NewTestIntValue);
				}

				// Load the second save (saved when override was active)
				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo2, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have two sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 2);
				verse::test_prefab_entity* Reloaded2Comp = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 sub-entity[0] should be valid."), Reloaded2Comp);
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance[0] should have initial TestInt (override still preserved)."), Reloaded2Comp->TestInt, InitialTestIntValue);
				verse::test_prefab_entity* Reloaded2Comp1 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[1].Get());
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 sub-entity[1] should be valid."), Reloaded2Comp1);
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance[1] should have initial TestInt (not overridden)."), Reloaded2Comp1->TestInt, InitialTestIntValue);

				{
					// Clear overrides on reloaded2
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					verse::test_prefab_entity* ClearedReloaded2Comp = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Cleared reloaded2 sub-entity should be valid."), ClearedReloaded2Comp);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have new TestInt after override clear."), ClearedReloaded2Comp->TestInt, NewTestIntValue);
				}
			});

			It("Int_Empty_Base", [this]()
			{
				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* TestIntProperty = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the TestInt property"), TestIntProperty);

				// Override Instance OwnedEntities[0]->TestInt
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);
				AddPropertyToEditChain(InstChain, TestIntProperty);
				FPropertyChangedEvent InstEvent(TestIntProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ObjectIteratorIndex = 0;
				UE::SendOverridePropertyEvent(Instance, InstEvent, InstChain);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Expecting the override operation to be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Expecting the overridden operation to not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Expecting the override operation to be None (empty chain)."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
				ENTITY_TEST_EQUAL(TEXT("Expecting the overridden state to be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: clear the OwnedEntities array
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					for (TNonNullPtr<verse::entity> Ent : CDO->GetEntities())
					{
						UE::SceneGraphAPI::RemoveOwnedEntity(CDO, Ent);
					}
				});

				{
					ENTITY_TEST_EQUAL(TEXT("Instance should have no sub-entities after base clear."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 0);

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Expecting the override op to collapse to None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Expecting the overridden state to be NoOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						UE::SendClearOverridesEvent(Instance);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State still NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Still no sub-entities after clear+compile."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 0);
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have no sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 0);
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have no sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 0);

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Override op should be None on reloaded."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Expecting overridden state to be NoOverrides on reloaded."), FOverridableManager::Get().GetOverriddenState(ReloadedInstance), EOverriddenState::NoOverrides);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("State still NoOverrides after clear+compile on reloaded."), FOverridableManager::Get().GetOverriddenState(ReloadedInstance), EOverriddenState::NoOverrides);
					ENTITY_TEST_EQUAL(TEXT("Reloaded still no sub-entities after clear+compile."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 0);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have no sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 0);
			});

			It("Root_Empty_Base", [this]()
			{
				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));

				// Override all object properties on Instance (root-level override)
				UE::SendOverrideAllObjectPropertiesEvent(Instance);

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					ENTITY_TEST_EQUAL(TEXT("Root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Root op should not be inherited."), bInherited);
				}

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					ENTITY_TEST_EQUAL(TEXT("OwnedEntities array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("OwnedEntities array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be AllOverridden."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::AllOverridden);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: clear OwnedEntities array
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					for (TNonNullPtr<verse::entity> Ent : CDO->GetEntities())
					{
						UE::SceneGraphAPI::RemoveOwnedEntity(CDO, Ent);
					}
				});

				{
					// Root override preserves Instance array: still 2 entities
					ENTITY_TEST_EQUAL(TEXT("Instance should still have 2 sub-entities (root override)."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
					{
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Instance->GetEntities()[1].Get());
					}

					{
						bool bInherited = false;
						FEditPropertyChain Chain;
						ENTITY_TEST_EQUAL(TEXT("Root op still Modified after base clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Root op not inherited."), bInherited);
					}

					{
						bool bInherited = false;
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
						ENTITY_TEST_EQUAL(TEXT("OwnedEntities array op still Replace after base clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
						ENTITY_TEST_FALSE(TEXT("OwnedEntities array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still AllOverridden."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::AllOverridden);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("No sub-entities after clear+compile."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 0);
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have no sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 0);
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
				{
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded sub-entity[0] should be valid."), ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded sub-entity[1] should be valid."), ReloadedInstance->GetEntities()[1].Get());
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded root op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					ENTITY_TEST_EQUAL(TEXT("Reloaded OwnedEntities array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Reloaded OwnedEntities array op not inherited."), bInherited);
				}

				{
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 2)
				{
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 sub-entity[0] should be valid."), ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 sub-entity[1] should be valid."), ReloadedInstance2->GetEntities()[1].Get());
				}
			});

			It("Root_Change_Base_SubObj", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* TestIntProperty = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the TestInt property"), TestIntProperty);

				// Root-level override of Instance (all properties)
				UE::SendOverrideAllObjectPropertiesEvent(Instance);

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					ENTITY_TEST_EQUAL(TEXT("Root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Root op should not be inherited."), bInherited);
				}

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					ENTITY_TEST_EQUAL(TEXT("OwnedEntities array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("OwnedEntities array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be AllOverridden."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::AllOverridden);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change OwnedEntities[0]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					FProperty* IntProp = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntProp) { return; }
					verse::test_prefab_entity* SubEntity = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(SubEntity, TEXT("Expecting sub-entity at index 0"));
					SubEntity->TestInt.Init(NewTestIntValue, SubEntity);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
				});

				{
					// Root override preserves Instance values: still 2 comps with InitialTestIntValue
					ENTITY_TEST_EQUAL(TEXT("Instance should still have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Entity1);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					}

					{
						bool bInherited = false;
						FEditPropertyChain Chain;
						ENTITY_TEST_EQUAL(TEXT("Root op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Root op not inherited."), bInherited);
					}

					{
						bool bInherited = false;
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
						ENTITY_TEST_EQUAL(TEXT("OwnedEntities array op still Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
						ENTITY_TEST_FALSE(TEXT("OwnedEntities array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still AllOverridden."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::AllOverridden);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
						{
							verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
							if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					if (NewInst && FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should have InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should have InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded root op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					ENTITY_TEST_EQUAL(TEXT("Reloaded OwnedEntities array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Reloaded OwnedEntities array op not inherited."), bInherited);
				}

				{
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should have InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should have InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
				}
			});

			It("Full_Empty_Base", [this]()
			{
				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));

				// Override at the array level (Full/Replace override of OwnedEntities)
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);
				UE::SendOverridePropertyEvent(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: clear OwnedEntities array
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					for (TNonNullPtr<verse::entity> Ent : CDO->GetEntities())
					{
						UE::SceneGraphAPI::RemoveOwnedEntity(CDO, Ent);
					}
				});

				{
					// Full/Replace array override preserves Instance array: still 2 entities
					ENTITY_TEST_EQUAL(TEXT("Instance should still have 2 sub-entities (Full override)."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
					{
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Instance->GetEntities()[1].Get());
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Replace after base clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("No sub-entities after clear+compile."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 0);
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have no sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 0);
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
				{
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded sub-entity[0] should be valid."), ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded sub-entity[1] should be valid."), ReloadedInstance->GetEntities()[1].Get());
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded no sub-entities after clear+compile."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 0);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 2)
				{
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 sub-entity[0] should be valid."), ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 sub-entity[1] should be valid."), ReloadedInstance2->GetEntities()[1].Get());
				}
			});

			It("Full_Change_Base_SubObj", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* TestIntProperty = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the TestInt property"), TestIntProperty);

				// Override at the array level (Full/Replace override of OwnedEntities)
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);
				UE::SendOverridePropertyEvent(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change OwnedEntities[0]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					FProperty* IntProp = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntProp) { return; }
					verse::test_prefab_entity* SubEntity = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(SubEntity, TEXT("Expecting sub-entity at index 0"));
					SubEntity->TestInt.Init(NewTestIntValue, SubEntity);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
				});

				{
					// Full override protects Instance from base change
					ENTITY_TEST_EQUAL(TEXT("Instance should still have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Entity1);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
						{
							verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
							if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					if (NewInst && FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should have InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should have InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should have InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should have InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
				}
			});

			It("Add_SubObj_In_Derived", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* TestIntProperty = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the TestInt property"), TestIntProperty);

				// Add a new OwnedEntitie to Instance
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);

				verse::test_prefab_entity* NewSubEntity = NewObject<verse::test_prefab_entity>(Instance, TEXT("DerivedOwnedEntitiesArray1"), RF_Transactional);
				UE::SceneGraphAPI::AddEntity(Instance, NewSubEntity);

				FPropertyChangedEvent InstEvent(OwnedEntitiesProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 2);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				InstEvent.ObjectIteratorIndex = 0;

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Item op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change OwnedEntities[0]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					FProperty* IntProp = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntProp) { return; }
					verse::test_prefab_entity* SubEntity = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(SubEntity, TEXT("Expecting sub-entity at index 0"));
					SubEntity->TestInt.Init(NewTestIntValue, SubEntity);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
				});

				{
					// Add override protects the 3rd element; base change propagates to existing
					ENTITY_TEST_EQUAL(TEXT("Instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 3)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Entity1);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[2].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[2] should be valid."), Entity2);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] TestInt should be InitialTestIntValue."), Entity2->TestInt, InitialTestIntValue);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray1."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named OwnedEntitiesArray11."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] should be named DerivedOwnedEntitiesArray1."), Instance->GetEntities()[2].Get()->GetName(), FString(TEXT("DerivedOwnedEntitiesArray1")));
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified after base change."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Item op still Add after base change."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
						ENTITY_TEST_FALSE(TEXT("Item op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count 2 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
						{
							verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
							if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 3);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 3)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[2].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[2] should be valid."), Entity2);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] TestInt should be InitialTestIntValue."), Entity2->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] should be named DerivedOwnedEntitiesArray1."), ReloadedInstance->GetEntities()[2].Get()->GetName(), FString(TEXT("DerivedOwnedEntitiesArray1")));
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Reloaded item op not inherited."), bInherited);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 2 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 3);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 3)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[2].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[2] should be valid."), Entity2);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[2] TestInt should be InitialTestIntValue."), Entity2->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance2->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance2->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[2] should be named DerivedOwnedEntitiesArray1."), ReloadedInstance2->GetEntities()[2].Get()->GetName(), FString(TEXT("DerivedOwnedEntitiesArray1")));
				}

				{
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 count 2 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
					}
				}
			});

			It("Add_SubObj_And_Remove", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));

				// Add a new entity to Instance then immediately remove it
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);

				verse::test_prefab_entity* NewSubEntity = NewObject<verse::test_prefab_entity>(Instance, TEXT("DerivedOwnedEntitiesArray1"), RF_Transactional);
				const int32 NewCompIndex = FEntityAutomationAccess::GetNumOwnedEntities(Instance);
				UE::SceneGraphAPI::AddEntity(Instance, NewSubEntity);

				FPropertyChangedEvent InstEvent(OwnedEntitiesProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), NewCompIndex);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				InstEvent.ObjectIteratorIndex = 0;

				// Remove it - add+remove cancels out to no override
				{
					verse::test_prefab_entity* RemovedSubEntity = Cast<verse::test_prefab_entity>(Instance->GetEntities()[NewCompIndex].Get());
					(void)RemovedSubEntity;
					UE::SceneGraphAPI::RemoveOwnedEntity(Instance, Instance->GetEntities()[NewCompIndex]);
					InstEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be None after add+remove."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Item op should be None after add+remove."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
				ENTITY_TEST_EQUAL(TEXT("State should be NoOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change OwnedEntities[0]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
					FProperty* IntProp = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntProp) { return; }
					verse::test_prefab_entity* SubEntity = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(SubEntity, TEXT("Expecting sub-entity at index 0"));
					SubEntity->TestInt.Init(NewTestIntValue, SubEntity);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
				});

				{
					// No override - base change propagates
					ENTITY_TEST_EQUAL(TEXT("Instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Entity1);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray1."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named OwnedEntitiesArray11."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still None after base change."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Item op still None after base change."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
						ENTITY_TEST_TRUE(TEXT("Item op inherited after base change."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op still None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						ENTITY_TEST_EQUAL(TEXT("State still NoOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op still None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State still NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count 2 after clear+compile."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
						{
							verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
							if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded item op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_TRUE(TEXT("Reloaded item op inherited."), bInherited);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance2->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance2->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
				}
			});

			It("Add_SubObj_Untrack_And_Remove", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));

				// Add a new entity WITHOUT tracking the add, then remove it WITH tracking
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);

				verse::test_prefab_entity* NewSubEntity = NewObject<verse::test_prefab_entity>(Instance, TEXT("DerivedOwnedEntitiesArray1"), RF_Transactional);
				const int32 NewCompIndex = FEntityAutomationAccess::GetNumOwnedEntities(Instance);
				UE::SceneGraphAPI::AddEntity(Instance, NewSubEntity);

				FPropertyChangedEvent InstEvent(OwnedEntitiesProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), NewCompIndex);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				InstEvent.ObjectIteratorIndex = 0;

				// Remove it - tracked remove of an untracked add
				{
					verse::test_prefab_entity* RemovedSubEntity = Cast<verse::test_prefab_entity>(Instance->GetEntities()[NewCompIndex].Get());
					(void)RemovedSubEntity;
					UE::SceneGraphAPI::RemoveOwnedEntity(Instance, Instance->GetEntities()[NewCompIndex]);
					InstEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Item op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
				ENTITY_TEST_EQUAL(TEXT("State should be NoOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change OwnedEntities[0]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
					FProperty* IntProp = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntProp) { return; }
					verse::test_prefab_entity* SubEntity = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(SubEntity, TEXT("Expecting sub-entity at index 0"));
					SubEntity->TestInt.Init(NewTestIntValue, SubEntity);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
				});

				{
					ENTITY_TEST_EQUAL(TEXT("Instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Entity1);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray1."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named OwnedEntitiesArray11."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still None after base change."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Item op still None after base change."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
						ENTITY_TEST_TRUE(TEXT("Item op inherited after base change."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op still None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						ENTITY_TEST_EQUAL(TEXT("State still NoOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op still None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State still NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count 2 after clear+compile."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
						{
							verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
							if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded item op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_TRUE(TEXT("Reloaded item op inherited."), bInherited);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance2->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance2->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
				}
			});

			It("Add_SubObj_In_Base_And_Derived", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));

				// Add a new entity to Instance
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);

				verse::test_prefab_entity* NewSubEntity = NewObject<verse::test_prefab_entity>(Instance, TEXT("DerivedOwnedEntitiesArray1"), RF_Transactional);
				UE::SceneGraphAPI::AddEntity(Instance, NewSubEntity);

				FPropertyChangedEvent InstEvent(OwnedEntitiesProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 2);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				InstEvent.ObjectIteratorIndex = 0;

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Item op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change [0]->TestInt and also add OwnedEntitiesArray2 at index 2
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
					FProperty* IntProp = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntProp) { return; }
					verse::test_prefab_entity* SubEntity = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(SubEntity, TEXT("Expecting sub-entity at index 0"));
					SubEntity->TestInt.Init(NewTestIntValue, SubEntity);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
					verse::test_prefab_entity* NewBaseComp = NewObject<verse::test_prefab_entity>(CDO, TEXT("OwnedEntitiesArray2"), RF_Public | RF_ArchetypeObject);
					UE::SceneGraphAPI::AddEntity(CDO, NewBaseComp);
				});

				{
					// Item shifts to index 3; base new item at index 2
					ENTITY_TEST_EQUAL(TEXT("Instance should have 4 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 4);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 4)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Entity1);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[2].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[2] should be valid."), Entity2);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] TestInt should be InitialTestIntValue."), Entity2->TestInt, InitialTestIntValue);
						verse::test_prefab_entity* Entity3 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[3].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[3] should be valid."), Entity3);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[3] TestInt should be InitialTestIntValue."), Entity3->TestInt, InitialTestIntValue);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray1."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named OwnedEntitiesArray11."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] should be named OwnedEntitiesArray2."), Instance->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[3] should be named DerivedOwnedEntitiesArray1."), Instance->GetEntities()[3].Get()->GetName(), FString(TEXT("DerivedOwnedEntitiesArray1")));
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						// Item shifted to index 3 after base added at index 2
						InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 3);
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Item op still Add at new index 3."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
						ENTITY_TEST_FALSE(TEXT("Item op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count 3 after clear (base only)."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 3);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 3)
						{
							ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray1."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
							ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named OwnedEntitiesArray11."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
							ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] should be named OwnedEntitiesArray2."), Instance->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 3)
					{
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should be named OwnedEntitiesArray1."), NewInst->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[1] should be named OwnedEntitiesArray11."), NewInst->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[2] should be named OwnedEntitiesArray2."), NewInst->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 4 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 4);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 4)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[2].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[2] should be valid."), Entity2);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] TestInt should be InitialTestIntValue."), Entity2->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity3 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[3].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[3] should be valid."), Entity3);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[3] TestInt should be InitialTestIntValue."), Entity3->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] should be named OwnedEntitiesArray2."), ReloadedInstance->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[3] should be named DerivedOwnedEntitiesArray1."), ReloadedInstance->GetEntities()[3].Get()->GetName(), FString(TEXT("DerivedOwnedEntitiesArray1")));
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Reloaded item op not inherited."), bInherited);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 3 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 3)
					{
						ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] should be named OwnedEntitiesArray2."), ReloadedInstance->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 4 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 4);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 4)
				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance2->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance2->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[2] should be named OwnedEntitiesArray2."), ReloadedInstance2->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[3] should be named DerivedOwnedEntitiesArray1."), ReloadedInstance2->GetEntities()[3].Get()->GetName(), FString(TEXT("DerivedOwnedEntitiesArray1")));
				}

				{
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 count 3 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 3)
					{
						ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance2->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance2->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[2] should be named OwnedEntitiesArray2."), ReloadedInstance2->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
					}
				}
			});

			It("Add_SubObj_In_Base_And_Derived_With_Same_Name", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));

				// Derived adds OwnedEntitiesArray2 - same name that base will also add
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);

				verse::test_prefab_entity* NewSubEntity = NewObject<verse::test_prefab_entity>(Instance, TEXT("OwnedEntitiesArray2"), RF_Transactional);
				UE::SceneGraphAPI::AddEntity(Instance, NewSubEntity);

				FPropertyChangedEvent InstEvent(OwnedEntitiesProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 2);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				InstEvent.ObjectIteratorIndex = 0;

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Item op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change [0]->TestInt, add OwnedEntitiesArray2 (same name), set [2]->TestInt
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
					FProperty* IntProp = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntProp) { return; }
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(Entity0, TEXT("Expecting sub-entity at index 0"));
					Entity0->TestInt.Init(NewTestIntValue, Entity0);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
					verse::test_prefab_entity* NewBaseComp = NewObject<verse::test_prefab_entity>(CDO, TEXT("OwnedEntitiesArray2"), RF_Public | RF_ArchetypeObject);
					UE::SceneGraphAPI::AddEntity(CDO, NewBaseComp);
					verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(CDO->GetEntities()[2].Get());
					checkf(Entity2, TEXT("Expecting sub-entity at index 2"));
					Entity2->TestInt.Init(NewTestIntValue, Entity2);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 2);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
				});
				{
					// Same-name merge: count stays 3 (Item unified with base item)
					ENTITY_TEST_EQUAL(TEXT("Instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 3)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Entity1);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[2].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[2] should be valid."), Entity2);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] TestInt should be NewTestIntValue."), Entity2->TestInt, NewTestIntValue);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray1."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named OwnedEntitiesArray11."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] should be named OwnedEntitiesArray2."), Instance->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Item op still Add at index 2 (no shift - same name merged)."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
						ENTITY_TEST_FALSE(TEXT("Item op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count still 3 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 3);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 3)
						{
							verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
							if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
							verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[2].Get());
							if (Entity2) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] should have NewTestIntValue."), Entity2->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 3)
					{
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[2] should be named OwnedEntitiesArray2."), NewInst->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[2].Get());
						if (Entity2) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[2] should have NewTestIntValue."), Entity2->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 3);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 3)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[2].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[2] should be valid."), Entity2);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] TestInt should be NewTestIntValue."), Entity2->TestInt, NewTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] should be named OwnedEntitiesArray2."), ReloadedInstance->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Reloaded item op not inherited."), bInherited);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 3 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 3)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[2].Get());
						if (Entity2) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] should have NewTestIntValue after clear."), Entity2->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 3);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 3)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[2].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[2] should be valid."), Entity2);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[2] TestInt should be NewTestIntValue."), Entity2->TestInt, NewTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance2->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance2->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[2] should be named OwnedEntitiesArray2."), ReloadedInstance2->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
				}

				{
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 count 3 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 3)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[2].Get());
						if (Entity2) { ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[2] should have NewTestIntValue after clear."), Entity2->TestInt, NewTestIntValue); }
					}
				}
			});

			It("Add_SubObj_In_Base_And_Derived_With_Same_Name2", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* IntProp = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the TestInt property"), IntProp);

				// Derived adds OwnedEntitiesArray2 (same name as base will add) and sets [2]->TestInt
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);

				verse::test_prefab_entity* NewSubEntity = NewObject<verse::test_prefab_entity>(Instance, TEXT("OwnedEntitiesArray2"), RF_Transactional);
				UE::SceneGraphAPI::AddEntity(Instance, NewSubEntity);

				FPropertyChangedEvent InstEvent(OwnedEntitiesProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 2);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				InstEvent.ObjectIteratorIndex = 0;

				verse::test_prefab_entity* NewCompAdded = Cast<verse::test_prefab_entity>(Instance->GetEntities()[2].Get());
				if (NewCompAdded) { NewCompAdded->TestInt.Init(NewTestIntValue, NewCompAdded); }
				{
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					AddPropertyToEditChain(Chain, IntProp);
					FPropertyChangedEvent Event(IntProp);
					TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
					ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 2);
					Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
					Event.ObjectIteratorIndex = 0;
					UE::SendOverridePropertyEvent(Instance, Event, Chain);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Item op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change [0]->TestInt and add OwnedEntitiesArray2 (same name merge - no [2]->TestInt change in base)
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					FProperty* IntPropLocal = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntPropLocal) { return; }
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(Entity0, TEXT("Expecting sub-entity at index 0"));
					Entity0->TestInt.Init(NewTestIntValue, Entity0);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntPropLocal);
						FPropertyChangedEvent Event(IntPropLocal);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
					verse::test_prefab_entity* NewBaseComp = NewObject<verse::test_prefab_entity>(CDO, TEXT("OwnedEntitiesArray2"), RF_Public | RF_ArchetypeObject);
					UE::SceneGraphAPI::AddEntity(CDO, NewBaseComp);
				});

				{
					// Same-name merge: count stays 3, derived's [2]->TestInt wins
					ENTITY_TEST_EQUAL(TEXT("Instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 3)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Entity1);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[2].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[2] should be valid."), Entity2);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] TestInt should be NewTestIntValue."), Entity2->TestInt, NewTestIntValue);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray1."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named OwnedEntitiesArray11."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] should be named OwnedEntitiesArray2."), Instance->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Item op still Add at index 2."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
						ENTITY_TEST_FALSE(TEXT("Item op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count still 3 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 3);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 3)
						{
							verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
							if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
							verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[2].Get());
							if (Entity2) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] should have InitialTestIntValue after clear."), Entity2->TestInt, InitialTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst20"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 3)
					{
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[2] should be named OwnedEntitiesArray2."), NewInst->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[2].Get());
						if (Entity2) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[2] should have InitialTestIntValue."), Entity2->TestInt, InitialTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 3);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 3)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[2].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[2] should be valid."), Entity2);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] TestInt should be NewTestIntValue."), Entity2->TestInt, NewTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] should be named OwnedEntitiesArray2."), ReloadedInstance->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Reloaded item op not inherited."), bInherited);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 3 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 3)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[2].Get());
						if (Entity2) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] should have InitialTestIntValue after clear."), Entity2->TestInt, InitialTestIntValue); }
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 3);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 3)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[2].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[2] should be valid."), Entity2);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[2] TestInt should be NewTestIntValue."), Entity2->TestInt, NewTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance2->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance2->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[2] should be named OwnedEntitiesArray2."), ReloadedInstance2->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
				}

				{
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 count 3 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 3)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[2].Get());
						if (Entity2) { ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[2] should have InitialTestIntValue after clear."), Entity2->TestInt, InitialTestIntValue); }
					}
				}
			});

			It("Remove_SubObj_In_Derived", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* IntProp = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the TestInt property"), IntProp);

				// Override [0]->TestInt before removing it
				{
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					AddPropertyToEditChain(Chain, IntProp);
					FPropertyChangedEvent Event(IntProp);
					TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
					ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
					Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
					Event.ObjectIteratorIndex = 0;
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
					checkf(Entity0, TEXT("Expecting sub-entity at index 0"));
					Entity0->TestInt.Init(NewTestIntValue, Entity0);
					UE::SendOverridePropertyEvent(Instance, Event, Chain);
				}

				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);
				// Remove entity at index 0 - keep a local reference for GC safety
				verse::test_prefab_entity* RemovedSubEntity = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
				checkf(RemovedSubEntity, TEXT("Expecting sub-entity at index 0 before removal"));
				UE::SceneGraphAPI::RemoveOwnedEntity(Instance, Instance->GetEntities()[0]);
				(void)RemovedSubEntity; // keep-alive

				FPropertyChangedEvent InstEvent(OwnedEntitiesProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				InstEvent.ObjectIteratorIndex = 0;

				{
					// Removed entity's Int op should be Replace
					FEditPropertyChain IntChain;
					AddPropertyToEditChain(IntChain, IntProp);
					ENTITY_TEST_EQUAL(TEXT("Removed comp's TestInt op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(RemovedSubEntity, FPropertyChangedEvent(IntProp), IntChain), EOverriddenPropertyOperation::Replace);

					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change [0]->TestInt
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					FProperty* IntPropLocal = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntPropLocal) { return; }
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(Entity0, TEXT("Expecting sub-entity at index 0"));
					Entity0->TestInt.Init(NewTestIntValue, Entity0);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntPropLocal);
						FPropertyChangedEvent Event(IntPropLocal);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
				});

				{
					// After compile: array has 1 element (original [1] is now [0])
					ENTITY_TEST_EQUAL(TEXT("Instance should have 1 sub-entity after remove."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 1);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 1)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray11."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count restored to 2 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
						{
							verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
							if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
							verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
							if (Entity1) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should have InitialTestIntValue after clear."), Entity1->TestInt, InitialTestIntValue); }
							ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray1."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
							ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named OwnedEntitiesArray11."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst21"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[1].Get());
						if (Entity1) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[1] should have InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue); }
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should be named OwnedEntitiesArray1."), NewInst->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[1] should be named OwnedEntitiesArray11."), NewInst->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 1 sub-entity."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 1);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 1)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 2 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
						if (Entity1) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should have InitialTestIntValue after clear."), Entity1->TestInt, InitialTestIntValue); }
						ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 1 sub-entity."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 1);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 1)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should be named OwnedEntitiesArray11."), ReloadedInstance2->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
				}
			});

			It("Remove_SubObj_In_Derived_Add_SubObj_In_Base", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));

				// Derived: remove entity at index 0
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);

				UE::SceneGraphAPI::RemoveOwnedEntity(Instance, Instance->GetEntities()[0]);

				FPropertyChangedEvent InstEvent(OwnedEntitiesProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				InstEvent.ObjectIteratorIndex = 0;

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change [0]->TestInt, add OwnedEntitiesArray2
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
					FProperty* IntPropLocal = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntPropLocal) { return; }
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(Entity0, TEXT("Expecting sub-entity at index 0"));
					Entity0->TestInt.Init(NewTestIntValue, Entity0);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntPropLocal);
						FPropertyChangedEvent Event(IntPropLocal);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
					verse::test_prefab_entity* NewBaseComp = NewObject<verse::test_prefab_entity>(CDO, TEXT("OwnedEntitiesArray2"), RF_Public | RF_ArchetypeObject);
					UE::SceneGraphAPI::AddEntity(CDO, NewBaseComp);
				});

				{
					// After compile: derived has 2 elements (removed [0], kept [1], base added [2])
					ENTITY_TEST_EQUAL(TEXT("Instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Entity1);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray11."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named OwnedEntitiesArray2."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count 3 after clear (base has 3)."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 3);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 3)
						{
							verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
							if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
							verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
							if (Entity1) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should have InitialTestIntValue after clear."), Entity1->TestInt, InitialTestIntValue); }
							verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[2].Get());
							if (Entity2) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] should have InitialTestIntValue after clear."), Entity2->TestInt, InitialTestIntValue); }
							ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray1."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
							ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named OwnedEntitiesArray11."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
							ENTITY_TEST_EQUAL(TEXT("Sub-entity[2] should be named OwnedEntitiesArray2."), Instance->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst22"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 3 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 3)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[1].Get());
						if (Entity1) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[1] should have InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue); }
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[2].Get());
						if (Entity2) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[2] should have InitialTestIntValue."), Entity2->TestInt, InitialTestIntValue); }
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should be named OwnedEntitiesArray1."), NewInst->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[1] should be named OwnedEntitiesArray11."), NewInst->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[2] should be named OwnedEntitiesArray2."), NewInst->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named OwnedEntitiesArray2."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 3 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 3);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 3)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
						if (Entity1) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should have InitialTestIntValue after clear."), Entity1->TestInt, InitialTestIntValue); }
						verse::test_prefab_entity* Entity2 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[2].Get());
						if (Entity2) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] should have InitialTestIntValue after clear."), Entity2->TestInt, InitialTestIntValue); }
						ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[2] should be named OwnedEntitiesArray2."), ReloadedInstance->GetEntities()[2].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should be named OwnedEntitiesArray11."), ReloadedInstance2->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should be named OwnedEntitiesArray2."), ReloadedInstance2->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray2")));
				}
			});

			It("Second_Full_Empty_Base", [this]()
			{
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));

				// Change instance: override entity at index 1
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);
				FPropertyChangedEvent InstEvent(OwnedEntitiesProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 1);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ValueSet;
				InstEvent.ObjectIteratorIndex = 0;
				UE::SendOverridePropertyEvent(Instance, InstEvent, InstChain);

				UE::SendOverrideAllObjectPropertiesEvent(Instance->GetEntities()[1].Get());
				verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
				checkf(Entity1, TEXT("Expecting sub-entity at index 1"));
				Entity1->TestInt.Init(NewTestIntValue, Entity1);

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance->GetEntities()[1].Get(), FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Sub-entity[1] op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Array item op not inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: empty the entities array
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::RemoveOwnedEntity(CDO, CDO->GetEntities()[1]);
					UE::SceneGraphAPI::RemoveOwnedEntity(CDO, CDO->GetEntities()[0]);
				});

				{
					// After compile: overridden entity survived base clear, now at index 0
					ENTITY_TEST_EQUAL(TEXT("Instance should have 1 sub-entity."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 1);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 1)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
					}

					{
						bool bInherited = false;
						FEditPropertyChain Chain;
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance->GetEntities()[0].Get(), FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Sub-entity[0] op not inherited."), bInherited);
					}

					{
						// Entity shifted from index 1 to 0; update map accordingly
						bool bInherited = false;
						InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						ENTITY_TEST_EQUAL(TEXT("Array item op should still be Add at index 0."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
						ENTITY_TEST_FALSE(TEXT("Array item op not inherited."), bInherited);
					}

					{
						// Clear overrides
						ENTITY_TEST_EQUAL(TEXT("Root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count 0 after clear (base is empty)."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 0);
					}
				}

				{
					// Check newly created object
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst23"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 0 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 0);
				}

				// Add expected warning for Cut&Paste only (T3D format cannot resolve Verse VNI class paths)
				if (SaveFunc == &FEntitySerializationTestHelpers::SaveObjectToT3DString)
				{
					AddExpectedError( TEXT("ObjectProperty.*OwnedEntities: unresolved reference.*SimplePrefab_.*OwnedEntitiesArray11.*"), EAutomationExpectedErrorFlags::MatchType::Exact);
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 1 sub-entity."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 1);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 1)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance->GetEntities()[0].Get(), FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded Sub-entity[0] op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Reloaded array item op not inherited."), bInherited);
				}

				{
					// Clear overrides (whole array)
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 0 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 0);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 1 sub-entity."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 1);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 1)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] TestInt should be NewTestIntValue."), Entity0->TestInt, NewTestIntValue);
				}

				{
					// Clear overrides (item-level)
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 count 0 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 0);
				}
			});

			It("Second_Empty_Base", [this]()
			{
				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));

				// Change instance: override all properties on entity at index 1
				UE::SendOverrideAllObjectPropertiesEvent(Instance->GetEntities()[1].Get());

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance->GetEntities()[1].Get(), FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Sub-entity[1] op not inherited."), bInherited);
				}

				{
					// Array-level op is None (no item was explicitly added via SendOverridePropertyEvent)
					bool bInherited = false;
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					ENTITY_TEST_EQUAL(TEXT("Array op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
				}

				FString SavedInfo = SaveFunc(*Instance);

				// Base: empty the OwnedEntities array
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::RemoveOwnedEntity(CDO, CDO->GetEntities()[1]);
					UE::SceneGraphAPI::RemoveOwnedEntity(CDO, CDO->GetEntities()[0]);
				});

				{
					// After compile: object-level override lost when base cleared; array is empty
					ENTITY_TEST_EQUAL(TEXT("Instance should have 0 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 0);

					{
						bool bInherited = false;
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
						ENTITY_TEST_EQUAL(TEXT("Array op should be None after base clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain, &bInherited), EOverriddenPropertyOperation::None);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}
				}

				{
					// Check newly created object
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst24"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 0 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 0);
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 0 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 0);

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					ENTITY_TEST_EQUAL(TEXT("Instance array op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 0 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 0);
			});

			It("Remove_SubObj_And_Readd", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntitiesProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntitiesProperty, TEXT("Expecting the OwnedEntities property"));

				// Derived: remove entity at index 1, then re-add it
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntitiesProperty);
				UE::SceneGraphAPI::RemoveOwnedEntity(Instance, Instance->GetEntities()[1]);
				FPropertyChangedEvent InstEvent(OwnedEntitiesProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 1);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				InstEvent.ObjectIteratorIndex = 0;

				verse::test_prefab_entity* ReaddedComp = NewObject<verse::test_prefab_entity>(Instance, TEXT("DerivedOwnedEntitiesArray11"), RF_Public | RF_ArchetypeObject);
				UE::SceneGraphAPI::AddEntity(Instance, ReaddedComp);
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Array item op not inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: set OwnedEntity[1]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
					FProperty* IntPropLocal = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntPropLocal) { return; }
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(CDO->GetEntities()[1].Get());
					checkf(Entity1, TEXT("Expecting sub-entity at index 1"));
					Entity1->TestInt.Init(NewTestIntValue, Entity1);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntPropLocal);
						FPropertyChangedEvent Event(IntPropLocal);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 1);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
				});

				{
					// After compile: count=2; re-added [1] picks up base's new value
					ENTITY_TEST_EQUAL(TEXT("Instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[0] should be valid."), Entity0);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Sub-entity[1] should be valid."), Entity1);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray1."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named DerivedOwnedEntitiesArray11."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("DerivedOwnedEntitiesArray11")));
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array item op still Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
						ENTITY_TEST_FALSE(TEXT("Array item op not inherited."), bInherited);
					}

					{
						// Clear overrides
						ENTITY_TEST_EQUAL(TEXT("Root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count 2 after clear (base has 2)."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
						{
							verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
							if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should have InitialTestIntValue after clear."), Entity0->TestInt, InitialTestIntValue); }
							verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
							if (Entity1) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should have NewTestIntValue after clear."), Entity1->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					// Check newly created object
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst25"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should have InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue); }
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[1].Get());
						if (Entity1) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[1] should have NewTestIntValue."), Entity1->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named DerivedOwnedEntitiesArray11."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("DerivedOwnedEntitiesArray11")));
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Reloaded array item op not inherited."), bInherited);
				}

				{
					// Clear overrides (whole array)
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_EQUAL(TEXT("Reloaded state should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(ReloadedInstance), EOverriddenState::HasOverrides);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, OwnedEntitiesProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(OwnedEntitiesProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded state NoOverrides after clear."), FOverridableManager::Get().GetOverriddenState(ReloadedInstance), EOverriddenState::NoOverrides);
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 2 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should have InitialTestIntValue after clear."), Entity0->TestInt, InitialTestIntValue); }
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance->GetEntities()[1].Get());
						if (Entity1) { ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should have NewTestIntValue after clear."), Entity1->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 2)
				{
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[0] should be valid."), Entity0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue);
					verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[1].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Sub-entity[1] should be valid."), Entity1);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should be named OwnedEntitiesArray1."), ReloadedInstance2->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should be named DerivedOwnedEntitiesArray11."), ReloadedInstance2->GetEntities()[1].Get()->GetName(), FString(TEXT("DerivedOwnedEntitiesArray11")));
				}

				{
					// Clear overrides (item-level: clear the Add at index 1; leaves Remove in effect)
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 count 1 after item clear."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 1);
					if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 1)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(ReloadedInstance2->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should have InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue); }
					}
				}
			});

			It("Add_And_Remove_SubObj_In_Derived", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* OwnedEntityProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
				checkf(OwnedEntityProperty, TEXT("Expecting the OwnedEntities property"));

				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, OwnedEntityProperty);

				// add new entity at end

				verse::test_prefab_entity* NewSubEntity = NewObject<verse::test_prefab_entity>(Instance, TEXT("DerivedSubEntity"), RF_Transactional);
				const int32 NewCompIndex = FEntityAutomationAccess::GetNumOwnedEntities(Instance);
				UE::SceneGraphAPI::AddEntity(Instance, NewSubEntity);

				FPropertyChangedEvent AddEvent(OwnedEntityProperty);
				TMap<FPropertyChangeEventContainerKey, int32> AddArrayIndex;
				AddArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), NewCompIndex);
				AddEvent.SetArrayIndexPerObject(MakeArrayView(&AddArrayIndex, 1));
				AddEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				AddEvent.ObjectIteratorIndex = 0;

				// remove inherited entity at index 0
				verse::test_prefab_entity* RemovedSubEntity = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
				(void)RemovedSubEntity;
				UE::SceneGraphAPI::RemoveOwnedEntity(Instance, Instance->GetEntities()[0]);
				FPropertyChangedEvent RemoveEvent(OwnedEntityProperty);
				TMap<FPropertyChangeEventContainerKey, int32> RemoveArrayIndex;
				RemoveArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
				RemoveEvent.SetArrayIndexPerObject(MakeArrayView(&RemoveArrayIndex, 1));
				RemoveEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				RemoveEvent.ObjectIteratorIndex = 0;

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntityProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change OwnedEntitiesArray1->TestInt (the removed entity) to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* EntitiesProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
					checkf(EntitiesProp, TEXT("Expecting the OwnedEntities property"));
					static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
					FProperty* IntProp = verse::test_prefab_entity::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntProp) { return; }
					verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(CDO->GetEntities()[0].Get());
					checkf(Entity0, TEXT("Expecting sub-entity at index 0"));
					Entity0->TestInt.Init(NewTestIntValue, Entity0);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, EntitiesProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetOwnedEntitiesPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
				});

				{
					// After compile: remove override preserved; instance has OwnedEntitiesArray11 + DerivedEntity
					ENTITY_TEST_EQUAL(TEXT("Instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
					{
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray11."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named DerivedSubEntity."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("DerivedSubEntity")));
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] TestInt should be InitialTestIntValue."), Entity0->TestInt, InitialTestIntValue); }
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
						if (Entity1) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] TestInt should be InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue); }
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified after compile."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(OwnedEntityProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count restored to 2 after clear."), FEntityAutomationAccess::GetNumOwnedEntities(Instance), 2);
						if (FEntityAutomationAccess::GetNumOwnedEntities(Instance) == 2)
						{
							verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[0].Get());
							if (Entity0) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should have NewTestIntValue after clear."), Entity0->TestInt, NewTestIntValue); }
							verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(Instance->GetEntities()[1].Get());
							if (Entity1) { ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should have InitialTestIntValue after clear."), Entity1->TestInt, InitialTestIntValue); }
							ENTITY_TEST_EQUAL(TEXT("Sub-entity[0] should be named OwnedEntitiesArray1."), Instance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
							ENTITY_TEST_EQUAL(TEXT("Sub-entity[1] should be named OwnedEntitiesArray11."), Instance->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
						}
					}
				}

				{
					// New instance from BasePrefab: no instance overrides; inherits base
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst26"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(NewInst), 2);
					if (FEntityAutomationAccess::GetNumOwnedEntities(NewInst) == 2)
					{
						verse::test_prefab_entity* Entity0 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[0].Get());
						if (Entity0) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should have NewTestIntValue."), Entity0->TestInt, NewTestIntValue); }
						verse::test_prefab_entity* Entity1 = Cast<verse::test_prefab_entity>(NewInst->GetEntities()[1].Get());
						if (Entity1) { ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[1] should have InitialTestIntValue."), Entity1->TestInt, InitialTestIntValue); }
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[0] should be named OwnedEntitiesArray1."), NewInst->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray1")));
						ENTITY_TEST_EQUAL(TEXT("New instance Sub-entity[1] should be named OwnedEntitiesArray11."), NewInst->GetEntities()[1].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance) == 2)
				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[0] should be named OwnedEntitiesArray11."), ReloadedInstance->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded Sub-entity[1] should be named DerivedSubEntity."), ReloadedInstance->GetEntities()[1].Get()->GetName(), FString(TEXT("DerivedSubEntity")));
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(OwnedEntityProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 sub-entities."), FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetNumOwnedEntities(ReloadedInstance2) == 2)
				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[0] should be named OwnedEntitiesArray11."), ReloadedInstance2->GetEntities()[0].Get()->GetName(), FString(TEXT("OwnedEntitiesArray11")));
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Sub-entity[1] should be named DerivedSubEntity."), ReloadedInstance2->GetEntities()[1].Get()->GetName(), FString(TEXT("DerivedSubEntity")));
				}
			});
		}); // Inherited prefabs
	});
}

} // namespace FPrefabTests

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR

#undef LOCTEXT_NAMESPACE
