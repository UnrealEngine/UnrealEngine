// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PrefabTestBase.h"

#include "Component.h"
#include "Entity.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverrideEventHelper.h"
#include "VerseVM/VVMNames.h"

#define LOCTEXT_NAMESPACE "ComponentPrefabTests"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

namespace FPrefabTests
{

// TODO: Make this run in non EditorContext as well once the ALevelEntity::CreatePrefabFromEntity function supports that.
BEGIN_DEFINE_DERIVED_SPEC(FComponentPrefabTestsFixture, FPrefabTestsBaseFixture,
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_DERIVED_SPEC(FComponentPrefabTestsFixture)

void FComponentPrefabTestsFixture::Define()
{
	DefineCommonSetup(TEXT("Component"), [this]()
	{
		Describe("Nested prefabs", [this]()
		{
			BeforeEach([this]()
			{
				CreateNestedPrefab(OuterPrefab, InnerPrefab);
			});


			It("No components on inner prefab entity", [this]()
			{
				InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
				ENTITY_TEST_EQUAL(TEXT("Inner instance should have no components."), FEntityAutomationAccess::GetNumEntityComponents(InnerInstance), 0);
				ENTITY_TEST_NULL(TEXT("Inner instance should have no test_component."), InnerInstance->GetComponentByType<verse::test_component>());

				OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
				ENTITY_TEST_EQUAL(TEXT("Outer instance should have one sub-entity."), OuterInstance->GetEntities().Num(), 1);

				for (const TNonNullPtr<verse::entity> SubEntity : OuterInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on outer instance should have no components."), FEntityAutomationAccess::GetNumEntityComponents(SubEntity), 0);
					ENTITY_TEST_NULL(TEXT("Sub-entity on outer instance should have no test_component."), SubEntity->GetComponentByType<verse::test_component>());
				}

				FString SavedInfo = SaveFunc(*OuterInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded outer instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded outer instance should have one sub-entity."), ReloadedInstance->GetEntities().Num(), 1);
				for (const TNonNullPtr<verse::entity> SubEntity : ReloadedInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on reloaded outer instance should have no components."), FEntityAutomationAccess::GetNumEntityComponents(SubEntity), 0);
					ENTITY_TEST_NULL(TEXT("Sub-entity on reloaded outer instance should have no test_component."), SubEntity->GetComponentByType<verse::test_component>());
				}
			});

			It("Adding test_component to inner prefab entity", [this]()
			{
				MutatePrefab(InnerPrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::CreateComponent<verse::test_component>(CDO);
				});

				InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
				ENTITY_TEST_EQUAL(TEXT("Inner instance should have one component."), FEntityAutomationAccess::GetNumEntityComponents(InnerInstance), 1);
				ENTITY_TEST_NOT_NULL(TEXT("Inner instance should have a test_component."), InnerInstance->GetComponentByType<verse::test_component>());

				OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
				ENTITY_TEST_EQUAL(TEXT("Outer instance should have one sub-entity."), OuterInstance->GetEntities().Num(), 1);

				for (const TNonNullPtr<verse::entity> SubEntity : OuterInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on outer instance should have one component."), FEntityAutomationAccess::GetNumEntityComponents(SubEntity), 1);
					ENTITY_TEST_NOT_NULL(TEXT("Sub-entity on outer instance should have a test_component."), SubEntity->GetComponentByType<verse::test_component>());
				}

				FString SavedInfo = SaveFunc(*OuterInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded outer instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded outer instance should have one sub-entity."), ReloadedInstance->GetEntities().Num(), 1);
				for (const TNonNullPtr<verse::entity> SubEntity : ReloadedInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on reloaded outer instance should have one component."), FEntityAutomationAccess::GetNumEntityComponents(SubEntity), 1);
					ENTITY_TEST_NOT_NULL(TEXT("Sub-entity on reloaded outer instance should have a test_component."), SubEntity->GetComponentByType<verse::test_component>());
				}
			});

			It("Adding test_component to inner prefab entity, removing it on outer prefab sub-entity", [this]()
			{
				MutatePrefab(InnerPrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::CreateComponent<verse::test_component>(CDO);
				});

				MutatePrefab(OuterPrefab, [](verse::entity* CDO)
				{
					for (TNonNullPtr<verse::entity> SubEntity : CDO->GetEntities())
					{
						if (verse::test_component* Comp = SubEntity->GetComponentByType<verse::test_component>())
						{
							UE::SceneGraphAPI::RemoveComponent(SubEntity, Comp);
						}
					}
				});

				InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
				ENTITY_TEST_EQUAL(TEXT("Inner instance should have one component."), FEntityAutomationAccess::GetNumEntityComponents(InnerInstance), 1);
				ENTITY_TEST_NOT_NULL(TEXT("Inner instance should have a test_component."), InnerInstance->GetComponentByType<verse::test_component>());

				OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
				ENTITY_TEST_EQUAL(TEXT("Outer instance should have one sub-entity."), OuterInstance->GetEntities().Num(), 1);

				for (const TNonNullPtr<verse::entity> SubEntity : OuterInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on outer instance should have no components (removed by outer prefab)."), FEntityAutomationAccess::GetNumEntityComponents(SubEntity), 0);
					ENTITY_TEST_NULL(TEXT("Sub-entity on outer instance should have no test_component."), SubEntity->GetComponentByType<verse::test_component>());
				}

				FString SavedInfo = SaveFunc(*OuterInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded outer instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded outer instance should have one sub-entity."), ReloadedInstance->GetEntities().Num(), 1);
				for (const TNonNullPtr<verse::entity> SubEntity : ReloadedInstance->GetEntities())
				{
					ENTITY_TEST_EQUAL(TEXT("Sub-entity on reloaded outer instance should have no components."), FEntityAutomationAccess::GetNumEntityComponents(SubEntity), 0);
					ENTITY_TEST_NULL(TEXT("Sub-entity on reloaded outer instance should have no test_component."), SubEntity->GetComponentByType<verse::test_component>());
				}
			});
		});

		Describe("Inherited prefabs", [this]()
		{
			BeforeEach([this]()
			{
				CreateInheritedPrefab(DerivedPrefab, BasePrefab);
			});


			It("No components on base prefab - derived has none", [this]()
			{
				BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
				ENTITY_TEST_EQUAL(TEXT("Base instance should have no components."), FEntityAutomationAccess::GetNumEntityComponents(BaseInstance), 0);
				ENTITY_TEST_NULL(TEXT("Base instance should have no test_component."), BaseInstance->GetComponentByType<verse::test_component>());

				DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
				ENTITY_TEST_EQUAL(TEXT("Derived instance should have no components."), FEntityAutomationAccess::GetNumEntityComponents(DerivedInstance), 0);
				ENTITY_TEST_NULL(TEXT("Derived instance should have no test_component."), DerivedInstance->GetComponentByType<verse::test_component>());

				FString SavedInfo = SaveFunc(*DerivedInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded Instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded Instance should have no components."), FEntityAutomationAccess::GetNumEntityComponents(ReloadedInstance), 0);
				ENTITY_TEST_NULL(TEXT("Reloaded Instance should have no test_component."), ReloadedInstance->GetComponentByType<verse::test_component>());
			});

			It("Adding test_component to base prefab - derived inherits it", [this]()
			{
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::CreateComponent<verse::test_component>(CDO);
				});

				BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
				ENTITY_TEST_EQUAL(TEXT("Base instance should have one component."), FEntityAutomationAccess::GetNumEntityComponents(BaseInstance), 1);
				ENTITY_TEST_NOT_NULL(TEXT("Base instance should have a test_component."), BaseInstance->GetComponentByType<verse::test_component>());

				DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
				ENTITY_TEST_EQUAL(TEXT("DerivedInstance should have one component (inherited from base)."), FEntityAutomationAccess::GetNumEntityComponents(DerivedInstance), 1);
				ENTITY_TEST_NOT_NULL(TEXT("DerivedInstance should have a test_component (inherited from base)."), DerivedInstance->GetComponentByType<verse::test_component>());

				FString SavedInfo = SaveFunc(*DerivedInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded DerivedInstance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded Instance should have one component."), FEntityAutomationAccess::GetNumEntityComponents(ReloadedInstance), 1);
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded Instance should have a test_component."), ReloadedInstance->GetComponentByType<verse::test_component>());
			});

			It("Adding test_component to base, removing it from derived", [this]()
			{
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::CreateComponent<verse::test_component>(CDO);
				});

				MutatePrefab(DerivedPrefab, [](verse::entity* CDO)
				{
					if (verse::test_component* Comp = CDO->GetComponentByType<verse::test_component>())
					{
						UE::SceneGraphAPI::RemoveComponent(CDO, Comp);
					}
				});

				BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
				ENTITY_TEST_EQUAL(TEXT("Base instance should have one component."), FEntityAutomationAccess::GetNumEntityComponents(BaseInstance), 1);
				ENTITY_TEST_NOT_NULL(TEXT("Base instance should have a test_component."), BaseInstance->GetComponentByType<verse::test_component>());

				DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
				ENTITY_TEST_EQUAL(TEXT("DerivedInstance should have no components (removed override)."), FEntityAutomationAccess::GetNumEntityComponents(DerivedInstance), 0);
				ENTITY_TEST_NULL(TEXT("DerivedInstance should have no test_component."), DerivedInstance->GetComponentByType<verse::test_component>());

				FString SavedInfo = SaveFunc(*DerivedInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded Instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded Instance should have no components."), FEntityAutomationAccess::GetNumEntityComponents(ReloadedInstance), 0);
				ENTITY_TEST_NULL(TEXT("Reloaded Instance should have no test_component."), ReloadedInstance->GetComponentByType<verse::test_component>());
			});

			It("Adding test_component to derived only", [this]()
			{
				MutatePrefab(DerivedPrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::CreateComponent<verse::test_component>(CDO);
				});

				BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
				ENTITY_TEST_EQUAL(TEXT("Base instance should have no components."), FEntityAutomationAccess::GetNumEntityComponents(BaseInstance), 0);
				ENTITY_TEST_NULL(TEXT("Base instance should have no test_component."), BaseInstance->GetComponentByType<verse::test_component>());

				DerivedInstance = CreateEntity(DerivedPrefab, TEXT("Instance"));
				ENTITY_TEST_EQUAL(TEXT("DerivedInstance should have one component."), FEntityAutomationAccess::GetNumEntityComponents(DerivedInstance), 1);
				ENTITY_TEST_NOT_NULL(TEXT("DerivedInstance should have a test_component."), DerivedInstance->GetComponentByType<verse::test_component>());

				FString SavedInfo = SaveFunc(*DerivedInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded Instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded Instance should have one component."), FEntityAutomationAccess::GetNumEntityComponents(ReloadedInstance), 1);
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded Instance should have a test_component."), ReloadedInstance->GetComponentByType<verse::test_component>());
			});

			It("Adding test_component to base and test_component_2 to derived - derived has both", [this]()
			{
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::CreateComponent<verse::test_component>(CDO);
				});

				MutatePrefab(DerivedPrefab, [](verse::entity* CDO)
				{
					UE::SceneGraphAPI::CreateComponent<verse::test_component_2>(CDO);
				});

				BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
				ENTITY_TEST_EQUAL(TEXT("Base instance should have one component."), FEntityAutomationAccess::GetNumEntityComponents(BaseInstance), 1);
				ENTITY_TEST_NOT_NULL(TEXT("Base instance should have a test_component."), BaseInstance->GetComponentByType<verse::test_component>());
				ENTITY_TEST_NULL(TEXT("Base instance should have no test_component_2."), BaseInstance->GetComponentByType<verse::test_component_2>());

				DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
				ENTITY_TEST_EQUAL(TEXT("DerivedInstance should have two components."), FEntityAutomationAccess::GetNumEntityComponents(DerivedInstance), 2);
				ENTITY_TEST_NOT_NULL(TEXT("DerivedInstance should have a test_component (from base)."), DerivedInstance->GetComponentByType<verse::test_component>());
				ENTITY_TEST_NOT_NULL(TEXT("DerivedInstance should have a test_component_2 (from derived)."), DerivedInstance->GetComponentByType<verse::test_component_2>());

				FString SavedInfo = SaveFunc(*DerivedInstance);
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded Instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded Instance should have two components."), FEntityAutomationAccess::GetNumEntityComponents(ReloadedInstance), 2);
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded Instance should have a test_component."), ReloadedInstance->GetComponentByType<verse::test_component>());
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded Instance should have a test_component_2."), ReloadedInstance->GetComponentByType<verse::test_component_2>());
			});
		});

		Describe("Engine port", [this]()
		{
			BeforeEach([this]()
			{
				verse::entity* LocalInstance = nullptr;
				CreateSimplePrefab(BasePrefab, LocalInstance);

				MutatePrefab(BasePrefab, [](verse::entity* CDO)
					{
						UE::SceneGraphAPI::AddComponent(CDO, NewObject<verse::test_prefab_component>(CDO, TEXT("ComponentsArray1"), RF_Transactional | RF_Public | RF_ArchetypeObject));
						UE::SceneGraphAPI::AddComponent(CDO, NewObject<verse::test_component_2>(CDO, TEXT("ComponentsArray11"), RF_Transactional | RF_Public | RF_ArchetypeObject));
					});

				Instance = CreateEntity(BasePrefab, TEXT("Instance"));
			});


			It("Int", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(TEXT("Components"));
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* TestIntProperty = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the TestInt property"), TestIntProperty);

				// Verify initial state
				ENTITY_TEST_EQUAL(TEXT("Instance should have two components."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
				verse::test_prefab_component* Comp = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
				ENTITY_TEST_NOT_NULL(TEXT("Instance should have a verse::test_prefab_component at [0]."), Comp);
				ENTITY_TEST_EQUAL(TEXT("Component[0] TestInt should initially be 0."), Comp->TestInt, InitialTestIntValue);
				verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
				ENTITY_TEST_NOT_NULL(TEXT("Instance should have a test_component_2 at [1]."), Comp1);

				// Build event/chain for Components[0]->TestInt
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);
				AddPropertyToEditChain(InstChain, TestIntProperty);
				FPropertyChangedEvent InstEvent(TestIntProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ObjectIteratorIndex = 0;

				// Mark Components[0]->TestInt as overridden on Instance (no value change)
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
					verse::test_prefab_component* CDOComp = Cast<verse::test_prefab_component>(CDO->GetComponents()[0].Get());
					checkf(CDOComp, TEXT("Expecting to find the test component at index 0 on CDO"));
					CDOComp->TestInt.Init(NewTestIntValue, CDOComp);

					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, ComponentsProperty);
					AddPropertyToEditChain(Chain, TestIntProperty);
					FPropertyChangedEvent Event(TestIntProperty);
					TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
					ArrayIndex.Add(ComponentsProperty, 0);
					Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
					Event.ObjectIteratorIndex = 0;
					UE::SendOverridePropertyEvent(CDO, Event, Chain);
				});

				{
					// Check re-instantiated Instance: override preserved, still has initial value
					ENTITY_TEST_EQUAL(TEXT("Instance should still have two components after base mutation."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
					verse::test_prefab_component* ReComp = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Component[0] should still be valid after base mutation."), ReComp);
					ENTITY_TEST_EQUAL(TEXT("Instance[0] should still have initial TestInt (override preserved)."), ReComp->TestInt, InitialTestIntValue);
					ENTITY_TEST_NOT_NULL(TEXT("Component[1] should still be valid after base mutation."), Instance->GetComponentByType<verse::test_component_2>());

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

						verse::test_prefab_component* ClearedComp = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Component should still be valid after override clear."), ClearedComp);
						ENTITY_TEST_EQUAL(TEXT("Instance should now have new TestInt after clearing overrides."), ClearedComp->TestInt, NewTestIntValue);
					}
				}

				{
					// Check newly created instance from BasePrefab
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					verse::test_prefab_component* NewInstComp = Cast<verse::test_prefab_component>(NewInst->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("New instance should have a component."), NewInstComp);
					ENTITY_TEST_EQUAL(TEXT("New instance should have new TestInt value."), NewInstComp->TestInt, NewTestIntValue);
				}

				// Load back the saved instance (saved before CDO change): verify override preserved
				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded Instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have two components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
				verse::test_prefab_component* ReloadedComp = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded component[0] should be valid."), ReloadedComp);
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance[0] should have initial TestInt (override preserved)."), ReloadedComp->TestInt, InitialTestIntValue);
				verse::test_component_2* ReloadedComp1 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded component[1] should be valid."), ReloadedComp1);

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
					ENTITY_TEST_EQUAL(TEXT("Reloaded overridden state should be HasOverrides"), FOverridableManager::Get().GetOverriddenState(ReloadedInstance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded overridden state should be NoOverrides after clear+compile"), FOverridableManager::Get().GetOverriddenState(ReloadedInstance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);

					verse::test_prefab_component* ClearedReloadedComp = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Cleared reloaded component should be valid."), ClearedReloadedComp);
					ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have new TestInt after override clear."), ClearedReloadedComp->TestInt, NewTestIntValue);
				}

				// Load the second save (saved when override was active)
				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo2, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have two components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 2);
				verse::test_prefab_component* Reloaded2Comp = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 component[0] should be valid."), Reloaded2Comp);
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance[0] should have initial TestInt (override still preserved)."), Reloaded2Comp->TestInt, InitialTestIntValue);
				verse::test_component_2* Reloaded2Comp1 = ReloadedInstance2->GetComponentByType<verse::test_component_2>();
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 component[1] should be valid."), Reloaded2Comp1);

				{
					// Clear overrides on reloaded2
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					verse::test_prefab_component* ClearedReloaded2Comp = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Cleared reloaded2 component should be valid."), ClearedReloaded2Comp);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have new TestInt after override clear."), ClearedReloaded2Comp->TestInt, NewTestIntValue);
				}
			});

			It("Int_Empty_Base", [this]()
			{
				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* TestIntProperty = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the TestInt property"), TestIntProperty);

				// Override Instance Components[0]->TestInt
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);
				AddPropertyToEditChain(InstChain, TestIntProperty);
				FPropertyChangedEvent InstEvent(TestIntProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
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

				// Base: clear the Components array
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					for (TNonNullPtr<verse::component> Comp : CDO->GetComponents())
					{
						UE::SceneGraphAPI::RemoveComponent(CDO, Comp);
					}
				});

				{
					ENTITY_TEST_EQUAL(TEXT("Instance should have no components after base clear."), FEntityAutomationAccess::GetComponentsNum(Instance), 0);

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Expecting the override op to collapse to None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Expecting the overridden state to be NoOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						UE::SendClearOverridesEvent(Instance);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State still NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Still no components after clear+compile."), FEntityAutomationAccess::GetComponentsNum(Instance), 0);
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have no components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 0);
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have no components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 0);

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Override op should be None on reloaded."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Expecting overridden state to be NoOverrides on reloaded."), FOverridableManager::Get().GetOverriddenState(ReloadedInstance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("State still NoOverrides after clear+compile on reloaded."), FOverridableManager::Get().GetOverriddenState(ReloadedInstance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
					ENTITY_TEST_EQUAL(TEXT("Reloaded still no components after clear+compile."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 0);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have no components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 0);
			});

			It("Root_Empty_Base", [this]()
			{
				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));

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
					AddPropertyToEditChain(Chain, ComponentsProperty);
					ENTITY_TEST_EQUAL(TEXT("Components array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Components array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be AllOverridden."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::AllOverridden);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: clear Components array
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					for (TNonNullPtr<verse::component> Comp : CDO->GetComponents())
					{
						UE::SceneGraphAPI::RemoveComponent(CDO, Comp);
					}
				});

				{
					// Root override preserves Instance array: still 2 components
					ENTITY_TEST_EQUAL(TEXT("Instance should still have 2 components (root override)."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
					{
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get()));
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] should be valid."), Instance->GetComponentByType<verse::test_component_2>());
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
						AddPropertyToEditChain(Chain, ComponentsProperty);
						ENTITY_TEST_EQUAL(TEXT("Components array op still Replace after base clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
						ENTITY_TEST_FALSE(TEXT("Components array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still AllOverridden."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::AllOverridden);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("No components after clear+compile."), FEntityAutomationAccess::GetComponentsNum(Instance), 0);
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have no components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 0);
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
				{
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded component[0] should be valid."), Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get()));
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded component[1] should be valid."), ReloadedInstance->GetComponentByType<verse::test_component_2>());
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
					AddPropertyToEditChain(Chain, ComponentsProperty);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Components array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Reloaded Components array op not inherited."), bInherited);
				}

				{
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 2)
				{
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 component[0] should be valid."), Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get()));
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 component[1] should be valid."), ReloadedInstance2->GetComponentByType<verse::test_component_2>());
				}
			});


			It("Root_Change_Base_SubObj", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* TestIntProperty = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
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
					AddPropertyToEditChain(Chain, ComponentsProperty);
					ENTITY_TEST_EQUAL(TEXT("Components array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Components array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be AllOverridden."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::AllOverridden);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change Components[0]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					verse::test_prefab_component* Comp = Cast<verse::test_prefab_component>(CDO->GetComponents()[0].Get());
					if (Comp)
					{
						Comp->TestInt.Init(NewTestIntValue, Comp);
						FProperty* IntProp = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
						if (IntProp)
						{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, CompsProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
						}
					}
				});

				{
					// Root override preserves Instance values: still 2 comps with InitialTestIntValue
					ENTITY_TEST_EQUAL(TEXT("Instance should still have 2 components."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Comp0);
						ENTITY_TEST_EQUAL(TEXT("Component[0] TestInt should be InitialTestIntValue."), Comp0->TestInt, InitialTestIntValue);
						verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] should be valid."), Comp1);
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
						AddPropertyToEditChain(Chain, ComponentsProperty);
						ENTITY_TEST_EQUAL(TEXT("Components array op still Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
						ENTITY_TEST_FALSE(TEXT("Components array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still AllOverridden."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::AllOverridden);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
						{
							verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
							if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					if (NewInst && FEntityAutomationAccess::GetComponentsNum(NewInst) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(NewInst->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("New instance Component[0] should have NewTestIntValue."), Comp0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] should have InitialTestIntValue."), Comp0->TestInt, InitialTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] should be valid."), Comp1);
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
					AddPropertyToEditChain(Chain, ComponentsProperty);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Components array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Reloaded Components array op not inherited."), bInherited);
				}

				{
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 2)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Component[0] should have InitialTestIntValue."), Comp0->TestInt, InitialTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance2->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[1] should be valid."), Comp1);
				}
			});

			It("Full_Empty_Base", [this]()
			{
				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));

				// Override at the array level (Full/Replace override of Components)
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);
				UE::SendOverridePropertyEvent(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: clear Components array
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					for (TNonNullPtr<verse::component> Comp : CDO->GetComponents())
					{
						UE::SceneGraphAPI::RemoveComponent(CDO, Comp);
					}
				});

				{
					// Full/Replace array override preserves Instance array: still 2 components
					ENTITY_TEST_EQUAL(TEXT("Instance should still have 2 components (Full override)."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
					{
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get()));
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] should be valid."), Instance->GetComponentByType<verse::test_component_2>());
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
						ENTITY_TEST_EQUAL(TEXT("No components after clear+compile."), FEntityAutomationAccess::GetComponentsNum(Instance), 0);
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have no components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 0);
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
				{
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded component[0] should be valid."), Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get()));
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded component[1] should be valid."), ReloadedInstance->GetComponentByType<verse::test_component_2>());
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
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded no components after clear+compile."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 0);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 2)
				{
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 component[0] should be valid."), Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get()));
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 component[1] should be valid."), ReloadedInstance2->GetComponentByType<verse::test_component_2>());
				}
			});

			It("Full_Change_Base_SubObj", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* TestIntProperty = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the TestInt property"), TestIntProperty);

				// Override at the array level (Full/Replace override of Components)
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);
				UE::SendOverridePropertyEvent(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), InstChain, &bInherited), EOverriddenPropertyOperation::Replace);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change Components[0]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					verse::test_prefab_component* Comp = Cast<verse::test_prefab_component>(CDO->GetComponents()[0].Get());
					if (Comp)
					{
						Comp->TestInt.Init(NewTestIntValue, Comp);
						FProperty* IntProp = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
						if (IntProp)
						{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, CompsProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
						}
					}
				});

				{
					// Full override protects Instance from base change
					ENTITY_TEST_EQUAL(TEXT("Instance should still have 2 components."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Comp0);
						ENTITY_TEST_EQUAL(TEXT("Component[0] TestInt should be InitialTestIntValue."), Comp0->TestInt, InitialTestIntValue);
						verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] should be valid."), Comp1);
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
						if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
						{
							verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
							if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					if (NewInst && FEntityAutomationAccess::GetComponentsNum(NewInst) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(NewInst->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("New instance Component[0] should have NewTestIntValue."), Comp0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] should have InitialTestIntValue."), Comp0->TestInt, InitialTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] should be valid."), Comp1);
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
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 2)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Component[0] should have InitialTestIntValue."), Comp0->TestInt, InitialTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance2->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[1] should be valid."), Comp1);
				}
			});

			It("Add_SubObj_In_Derived", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* TestIntProperty = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the TestInt property"), TestIntProperty);

				// Add a new component to Instance
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);
				verse::test_component* NewComp = UE::SceneGraphAPI::CreateComponent<verse::test_component>(Instance);

				FPropertyChangedEvent InstEvent(ComponentsProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 2);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				InstEvent.ObjectIteratorIndex = 0;

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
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

				// Base: change Components[0]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					verse::test_prefab_component* Comp = Cast<verse::test_prefab_component>(CDO->GetComponents()[0].Get());
					if (Comp)
					{
						Comp->TestInt.Init(NewTestIntValue, Comp);
						FProperty* IntProp = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
						if (IntProp)
						{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, CompsProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
						}
					}
				});

				{
					// Add override protects the 3rd element; base change propagates to existing
					ENTITY_TEST_EQUAL(TEXT("Instance should have 3 components."), FEntityAutomationAccess::GetComponentsNum(Instance), 3);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 3)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Comp0);
						ENTITY_TEST_EQUAL(TEXT("Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
						verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] should be valid."), Comp1);
						verse::test_component* Comp2 = Instance->GetComponentByType<verse::test_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[2] should be valid."), Comp2);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified after base change."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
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
						ENTITY_TEST_EQUAL(TEXT("Count 2 after clear."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
						if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
						{
							verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
							if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 2);
					if (FEntityAutomationAccess::GetComponentsNum(NewInst) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(NewInst->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("New instance Component[0] should have NewTestIntValue."), Comp0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 3 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 3);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 3)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] should be valid."), Comp1);
					verse::test_component* Comp2 = ReloadedInstance->GetComponentByType<verse::test_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[2] should be valid."), Comp2);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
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
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 2 after clear."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 3 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 3);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 3)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance2->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[1] should be valid."), Comp1);
					verse::test_component* Comp2 = ReloadedInstance2->GetComponentByType<verse::test_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[2] should be valid."), Comp2);
				}

				{
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 count 2 after clear."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 2);
					if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Reloaded2 Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
					}
				}
			});

			It("Add_SubObj_And_Remove", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));

				// Add a new component to Instance then immediately remove it
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);

				const int32 NewCompIndex = FEntityAutomationAccess::GetComponentsNum(Instance);
				verse::test_component* NewComp = UE::SceneGraphAPI::CreateComponent<verse::test_component>(Instance);

				FPropertyChangedEvent InstEvent(ComponentsProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), NewCompIndex);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				InstEvent.ObjectIteratorIndex = 0;

				// Remove it - add+remove cancels out to no override
				{
					FEntityAutomationAccess::RemoveComponent(Instance, NewComp);
					InstEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be None after add+remove."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Item op should be None after add+remove."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
				ENTITY_TEST_EQUAL(TEXT("State should be NoOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change Components[0]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					verse::test_prefab_component* Comp = Cast<verse::test_prefab_component>(CDO->GetComponents()[0].Get());
					if (Comp)
					{
						Comp->TestInt.Init(NewTestIntValue, Comp);
						static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
						FProperty* IntProp = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
						if (IntProp)
						{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, CompsProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
						}
					}
				});

				{
					// No override - base change propagates
					ENTITY_TEST_EQUAL(TEXT("Instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Comp0);
						ENTITY_TEST_EQUAL(TEXT("Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
						verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] should be valid."), Comp1);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still None after base change."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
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
						ENTITY_TEST_EQUAL(TEXT("Count 2 after clear+compile."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
						if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
						{
							verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
							if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Component[0] should have NewTestIntValue."), Comp0->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 2);
					if (FEntityAutomationAccess::GetComponentsNum(NewInst) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(NewInst->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("New instance Component[0] should have NewTestIntValue."), Comp0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] should be valid."), Comp1);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded item op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_TRUE(TEXT("Reloaded item op inherited."), bInherited);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 2)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance2->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[1] should be valid."), Comp1);
				}
			});

			It("Add_SubObj_Untrack_And_Remove", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));

				// Add a new component WITHOUT tracking the add, then remove it WITH tracking
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);

				const int32 NewCompIndex = FEntityAutomationAccess::GetComponentsNum(Instance);
				verse::test_component* NewComp = UE::SceneGraphAPI::CreateComponent<verse::test_component>(Instance);

				FPropertyChangedEvent InstEvent(ComponentsProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), NewCompIndex);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				InstEvent.ObjectIteratorIndex = 0;

				// Remove it - add+remove cancels out to no override
				{
					FEntityAutomationAccess::RemoveComponent(Instance, NewComp);
					InstEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Item op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
				ENTITY_TEST_EQUAL(TEXT("State should be NoOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change Components[0]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					verse::test_prefab_component* Comp = Cast<verse::test_prefab_component>(CDO->GetComponents()[0].Get());
					if (Comp)
					{
						Comp->TestInt.Init(NewTestIntValue, Comp);
						static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
						FProperty* IntProp = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
						if (IntProp)
						{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, CompsProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
						}
					}
				});

				{
					ENTITY_TEST_EQUAL(TEXT("Instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Comp0);
						ENTITY_TEST_EQUAL(TEXT("Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
						verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] should be valid."), Comp1);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still None after base change."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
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
						ENTITY_TEST_EQUAL(TEXT("Count 2 after clear+compile."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
						if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
						{
							verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
							if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Component[0] should have NewTestIntValue."), Comp0->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 2);
					if (FEntityAutomationAccess::GetComponentsNum(NewInst) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(NewInst->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("New instance Component[0] should have NewTestIntValue."), Comp0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] should be valid."), Comp1);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded item op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_TRUE(TEXT("Reloaded item op inherited."), bInherited);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 2)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance2->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[1] should be valid."), Comp1);
				}
			});

			It("Add_SubObj_In_Base_And_Derived", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));

				// Add a new component to Instance
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);

				verse::test_component* NewComp = UE::SceneGraphAPI::CreateComponent<verse::test_component>(Instance);

				FPropertyChangedEvent InstEvent(ComponentsProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 2);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				InstEvent.ObjectIteratorIndex = 0;

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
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

				// Base: change [0]->TestInt and also add ComponentsArray2 at index 2
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					verse::test_prefab_component* Comp = Cast<verse::test_prefab_component>(CDO->GetComponents()[0].Get());
					if (Comp)
					{
						Comp->TestInt.Init(NewTestIntValue, Comp);
						static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
						FProperty* IntProp = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
						if (IntProp)
						{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, CompsProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
						}
					}
					UE::SceneGraphAPI::CreateComponent<verse::property_component>(CDO);
				});

				{
					// Item shifts to index 3; base new item at index 2
					ENTITY_TEST_EQUAL(TEXT("Instance should have 4 components."), FEntityAutomationAccess::GetComponentsNum(Instance), 4);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 4)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Comp0);
						ENTITY_TEST_EQUAL(TEXT("Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
						verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] should be valid."), Comp1);
						verse::property_component* Comp2 = Instance->GetComponentByType<verse::property_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[2] should be valid."), Comp2);
						verse::test_component* Comp3 = Instance->GetComponentByType<verse::test_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[3] should be valid."), Comp3);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						// Item shifted to index 3 after base added at index 2
						InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 3);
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
						ENTITY_TEST_EQUAL(TEXT("Count 3 after clear (base only)."), FEntityAutomationAccess::GetComponentsNum(Instance), 3);
						if (FEntityAutomationAccess::GetComponentsNum(Instance) == 3)
						{
							verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
							if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Component[0] TestInt should be NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 3 components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 3);
					if (FEntityAutomationAccess::GetComponentsNum(NewInst) == 3)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(NewInst->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Component[0] TestInt should be NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 4 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 4);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 4)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] should be valid."), Comp1);
					verse::property_component* Comp2 = ReloadedInstance->GetComponentByType<verse::property_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[2] should be valid."), Comp2);
					verse::test_component* Comp3 = ReloadedInstance->GetComponentByType<verse::test_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[3] should be valid."), Comp3);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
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
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 3 after clear."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 3);
					if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 3)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Reloaded2 Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 4 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 4);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 4)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
					verse::test_component_2* Comp1 = ReloadedInstance2->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[1] should be valid."), Comp1);
					verse::property_component* Comp2 = ReloadedInstance2->GetComponentByType<verse::property_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[2] should be valid."), Comp2);
					verse::test_component* Comp3 = ReloadedInstance2->GetComponentByType<verse::test_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[3] should be valid."), Comp3);
				}

				{
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 count 3 after clear."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 3);
					if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 3)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Reloaded2 Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
					}
				}
			});

			It("Remove_SubObj_In_Derived", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));
				static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
				FProperty* IntProp = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
				if (!IntProp) { return; }

				// Override [0]->TestInt before removing it
				{
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, ComponentsProperty);
					AddPropertyToEditChain(Chain, IntProp);
					FPropertyChangedEvent Event(IntProp);
					TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
					ArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
					Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
					Event.ObjectIteratorIndex = 0;
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
					checkf(Comp0, TEXT("Expecting component at index 0"));
					Comp0->TestInt.Init(NewTestIntValue, Comp0);
					UE::SendOverridePropertyEvent(Instance, Event, Chain);
				}

				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);

				// Remove component at index 0 - keep a local reference for GC safety
				verse::test_prefab_component* RemovedComp = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
				checkf(RemovedComp, TEXT("Expecting component at index 0 before removal"));
				UE::SceneGraphAPI::RemoveComponent(Instance, RemovedComp);

				FPropertyChangedEvent InstEvent(ComponentsProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				InstEvent.ObjectIteratorIndex = 0;

				{
					// Removed component's Int op should be Replace
					FEditPropertyChain IntChain;
					AddPropertyToEditChain(IntChain, IntProp);
					ENTITY_TEST_EQUAL(TEXT("Removed comp's TestInt op should be Replace."), FOverridableManager::Get().GetOverriddenPropertyOperation(RemovedComp, FPropertyChangedEvent(IntProp), IntChain), EOverriddenPropertyOperation::Replace);

					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change [0]->TestInt
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					FProperty* IntPropLocal = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntPropLocal) { return; }
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(CDO->GetComponents()[0].Get());
					checkf(Comp0, TEXT("Expecting component at index 0"));
					Comp0->TestInt.Init(NewTestIntValue, Comp0);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, CompsProp);
						AddPropertyToEditChain(Chain, IntPropLocal);
						FPropertyChangedEvent Event(IntPropLocal);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
				});

				{
					// After compile: array has 1 element (original [1] is now [0])
					ENTITY_TEST_EQUAL(TEXT("Instance should have 1 component after remove."), FEntityAutomationAccess::GetComponentsNum(Instance), 1);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 1)
					{
						verse::test_component_2* Comp0 = Cast<verse::test_component_2>(Instance->GetComponents()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Comp0);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count restored to 2 after clear."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
						if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
						{
							verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
							ENTITY_TEST_NOT_NULL(TEXT("Component[1] (ComponentsArray11) should be valid after clear."), Comp1);
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst21"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 2);
					if (FEntityAutomationAccess::GetComponentsNum(NewInst) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(NewInst->GetComponents()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("New instance Component[0] should be valid."), Comp0);
						ENTITY_TEST_EQUAL(TEXT("New instance Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
						verse::test_component_2* Comp1 = NewInst->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("New instance Component[1] should be valid."), Comp1);
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 1 component."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 1);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 1)
				{
					verse::test_component_2* Comp0 = Cast<verse::test_component_2>(ReloadedInstance->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[0] should be valid."), Comp0);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 2 after clear."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] TestInt should be NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
						verse::test_component_2* Comp1 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] (ComponentsArray11) should be valid."), Comp1);
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 1 component."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 1);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 1)
				{
					verse::test_component_2* Comp0 = Cast<verse::test_component_2>(ReloadedInstance2->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[0] (ComponentsArray11) should be valid."), Comp0);
				}
			});

			It("Remove_SubObj_In_Derived_Add_SubObj_In_Base", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));

				// remove component at index 0
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);

				verse::test_prefab_component* Comp0ToRemove = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
				checkf(Comp0ToRemove, TEXT("Expecting component at index 0 before removal"));
				UE::SceneGraphAPI::RemoveComponent(Instance, Comp0ToRemove);

				FPropertyChangedEvent InstEvent(ComponentsProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				InstEvent.ObjectIteratorIndex = 0;

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Array op should not be inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change [0]->TestInt, add ComponentsArray2
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
					FProperty* IntPropLocal = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntPropLocal) { return; }
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(CDO->GetComponents()[0].Get());
					checkf(Comp0, TEXT("Expecting component at index 0"));
					Comp0->TestInt.Init(NewTestIntValue, Comp0);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, CompsProp);
						AddPropertyToEditChain(Chain, IntPropLocal);
						FPropertyChangedEvent Event(IntPropLocal);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
					UE::SceneGraphAPI::CreateComponent<verse::property_component>(CDO);
				});

				{
					// After compile: has 2 elements (removed [0], kept [1], base added [2])
					ENTITY_TEST_EQUAL(TEXT("Instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
					{
						verse::test_component_2* Comp0 = Instance->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Comp0);
						verse::property_component* Comp1 = Instance->GetComponentByType<verse::property_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] should be valid."), Comp1);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op (empty chain) still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count 3 after clear (base has 3)."), FEntityAutomationAccess::GetComponentsNum(Instance), 3);
						if (FEntityAutomationAccess::GetComponentsNum(Instance) == 3)
						{
							verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
							if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
							verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
							ENTITY_TEST_NOT_NULL(TEXT("Component[1] (test_component_2) should be valid."), Comp1);
							verse::property_component* Comp2 = Instance->GetComponentByType<verse::property_component>();
							ENTITY_TEST_NOT_NULL(TEXT("Component[2] (property_component) should be valid."), Comp2);
						}
					}
				}

				{
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst22"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 3 components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 3);
					if (FEntityAutomationAccess::GetComponentsNum(NewInst) == 3)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(NewInst->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("New instance Component[0] should have NewTestIntValue."), Comp0->TestInt, NewTestIntValue); }
						verse::test_component_2* Comp1 = NewInst->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] (test_component_2) should be valid."), Comp1);
						verse::property_component* Comp2 = NewInst->GetComponentByType<verse::property_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[2] (property_component) should be valid."), Comp2);
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
				{
					verse::test_component_2* Comp0 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[0] should be valid."), Comp0);
					verse::property_component* Comp1 = ReloadedInstance->GetComponentByType<verse::property_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] should be valid."), Comp1);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				{
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 3 after clear."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 3);
					if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 3)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
						verse::test_component_2* Comp1 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] (test_component_2) should be valid."), Comp1);
						verse::property_component* Comp2 = ReloadedInstance->GetComponentByType<verse::property_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[2] (property_component) should be valid."), Comp2);
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 2)
				{
					verse::test_component_2* Comp0 = ReloadedInstance2->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[0] should be valid."), Comp0);
					verse::property_component* Comp1 = ReloadedInstance2->GetComponentByType<verse::property_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[1] should be valid."), Comp1);
				}
			});

			It("Second_Full_Empty_Base", [this]()
			{
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));

				// Change instance: override component at index 1
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);
				FPropertyChangedEvent InstEvent(ComponentsProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 1);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ValueSet;
				InstEvent.ObjectIteratorIndex = 0;
				UE::SendOverridePropertyEvent(Instance, InstEvent, InstChain);

				UE::SendOverrideAllObjectPropertiesEvent(Instance->GetComponentByType<verse::test_component_2>());
				verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
				checkf(Comp1, TEXT("Expecting component at index 1"));

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					ENTITY_TEST_EQUAL(TEXT("Component[1] op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance->GetComponentByType<verse::test_component_2>(), FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Component[1] op not inherited."), bInherited);
				}

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array item op should be Add."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, InstEvent, InstChain, &bInherited), EOverriddenPropertyOperation::Add);
					ENTITY_TEST_FALSE(TEXT("Array item op not inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: empty the components array
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					for (TNonNullPtr<verse::component> Comp : CDO->GetComponents())
					{
						UE::SceneGraphAPI::RemoveComponent(CDO, Comp);
					}
				});

				{
					// After compile: overridden component survived base clear, now at index 0
					ENTITY_TEST_EQUAL(TEXT("Instance should have 1 component."), FEntityAutomationAccess::GetComponentsNum(Instance), 1);
					verse::test_component_2* Comp0 = Instance->GetComponentByType<verse::test_component_2>();
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 1)
					{
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Comp0);
					}

					if (Comp0)
					{
						bool bInherited = false;
						FEditPropertyChain Chain;
						ENTITY_TEST_EQUAL(TEXT("Component[0] op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Comp0, FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Component[0] op not inherited."), bInherited);
					}

					{
						// Component shifted from index 1 to 0; update map accordingly
						bool bInherited = false;
						InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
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
						ENTITY_TEST_EQUAL(TEXT("Count 0 after clear (base is empty)."), FEntityAutomationAccess::GetComponentsNum(Instance), 0);
					}
				}

				{
					// Check newly created object
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst23"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 0 components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 0);
				}

				// Add expected warning for Cut&Paste only (T3D format cannot resolve Verse VNI class paths)
				if (SaveFunc == &FEntitySerializationTestHelpers::SaveObjectToT3DString)
				{
					// Add expected warning
					AddExpectedError(TEXT("ObjectProperty.*Components: unresolved reference.*SimplePrefab_.*ComponentsArray11.*"), EAutomationExpectedErrorFlags::MatchType::Exact);
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 1 component."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 1);
				verse::test_component_2* RComp0 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 1)
				{
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[0] should be valid."), RComp0);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Cast<verse::test_component_2>(ReloadedInstance->GetComponents()[0].Get()), FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded Component[0] op not inherited."), bInherited);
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
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 0 after clear."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 0);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 1 component."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 1);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 1)
				{
					verse::test_component_2* Comp0 = Cast<verse::test_component_2>(ReloadedInstance2->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[0] (test_component_2) should be valid."), Comp0);
				}

				{
					// Clear overrides (item-level)
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 count 0 after clear."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 0);
				}
			});

			It("Second_Empty_Base", [this]()
			{
				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));

				// Change instance: override all properties on component at index 1
				UE::SendOverrideAllObjectPropertiesEvent(Instance->GetComponentByType<verse::test_component_2>());

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					ENTITY_TEST_EQUAL(TEXT("Component[1] op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance->GetComponentByType<verse::test_component_2>(), FPropertyChangedEvent(nullptr), Chain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Component[1] op not inherited."), bInherited);
				}

				{
					// Array-level op is None (no item was explicitly added via SendOverridePropertyEvent)
					bool bInherited = false;
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, ComponentsProperty);
					ENTITY_TEST_EQUAL(TEXT("Array op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), Chain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
				}

				FString SavedInfo = SaveFunc(*Instance);

				// Base: empty the components array
				MutatePrefab(BasePrefab, [](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					for (TNonNullPtr<verse::component> Comp : CDO->GetComponents())
					{
						UE::SceneGraphAPI::RemoveComponent(CDO, Comp);
					}
				});

				{
					// After compile: object-level override lost when base cleared; array is empty
					ENTITY_TEST_EQUAL(TEXT("Instance should have 0 components."), FEntityAutomationAccess::GetComponentsNum(Instance), 0);

					{
						bool bInherited = false;
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, ComponentsProperty);
						ENTITY_TEST_EQUAL(TEXT("Array op should be None after base clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), Chain, &bInherited), EOverriddenPropertyOperation::None);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}
				}

				{
					// Check newly created object
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst24"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 0 components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 0);
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 0 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 0);

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, ComponentsProperty);
					ENTITY_TEST_EQUAL(TEXT("Instance array op should be None."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), Chain, &bInherited), EOverriddenPropertyOperation::None);
					ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 0 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 0);
			});

			It("Remove_SubObj_And_Readd", [this]()
			{
				constexpr int64 InitialTestIntValue = 0;
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));

				//  remove component at index 1, then re-add it
				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);
				verse::test_component_2* Comp1ToRemove = Instance->GetComponentByType<verse::test_component_2>();
				checkf(Comp1ToRemove, TEXT("Expecting component at index 1 before removal"));
				FEntityAutomationAccess::RemoveComponent(Instance, Comp1ToRemove);
				FPropertyChangedEvent InstEvent(ComponentsProperty);
				TMap<FPropertyChangeEventContainerKey, int32> InstArrayIndex;
				InstArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 1);
				InstEvent.SetArrayIndexPerObject(MakeArrayView(&InstArrayIndex, 1));
				InstEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				InstEvent.ObjectIteratorIndex = 0;

				verse::test_component* ReaddedComp = UE::SceneGraphAPI::CreateComponent<verse::test_component>(Instance);
				InstEvent.ChangeType = EPropertyChangeType::ArrayAdd;

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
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

				// Base: set component[1]->TestInt to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
					FProperty* IntPropLocal = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
					if (!IntPropLocal) { return; }
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(CDO->GetComponents()[0].Get());
					checkf(Comp0, TEXT("Expecting component at index 0"));
					Comp0->TestInt.Init(NewTestIntValue, Comp0);
					{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, CompsProp);
						AddPropertyToEditChain(Chain, IntPropLocal);
						FPropertyChangedEvent Event(IntPropLocal);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
					}
				});

				{
					// After compile: count=2; re-added [1] picks up base's new value
					ENTITY_TEST_EQUAL(TEXT("Instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] should be valid."), Comp0);
						ENTITY_TEST_EQUAL(TEXT("Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
						verse::test_component* Comp1 = Instance->GetComponentByType<verse::test_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] should be valid."), Comp1);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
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
						ENTITY_TEST_EQUAL(TEXT("Count 2 after clear (base has 2)."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
						if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
						{
							verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
							if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
							verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
							ENTITY_TEST_NOT_NULL(TEXT("Component[1] (ComponentsArray11) should be valid."), Comp1);
						}
					}
				}

				{
					// Check newly created object
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst25"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 2);
					if (FEntityAutomationAccess::GetComponentsNum(NewInst) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(NewInst->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("New instance Component[0] should have NewTestIntValue."), Comp0->TestInt, NewTestIntValue); }
						verse::test_component_2* Comp1 = NewInst->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] (ComponentsArray11) should be valid."), Comp1);
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[0] should be valid."), Comp0);
					ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] TestInt should be NewTestIntValue."), Comp0->TestInt, NewTestIntValue);
					verse::test_component* Comp1 = ReloadedInstance->GetComponentByType<verse::test_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] should be valid."), Comp1);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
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
					ENTITY_TEST_EQUAL(TEXT("Reloaded state should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(ReloadedInstance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
					FEditPropertyChain Chain;
					AddPropertyToEditChain(Chain, ComponentsProperty);
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), Chain);
					ENTITY_TEST_EQUAL(TEXT("Reloaded root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded state NoOverrides after clear."), FOverridableManager::Get().GetOverriddenState(ReloadedInstance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
					ENTITY_TEST_EQUAL(TEXT("Reloaded count 2 after clear."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Reloaded Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
						verse::test_component_2* Comp1 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] (ComponentsArray11) should be valid."), Comp1);
					}
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 2)
				{
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[0] should be valid."), Comp0);
					verse::test_component* Comp1 = ReloadedInstance2->GetComponentByType<verse::test_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[1] should be valid."), Comp1);
				}

				{
					// Clear overrides (item-level: clear the Add at index 1; leaves Remove in effect)
					UE::SendClearOverriddenPropertyEvent(ReloadedInstance2, InstEvent, InstChain);
					MutatePrefab(BasePrefab, [](verse::entity*) {});
					ENTITY_TEST_EQUAL(TEXT("Reloaded2 count 1 after item clear."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 1);
					if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 1)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(ReloadedInstance2->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Reloaded2 Component[0] should have NewTestIntValue."), Comp0->TestInt, NewTestIntValue); }
					}
				}
			});

			It("Add_And_Remove_SubObj_In_Derived", [this]()
			{
				constexpr int64 NewTestIntValue = 99;

				FProperty* ComponentsProperty = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
				checkf(ComponentsProperty, TEXT("Expecting the Components property"));

				FEditPropertyChain InstChain;
				AddPropertyToEditChain(InstChain, ComponentsProperty);

				// Add new component at end
				const int32 NewCompIndex = FEntityAutomationAccess::GetComponentsNum(Instance);
				verse::test_component* NewComp = UE::SceneGraphAPI::CreateComponent<verse::test_component>(Instance);

				FPropertyChangedEvent AddEvent(ComponentsProperty);
				TMap<FPropertyChangeEventContainerKey, int32> AddArrayIndex;
				AddArrayIndex.Add(verse::entity::GetComponentsPropertyName(), NewCompIndex);
				AddEvent.SetArrayIndexPerObject(MakeArrayView(&AddArrayIndex, 1));
				AddEvent.ChangeType = EPropertyChangeType::ArrayAdd;
				AddEvent.ObjectIteratorIndex = 0;

				// Remove inherited component at index 0
				verse::test_prefab_component* RemovedComp = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
				checkf(RemovedComp, TEXT("Expecting component at index 0 before removal"));
				UE::SceneGraphAPI::RemoveComponent(Instance, RemovedComp);
				FPropertyChangedEvent RemoveEvent(ComponentsProperty);
				TMap<FPropertyChangeEventContainerKey, int32> RemoveArrayIndex;
				RemoveArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
				RemoveEvent.SetArrayIndexPerObject(MakeArrayView(&RemoveArrayIndex, 1));
				RemoveEvent.ChangeType = EPropertyChangeType::ArrayRemove;
				RemoveEvent.ObjectIteratorIndex = 0;

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
				}

				ENTITY_TEST_EQUAL(TEXT("Root op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
				ENTITY_TEST_EQUAL(TEXT("State should be HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);

				FString SavedInfo = SaveFunc(*Instance);

				// Base: change ComponentsArray1->TestInt (the removed component) to NewTestIntValue
				MutatePrefab(BasePrefab, [NewTestIntValue](verse::entity* CDO)
				{
					FProperty* CompsProp = verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
					checkf(CompsProp, TEXT("Expecting the Components property"));
					verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(CDO->GetComponents()[0].Get());
					if (Comp0)
					{
						Comp0->TestInt.Init(NewTestIntValue, Comp0);
						static const FName TestIntFName = Verse::Names::VersePropToUEFName(TEXT("TestInt"));
						FProperty* IntProp = verse::test_prefab_component::StaticClass()->FindPropertyByName(TestIntFName);
						if (IntProp)
						{
						FEditPropertyChain Chain;
						AddPropertyToEditChain(Chain, CompsProp);
						AddPropertyToEditChain(Chain, IntProp);
						FPropertyChangedEvent Event(IntProp);
						TMap<FPropertyChangeEventContainerKey, int32> ArrayIndex;
						ArrayIndex.Add(verse::entity::GetComponentsPropertyName(), 0);
						Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndex, 1));
						Event.ObjectIteratorIndex = 0;
						UE::SendOverridePropertyEvent(CDO, Event, Chain);
						}
					}
				});

				{
					// After compile: remove override preserved;  has ComponentsArray11 + DerivedComponent
					ENTITY_TEST_EQUAL(TEXT("Instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
					if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
					{
						verse::test_component_2* Comp0 = Instance->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[0] (ComponentsArray11) should be valid."), Comp0);
						verse::test_component* Comp1 = Instance->GetComponentByType<verse::test_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Component[1] (added component) should be valid."), Comp1);
					}

					{
						bool bInherited = false;
						ENTITY_TEST_EQUAL(TEXT("Array op still Modified after compile."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_FALSE(TEXT("Array op not inherited."), bInherited);
					}

					{
						ENTITY_TEST_EQUAL(TEXT("Root op still Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::Modified);
						ENTITY_TEST_EQUAL(TEXT("State still HasOverrides."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::HasOverrides);
						UE::SendClearOverridesEvent(Instance);
						ENTITY_TEST_EQUAL(TEXT("Root op None after clear."), FOverridableManager::Get().GetOverriddenPropertyOperation(Instance, FPropertyChangedEvent(nullptr), FEditPropertyChain()), EOverriddenPropertyOperation::None);
						MutatePrefab(BasePrefab, [](verse::entity*) {});
						ENTITY_TEST_EQUAL(TEXT("State NoOverrides after clear+compile."), FOverridableManager::Get().GetOverriddenState(Instance, {}, {}, nullptr, true), EOverriddenState::NoOverrides);
						ENTITY_TEST_EQUAL(TEXT("Count restored to 2 after clear."), FEntityAutomationAccess::GetComponentsNum(Instance), 2);
						if (FEntityAutomationAccess::GetComponentsNum(Instance) == 2)
						{
							verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(Instance->GetComponents()[0].Get());
							if (Comp0) { ENTITY_TEST_EQUAL(TEXT("Component[0] should have NewTestIntValue after clear."), Comp0->TestInt, NewTestIntValue); }
							verse::test_component_2* Comp1 = Instance->GetComponentByType<verse::test_component_2>();
							ENTITY_TEST_NOT_NULL(TEXT("Component[1] (ComponentsArray11) should be valid after clear."), Comp1);
						}
					}
				}

				{
					// New instance from BasePrefab: no instance overrides; inherits base
					verse::entity* NewInst = CreateEntity(BasePrefab, TEXT("NewInst26"));
					ENTITY_TEST_NOT_NULL(TEXT("New instance should be valid."), NewInst);
					ENTITY_TEST_EQUAL(TEXT("New instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(NewInst), 2);
					if (FEntityAutomationAccess::GetComponentsNum(NewInst) == 2)
					{
						verse::test_prefab_component* Comp0 = Cast<verse::test_prefab_component>(NewInst->GetComponents()[0].Get());
						if (Comp0) { ENTITY_TEST_EQUAL(TEXT("New instance Component[0] should have NewTestIntValue."), Comp0->TestInt, NewTestIntValue); }
						verse::test_component_2* Comp1 = NewInst->GetComponentByType<verse::test_component_2>();
						ENTITY_TEST_NOT_NULL(TEXT("New instance Component[1] (ComponentsArray11) should be valid."), Comp1);
					}
				}

				ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded instance should be valid."), ReloadedInstance.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance) == 2)
				{
					verse::test_component_2* Comp0 = ReloadedInstance->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[0] (ComponentsArray11) should be valid."), Comp0);
					verse::test_component* Comp1 = ReloadedInstance->GetComponentByType<verse::test_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded Component[1] (added component) should be valid."), Comp1);
				}

				SavedInfo = SaveFunc(*ReloadedInstance);

				{
					bool bInherited = false;
					ENTITY_TEST_EQUAL(TEXT("Reloaded array op should be Modified."), FOverridableManager::Get().GetOverriddenPropertyOperation(ReloadedInstance, FPropertyChangedEvent(ComponentsProperty), InstChain, &bInherited), EOverriddenPropertyOperation::Modified);
					ENTITY_TEST_FALSE(TEXT("Reloaded array op not inherited."), bInherited);
				}

				ReloadedInstance2 = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded2")));
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 instance should be valid."), ReloadedInstance2.Get());
				ENTITY_TEST_EQUAL(TEXT("Reloaded2 instance should have 2 components."), FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2), 2);
				if (FEntityAutomationAccess::GetComponentsNum(ReloadedInstance2) == 2)
				{
					verse::test_component_2* Comp0 = ReloadedInstance2->GetComponentByType<verse::test_component_2>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[0] (ComponentsArray11) should be valid."), Comp0);
					verse::test_component* Comp1 = ReloadedInstance2->GetComponentByType<verse::test_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Reloaded2 Component[1] (added component) should be valid."), Comp1);
				}
			});
		});
	});
}

} // namespace FPrefabTests

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR

#undef LOCTEXT_NAMESPACE
