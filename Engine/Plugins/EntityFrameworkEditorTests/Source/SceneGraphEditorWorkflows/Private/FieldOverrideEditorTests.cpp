// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "FieldOverrideTestTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "SceneGraphUtil.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"

/**
 * Tests for @field("Components") components of nested entities (@field("OwnedEntities")).
 *
 * When a parent entity's initializer overrides a nested entity's @field component, the nested entity's Components must hold the
 * overriding component (the one its field references), not a copy of the nested entity class's default component. The nested entity
 * whose @field component is left at its class default must keep that component. The same applies to entities nested two levels down.
 *
 * A subclass, or a parent's initializer, that unsets every optional @field source must leave the destination arrays without the
 * super class default object's entries. Otherwise every instance shares that object's component, and the second one to initialize
 * asserts in component::NotifyInitialized().
 */
namespace FFieldOverrideEditorTests
{
	static constexpr double DefaultValue = 1.0;
	static constexpr double OverriddenValue = 2.0;
	static constexpr double MiddleOverriddenValue = 3.0;
	static constexpr double RootOverriddenGrandChildValue = 4.0;

	static FProperty* FindVerseProperty(const UStruct* Struct, const TCHAR* VerseName)
	{
		return Struct ? Struct->FindPropertyByName(Verse::Names::VersePropToUEFName(VerseName)) : nullptr;
	}

	static UObject* GetObjectValue(const UObject* Container, const TCHAR* VerseName)
	{
		const FObjectPropertyBase* Property = Container ? CastField<FObjectPropertyBase>(FindVerseProperty(Container->GetClass(), VerseName)) : nullptr;
		return Property ? Property->GetObjectPropertyValue_InContainer(Container) : nullptr;
	}

	static TOptional<double> GetValue(const UObject* Component)
	{
		const FDoubleProperty* Property = Component ? CastField<FDoubleProperty>(FindVerseProperty(Component->GetClass(), TEXT("Value"))) : nullptr;
		return Property ? TOptional<double>(Property->GetPropertyValue_InContainer(Component)) : TOptional<double>();
	}

	// Checks that the nested entity's Components holds exactly the component its @field references, with the expected value.
	static void TestChild(FAutomationTestBase& Test, const FString& Where, const UObject* Parent, const TCHAR* ChildName, double ExpectedValue)
	{
		const verse::entity* Child = Cast<verse::entity>(GetObjectValue(Parent, ChildName));
		if (!Test.TestNotNull(FString::Printf(TEXT("%s: %s"), *Where, ChildName), Child))
		{
			return;
		}

		const UObject* FieldComponent = GetObjectValue(Child, TEXT("ChildComponent"));
		if (!Test.TestNotNull(FString::Printf(TEXT("%s: %s.ChildComponent"), *Where, ChildName), FieldComponent))
		{
			return;
		}
		Test.TestEqual(FString::Printf(TEXT("%s: %s.ChildComponent value"), *Where, ChildName), GetValue(FieldComponent).Get(-1.0), ExpectedValue);

		const TArray<TNonNullPtr<verse::component>> Components = Child->GetComponents();
		if (Test.TestEqual(FString::Printf(TEXT("%s: %s component count"), *Where, ChildName), Components.Num(), 1))
		{
			Test.TestEqual(FString::Printf(TEXT("%s: %s.Components[0] is its @field component"), *Where, ChildName),
				static_cast<const UObject*>(Components[0].Get()), FieldComponent);
		}
	}

	// Checks that the middle entity's OwnedEntities holds exactly the entity its @field references, and that entity's Components.
	static void TestMiddle(FAutomationTestBase& Test, const FString& Where, const UObject* Root, const TCHAR* MiddleName, double ExpectedGrandChildValue)
	{
		const verse::entity* Middle = Cast<verse::entity>(GetObjectValue(Root, MiddleName));
		if (!Test.TestNotNull(FString::Printf(TEXT("%s: %s"), *Where, MiddleName), Middle))
		{
			return;
		}

		const UObject* GrandChild = GetObjectValue(Middle, TEXT("GrandChild"));
		const TArray<TNonNullPtr<verse::entity>> Entities = Middle->GetEntities();
		if (Test.TestEqual(FString::Printf(TEXT("%s: %s entity count"), *Where, MiddleName), Entities.Num(), 1))
		{
			Test.TestEqual(FString::Printf(TEXT("%s: %s.Entities[0] is its @field entity"), *Where, MiddleName),
				static_cast<const UObject*>(Entities[0].Get()), GrandChild);
		}

		TestChild(Test, FString::Printf(TEXT("%s: %s"), *Where, MiddleName), Middle, TEXT("GrandChild"), ExpectedGrandChildValue);
	}

	// Checks that an entity whose @field sources are all unset has nothing in its destination arrays. Counts the arrays directly,
	// since GetEntities() and GetComponents() can skip invalid entries.
	static bool TestNoFieldEntries(FAutomationTestBase& Test, const FString& Where, const verse::entity* Entity)
	{
		if (!Test.TestNotNull(Where, Entity))
		{
			return false;
		}
		const bool bNoEntities = Test.TestEqual(FString::Printf(TEXT("%s: entity count"), *Where), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
		const bool bNoComponents = Test.TestEqual(FString::Printf(TEXT("%s: component count"), *Where), FEntityAutomationAccess::GetNumEntityComponents(Entity), 0);
		return bNoEntities && bNoComponents;
	}

	// Non-native Verse classes have no C++ type to take StaticClass() from.
	static UClass* FindCreatorUnsetClass()
	{
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (It->GetName().EndsWith(TEXT("field_override_test_creator_unset_entity")) && !It->HasAnyClassFlags(CLASS_NewerVersionExists))
			{
				return *It;
			}
		}
		return nullptr;
	}

	static void TestRoot(FAutomationTestBase& Test, const FString& Where, const UObject* Root)
	{
		if (!Test.TestNotNull(Where, Root))
		{
			return;
		}
		TestChild(Test, Where, Root, TEXT("OverriddenChild"), OverriddenValue);
		TestChild(Test, Where, Root, TEXT("DefaultChild"), DefaultValue);
		TestMiddle(Test, Where, Root, TEXT("OverriddenMiddle"), RootOverriddenGrandChildValue);
		TestMiddle(Test, Where, Root, TEXT("DefaultMiddle"), MiddleOverriddenValue);
		TestNoFieldEntries(Test, FString::Printf(TEXT("%s: UnsetChild"), *Where), Cast<verse::entity>(GetObjectValue(Root, TEXT("UnsetChild"))));
	}

	// Checks that the nested entity's @field component is the one that simulates, attached to the nested entity.
	static void TestSimulatingChild(FAutomationTestBase& Test, const FString& Where, const UObject* Parent, const TCHAR* ChildName)
	{
		const verse::entity* Child = Cast<verse::entity>(GetObjectValue(Parent, ChildName));
		const verse::component* FieldComponent = Cast<verse::component>(GetObjectValue(Child, TEXT("ChildComponent")));
		if (!Test.TestNotNull(FString::Printf(TEXT("%s: %s.ChildComponent"), *Where, ChildName), FieldComponent))
		{
			return;
		}
		Test.TestEqual(FString::Printf(TEXT("%s: %s.ChildComponent is simulating"), *Where, ChildName),
			static_cast<int32>(FComponentAutomationAccess::GetNotificationState(FieldComponent)), static_cast<int32>(EEntityNotificationState::BeganSimulation));
		Test.TestEqual(FString::Printf(TEXT("%s: %s.ChildComponent entity"), *Where, ChildName),
			static_cast<const UObject*>(FieldComponent->GetEntity()), static_cast<const UObject*>(Child));
	}

	BEGIN_DEFINE_SPEC(FFieldOverrideEditorTestsSpec, "SceneGraph.EditorWorkflows.FieldOverride", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		TArray<UObject*> Assets;
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;

		UEntityPrefab* CreatePrefab(TSubclassOf<verse::entity> EntityClass = verse::field_override_test_entity::StaticClass())
		{
			const FString Name = TEXT("FieldOverrideTestPrefab_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			UEntityPrefab* Prefab = UE::SceneGraphUtil::CreatePrefabOfType(EntityClass, Name, FString(TEXT("/Game")) / Name);
			if (Prefab)
			{
				Assets.Add(Prefab);
			}
			return Prefab;
		}
	END_DEFINE_SPEC(FFieldOverrideEditorTestsSpec)

	void FFieldOverrideEditorTestsSpec::Define()
	{
		BeforeEach([this]()
		{
			// The overriding components keep the root CDO as their Entity backpointer, which the entity framework repairs (with an
			// editor-only warning) when they are initialized. Ignored rather than required, so the tests keep passing once that is fixed.
			AddExpectedMessagePlain(TEXT("Entity owner should already point to the correct parent"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		});

		AfterEach([this]()
		{
			TestContext.Reset();
			ObjectTools::ForceDeleteObjects(Assets, false);
			Assets.Empty();
		});

		It("Puts the overriding @field component in the nested entity's Components on the Verse class default object", [this]()
		{
			TestRoot(*this, TEXT("Verse CDO"), verse::field_override_test_entity::StaticClass()->GetDefaultObject());
		});

		It("Puts the overriding @field component in the nested entity's Components on a prefab", [this]()
		{
			UEntityPrefab* Prefab = CreatePrefab();
			if (TestNotNull(TEXT("Prefab"), Prefab))
			{
				TestRoot(*this, TEXT("Prefab CDO"), Prefab->GeneratedClass->GetDefaultObject());
			}
		});

		It("Puts the overriding @field component in the nested entity's Components on placed instances", [this]()
		{
			UEntityPrefab* Prefab = CreatePrefab();
			if (!TestNotNull(TEXT("Prefab"), Prefab))
			{
				return;
			}

			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			const verse::entity* PlacedClass = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(TestContext->TestWorld, verse::field_override_test_entity::StaticClass()));
			TestRoot(*this, TEXT("Placed class instance"), PlacedClass);

			const verse::entity* PlacedPrefab = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(TestContext->TestWorld, TSubclassOf<verse::entity>(Prefab->GeneratedClass.Get())));
			TestRoot(*this, TEXT("Placed prefab instance"), PlacedPrefab);
		});

		It("Simulates the overriding @field component on the nested entity at runtime", [this]()
		{
			UEntityPrefab* Prefab = CreatePrefab();
			if (!TestNotNull(TEXT("Prefab"), Prefab))
			{
				return;
			}

			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Game);
			UWorld* World = TestContext->TestWorld;

			auto TestRuntimeInstance = [this, World](const FString& Where, TSubclassOf<verse::entity> Class)
			{
				verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World, Class));
				TestRoot(*this, Where, Entity);

				if (FEntityAutomationAccess::GetNotificationState(Entity) < EEntityNotificationState::Initialized)
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
				}
				if (FEntityAutomationAccess::GetNotificationState(Entity) < EEntityNotificationState::AddedToScene)
				{
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				}
				if (FEntityAutomationAccess::GetNotificationState(Entity) < EEntityNotificationState::BeganSimulation)
				{
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
				}

				TestSimulatingChild(*this, Where, Entity, TEXT("OverriddenChild"));
				TestSimulatingChild(*this, Where, Entity, TEXT("DefaultChild"));
				for (const TCHAR* MiddleName : { TEXT("OverriddenMiddle"), TEXT("DefaultMiddle") })
				{
					TestSimulatingChild(*this, FString::Printf(TEXT("%s: %s"), *Where, MiddleName), GetObjectValue(Entity, MiddleName), TEXT("GrandChild"));
				}

				// Ends simulation and detaches the entity, so the world teardown does not visit it again.
				TestTrue(FString::Printf(TEXT("%s: removed from parent"), *Where), Entity->RemoveFromParentNative());
			};

			TestRuntimeInstance(TEXT("Runtime class instance"), verse::field_override_test_entity::StaticClass());
			TestRuntimeInstance(TEXT("Runtime prefab instance"), TSubclassOf<verse::entity>(Prefab->GeneratedClass.Get()));
		});

		It("Leaves no inherited @field entries in a subclass that unsets the sources", [this]()
		{
			UClass* CreatorUnsetClass = FindCreatorUnsetClass();
			if (!TestNotNull(TEXT("field_override_test_creator_unset_entity"), CreatorUnsetClass))
			{
				return;
			}

			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			for (UClass* UnsetClass : { verse::field_override_test_unset_entity::StaticClass(), CreatorUnsetClass })
			{
				// Stop at the class default object: if it still holds the super class default object's component, placing instances asserts.
				if (!TestNoFieldEntries(*this, FString::Printf(TEXT("%s CDO"), *UnsetClass->GetName()), UnsetClass->GetDefaultObject<verse::entity>()))
				{
					continue;
				}

				UEntityPrefab* Prefab = CreatePrefab(UnsetClass);
				if (TestNotNull(TEXT("Prefab"), Prefab))
				{
					TestNoFieldEntries(*this, FString::Printf(TEXT("%s prefab CDO"), *UnsetClass->GetName()), Prefab->GeneratedClass->GetDefaultObject<verse::entity>());
				}
				TestNoFieldEntries(*this, FString::Printf(TEXT("%s placed instance"), *UnsetClass->GetName()),
					UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(TestContext->TestWorld, UnsetClass)));
			}
		});

		// The live crash: entities that all point at the super class default object's component begin simulating together, and the
		// second one to initialize finds that component already simulating.
		It("Simulates instances of subclasses that unset the same source without sharing a component", [this]()
		{
			UClass* CreatorUnsetClass = FindCreatorUnsetClass();
			if (!TestNotNull(TEXT("field_override_test_creator_unset_entity"), CreatorUnsetClass))
			{
				return;
			}

			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Game);
			UWorld* World = TestContext->TestWorld;
			TArray<verse::entity*> Instances;
			ON_SCOPE_EXIT
			{
				for (verse::entity* Instance : Instances)
				{
					FEntityAutomationAccess::Shutdown(Instance, World);
				}
			};
			for (UClass* UnsetClass : { verse::field_override_test_unset_entity::StaticClass(), verse::field_override_test_unset_entity::StaticClass(), CreatorUnsetClass, CreatorUnsetClass })
			{
				Instances.Add(NewObject<verse::entity>(World, UnsetClass));
			}

			// Stop before initializing anything that still holds the shared component; initializing it would assert.
			for (const verse::entity* Instance : Instances)
			{
				if (!TestNoFieldEntries(*this, Instance->GetName(), Instance))
				{
					return;
				}
			}

			for (verse::entity* Instance : Instances)
			{
				FEntityAutomationAccess::NotifyInitialize(Instance, World);
				FEntityAutomationAccess::NotifyAddedToScene(Instance, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Instance);
				TestEqual(FString::Printf(TEXT("%s is simulating"), *Instance->GetName()),
					static_cast<int32>(FEntityAutomationAccess::GetNotificationState(Instance)), static_cast<int32>(EEntityNotificationState::BeganSimulation));
			}

			const verse::field_override_test_optional_entity* SuperDefault = GetDefault<verse::field_override_test_optional_entity>();
			if (TestTrue(TEXT("Super class default object's component is set"), SuperDefault->OptionalComponent.Get().IsSet()))
			{
				TestEqual(TEXT("Super class default object's component is left alone"),
					static_cast<int32>(FComponentAutomationAccess::GetNotificationState(SuperDefault->OptionalComponent.Get().GetValue())), static_cast<int32>(EEntityNotificationState::Created));
			}
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
