// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Engine/Engine.h"
#include "MassEntityTestTypes.h"
#include "Mass/TypeManager.h"
#include "Mass/ExecutionContext.h"
#include "MassSubsystemAccess.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test
{
	/** Helper to create, initialize, and post-initialize a fresh FMassEntityManager. */
	TSharedRef<FMassEntityManager> MakeInitializedEntityManager(const bool bCallPostInitialize = true)
	{
		TSharedRef<FMassEntityManager> Manager = MakeShareable(new FMassEntityManager(FAITestHelpers::GetWorld()));
		FMassEntityManagerStorageInitParams InitParams;
		InitParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
		Manager->Initialize(InitParams);
		if (bCallPostInitialize)
		{
			Manager->PostInitialize();
		}
		return Manager;
	}

	struct FTypeManager_Subsystem : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			const FSystemTypeTraits TestSubsystemTraits = FSystemTypeTraits::Make<UMassTestWorldSubsystem>();

			AITEST_EQUAL("Subsystem bGameThreadOnly value", TestSubsystemTraits.bGameThreadOnly, TMassExternalSubsystemTraits<UMassTestWorldSubsystem>::GameThreadOnly)
			AITEST_EQUAL("Subsystem ThreadSafeWrite value", TestSubsystemTraits.bThreadSafeWrite, TMassExternalSubsystemTraits<UMassTestWorldSubsystem>::ThreadSafeWrite)

			const FSharedFragmentTypeTraits TestSharedFragmentTraits = FSharedFragmentTypeTraits::Make<FTestSharedFragment_Int>();
			AITEST_EQUAL("Shared fragment bGameThreadOnly value", TestSharedFragmentTraits.bGameThreadOnly, TMassSharedFragmentTraits<FTestSharedFragment_Int>::GameThreadOnly)

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_Subsystem, "System.Mass.TypeManager.StaticSubsystem");

	//-------------------------------------------------------------------------
	// Static type registration tests
	//-------------------------------------------------------------------------

	/** Verify that a statically registered subsystem type appears in a new TypeManager after RegisterBuiltInTypes. */
	struct FTypeManager_StaticRegistration_Subsystem : FExecutionTestBase
	{
		virtual bool InstantTest() override
		{
			CA_ASSUME(EntityManager);

			// Register a subsystem type statically via the RAII handle
			FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<UMassTestWorldSubsystem>();
			AITEST_TRUE("Handle is valid after registration", Handle.IsValid());

			// Create a fresh entity manager and initialize it - this triggers RegisterBuiltInTypes
			TSharedRef<FMassEntityManager> TestEntityManager = MakeInitializedEntityManager();

			// The statically registered type should be in the new TypeManager
			const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(UMassTestWorldSubsystem::StaticClass());
			const FTypeInfo* TypeInfo = TestEntityManager->GetTypeManager().GetTypeInfo(TypeHandle);
			AITEST_NOT_NULL("Statically registered subsystem type found in TypeManager", TypeInfo);
			AITEST_NOT_NULL("TypeInfo has subsystem traits", TypeInfo ? TypeInfo->GetAsSystemTraits() : nullptr);

			TestEntityManager->Deinitialize();
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_StaticRegistration_Subsystem, "System.Mass.TypeManager.StaticRegistration.Subsystem");

	/** Verify that registering via the FMassSystem wrapper struct resolves to the associated subsystem class. */
	struct FTypeManager_Registration_SystemWrapper : FExecutionTestBase
	{
		virtual bool InstantTest() override
		{
			CA_ASSUME(EntityManager);

			// Static registration via the wrapper struct type
			FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<FMassSystem_TestWorldSubsystem>();
			AITEST_TRUE("Handle is valid after registration", Handle.IsValid());

			TSharedRef<FMassEntityManager> TestEntityManager = MakeInitializedEntityManager();

			// The registration is expected to be keyed on the associated subsystem class
			const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(UMassTestWorldSubsystem::StaticClass());
			const FTypeInfo* TypeInfo = TestEntityManager->GetTypeManager().GetTypeInfo(TypeHandle);
			AITEST_NOT_NULL("Wrapper-registered subsystem type found in TypeManager", TypeInfo);
			AITEST_NOT_NULL("TypeInfo has subsystem traits", TypeInfo ? TypeInfo->GetAsSystemTraits() : nullptr);

			// Instance-level registration via the wrapper struct type
			FTypeManager& TypeManager = TestEntityManager->GetTypeManager();
			const FTypeHandle InstanceHandle = TypeManager.RegisterType<FMassSystem_TestParallelSubsystem>();
			const FTypeInfo* InstanceTypeInfo = TypeManager.GetTypeInfo(InstanceHandle);
			AITEST_NOT_NULL("Wrapper-registered instance type found in TypeManager", InstanceTypeInfo);

			TestEntityManager->Deinitialize();
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_Registration_SystemWrapper, "System.Mass.TypeManager.StaticRegistration.SystemWrapper");

	/** Verify that a statically registered shared fragment type appears in a new TypeManager after RegisterBuiltInTypes. */
	struct FTypeManager_StaticRegistration_SharedFragment : FExecutionTestBase
	{
		virtual bool InstantTest() override
		{
			CA_ASSUME(EntityManager);

			FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<FTestSharedFragment_Int>();
			AITEST_TRUE("Handle is valid after registration", Handle.IsValid());

			TSharedRef<FMassEntityManager> TestEntityManager = MakeInitializedEntityManager();

			const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(FTestSharedFragment_Int::StaticStruct());
			const FTypeInfo* TypeInfo = TestEntityManager->GetTypeManager().GetTypeInfo(TypeHandle);
			AITEST_NOT_NULL("Statically registered shared fragment type found in TypeManager", TypeInfo);
			AITEST_NOT_NULL("TypeInfo has shared fragment traits", TypeInfo ? TypeInfo->GetAsSharedFragmentTraits() : nullptr);

			TestEntityManager->Deinitialize();
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_StaticRegistration_SharedFragment, "System.Mass.TypeManager.StaticRegistration.SharedFragment");

	/** Verify that destroying the RAII handle removes the type from the static registry. */
	struct FTypeManager_StaticRegistration_HandleDeregisters : FExecutionTestBase
	{
		virtual bool InstantTest() override
		{
			CA_ASSUME(EntityManager);

			{
				FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<FTestSharedFragment_Int>();
				// Handle goes out of scope and should deregister
			}

			// A new entity manager should NOT see the type
			TSharedRef<FMassEntityManager> TestEntityManager = MakeInitializedEntityManager();
			
			const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(FTestSharedFragment_Int::StaticStruct());
			const FTypeInfo* TypeInfo = TestEntityManager->GetTypeManager().GetTypeInfo(TypeHandle);
			AITEST_NULL("Deregistered type should not be in new TypeManager", TypeInfo);

			TestEntityManager->Deinitialize();
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_StaticRegistration_HandleDeregisters, "System.Mass.TypeManager.StaticRegistration.HandleDeregisters");

	/** Verify that handle move semantics work: moved-from handle does not deregister. */
	struct FTypeManager_StaticRegistration_HandleMoveSemantics : FExecutionTestBase
	{
		virtual bool InstantTest() override
		{
			CA_ASSUME(EntityManager);

			FTypeManager::FStaticTypeRegistrationHandle TargetHandle;
			{
				FTypeManager::FStaticTypeRegistrationHandle SourceHandle = FTypeManager::RegisterStaticType<FTestSharedFragment_Int>();
				AITEST_TRUE("Source handle is valid", SourceHandle.IsValid());

				TargetHandle = MoveTemp(SourceHandle);
				AITEST_FALSE("Moved-from handle is invalid", SourceHandle.IsValid());
				AITEST_TRUE("Move target handle is valid", TargetHandle.IsValid());
				// SourceHandle goes out of scope - should NOT deregister
			}

			// Type should still be in the static registry because TargetHandle holds ownership
			TSharedRef<FMassEntityManager> TestEntityManager = MakeInitializedEntityManager();

			const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(FTestSharedFragment_Int::StaticStruct());
			const FTypeInfo* TypeInfo = TestEntityManager->GetTypeManager().GetTypeInfo(TypeHandle);
			AITEST_NOT_NULL("Type still registered after source handle destroyed", TypeInfo);

			TestEntityManager->Deinitialize();

			// Now destroy target handle - cleanup
			TargetHandle = FTypeManager::FStaticTypeRegistrationHandle();
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_StaticRegistration_HandleMoveSemantics, "System.Mass.TypeManager.StaticRegistration.HandleMoveSemantics");

	//-------------------------------------------------------------------------
	// Static registration automation tests
	//-------------------------------------------------------------------------

	/** Static registration survives across multiple EntityManager lifecycles. */
	struct FTypeManager_StaticRegistration_MultiLifecycle : FExecutionTestBase
	{
		virtual bool InstantTest() override
		{
			FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<UMassTestEngineSubsystem>();
			const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(UMassTestEngineSubsystem::StaticClass());

			// First entity manager lifecycle
			{
				TSharedRef<FMassEntityManager> Manager1 = MakeInitializedEntityManager();
				const FTypeInfo* TypeInfo = Manager1->GetTypeManager().GetTypeInfo(TypeHandle);
				AITEST_NOT_NULL("Type present in first EntityManager", TypeInfo);
				AITEST_NOT_NULL("First manager has subsystem traits", TypeInfo ? TypeInfo->GetAsSystemTraits() : nullptr);
				Manager1->Deinitialize();
			}

			// Second entity manager lifecycle - static registration should still be there
			{
				TSharedRef<FMassEntityManager> Manager2 = MakeInitializedEntityManager();
				const FTypeInfo* TypeInfo = Manager2->GetTypeManager().GetTypeInfo(TypeHandle);
				AITEST_NOT_NULL("Type present in second EntityManager", TypeInfo);
				Manager2->Deinitialize();
			}

			// Third - for good measure
			{
				TSharedRef<FMassEntityManager> Manager3 = MakeInitializedEntityManager();
				const FTypeInfo* TypeInfo = Manager3->GetTypeManager().GetTypeInfo(TypeHandle);
				AITEST_NOT_NULL("Type present in third EntityManager", TypeInfo);
				Manager3->Deinitialize();
			}

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_StaticRegistration_MultiLifecycle, "System.Mass.TypeManager.StaticRegistration.MultiLifecycle");

	/** Delegate handler overrides statically registered type (delegate runs after static drain). */
	struct FTypeManager_StaticRegistration_DelegateOverridesStatic : FExecutionTestBase
	{
		FTypeManager::FStaticTypeRegistrationHandle StaticHandle;
		FDelegateHandle BuiltInTypesDelegateHandle;

		virtual bool SetUp() override
		{
			if (!FExecutionTestBase::SetUp())
			{
				return false;
			}

			StaticHandle = FTypeManager::RegisterStaticType<UMassTestWorldSubsystem>();
			BuiltInTypesDelegateHandle = FTypeManager::OnRegisterBuiltInTypes.AddLambda([](FTypeManager& TypeMgr)
			{
				const FTypeInfo* TypeInfo = TypeMgr.GetTypeInfo(UMassTestWorldSubsystem::StaticClass());
				const FSystemTypeTraits* DefaultTraits = TypeInfo ? TypeInfo->GetAsSystemTraits() : nullptr;
				if (DefaultTraits == nullptr)
				{
					// leave the registration untouched; InstantTest's assertions will report the failure
					return;
				}
				FSystemTypeTraits OverriddenTraits = *DefaultTraits;
				// change the default values
				OverriddenTraits.bGameThreadOnly = !TMassExternalSubsystemTraits<UMassTestWorldSubsystem>::GameThreadOnly;
				OverriddenTraits.bThreadSafeWrite = !TMassExternalSubsystemTraits<UMassTestWorldSubsystem>::ThreadSafeWrite;
				TypeMgr.RegisterType(UMassTestWorldSubsystem::StaticClass(), MoveTemp(OverriddenTraits));
			});
			return true;
		}

		virtual void TearDown() override
		{
			FTypeManager::OnRegisterBuiltInTypes.Remove(BuiltInTypesDelegateHandle);
			StaticHandle = FTypeManager::FStaticTypeRegistrationHandle();
			FExecutionTestBase::TearDown();
		}

		virtual bool InstantTest() override
		{
			TSharedRef<FMassEntityManager> TestManager = MakeInitializedEntityManager();

			const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(UMassTestWorldSubsystem::StaticClass());
			const FTypeInfo* TypeInfo = TestManager->GetTypeManager().GetTypeInfo(TypeHandle);
			AITEST_NOT_NULL("Type is registered", TypeInfo);

			const FSystemTypeTraits* Traits = TypeInfo ? TypeInfo->GetAsSystemTraits() : nullptr;
			AITEST_NOT_NULL("Has subsystem traits", Traits);
			if (Traits)
			{
				// Delegate runs AFTER static drain, so the delegate's traits should win
				AITEST_NOT_EQUAL("Delegate override: bGameThreadOnly should be different than defaults", Traits->bGameThreadOnly
					, static_cast<bool>(TMassExternalSubsystemTraits<UMassTestWorldSubsystem>::GameThreadOnly));
				AITEST_NOT_EQUAL("Delegate override: bThreadSafeWrite should be different than defaults", Traits->bThreadSafeWrite
					, static_cast<bool>(TMassExternalSubsystemTraits<UMassTestWorldSubsystem>::ThreadSafeWrite));
			}

			TestManager->Deinitialize();
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_StaticRegistration_DelegateOverridesStatic, "System.Mass.TypeManager.StaticRegistration.DelegateOverridesStatic");

	/** Instance-level RegisterType (from subsystem Initialize) and static registration coexist.
	 * Per-instance registration happens before PostInitialize, static drain happens during PostInitialize.
	 * Static drain overwrites the per-instance data (it runs in RegisterBuiltInTypes which is after Initialize). */
	struct FTypeManager_StaticRegistration_OverridePrecedence : FExecutionTestBase
	{
		virtual bool InstantTest() override
		{
			// Register statically with specific traits (use Make<> to get properly initialized traits, then override)
			FSystemTypeTraits StaticTraits = FSystemTypeTraits::Make<UMassTestEngineSubsystem>();
			StaticTraits.bGameThreadOnly = false;
			StaticTraits.bThreadSafeWrite = true;
			FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType(
				UMassTestEngineSubsystem::StaticClass(), MoveTemp(StaticTraits));

			// Create a manager, register the same type with different traits BEFORE PostInitialize
			TSharedRef<FMassEntityManager> TestManager = MakeInitializedEntityManager(/*bCallPostInitialize=*/false);

			// Simulate what a subsystem's Initialize() would do - register before PostInitialize
			FSystemTypeTraits InstanceTraits = FSystemTypeTraits::Make<UMassTestEngineSubsystem>();
			InstanceTraits.bGameThreadOnly = true;
			InstanceTraits.bThreadSafeWrite = false;
			TestManager->GetTypeManager().RegisterType(UMassTestEngineSubsystem::StaticClass(), MoveTemp(InstanceTraits));

			// Now PostInitialize - this drains static types (which re-registers with static traits)
			TestManager->PostInitialize();

			const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(UMassTestEngineSubsystem::StaticClass());
			const FTypeInfo* TypeInfo = TestManager->GetTypeManager().GetTypeInfo(TypeHandle);
			AITEST_NOT_NULL("Type is registered", TypeInfo);

			const FSystemTypeTraits* Traits = TypeInfo ? TypeInfo->GetAsSystemTraits() : nullptr;
			AITEST_NOT_NULL("Has subsystem traits", Traits);
			if (Traits)
			{
				// Static drain runs during PostInitialize, AFTER instance-level registration,
				// so the static traits overwrite the instance traits
				AITEST_FALSE("Static override wins: bGameThreadOnly should be false", Traits->bGameThreadOnly);
				AITEST_TRUE("Static override wins: bThreadSafeWrite should be true", Traits->bThreadSafeWrite);
			}

			TestManager->Deinitialize();
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_StaticRegistration_OverridePrecedence, "System.Mass.TypeManager.StaticRegistration.OverridePrecedence");

	/** Processor can declare a subsystem requirement on a statically registered type and resolve it. */
	struct FTypeManager_StaticRegistration_ProcessorSubsystemRequirement : FExecutionTestBase
	{
		FTypeManager_StaticRegistration_ProcessorSubsystemRequirement()
		{
			bMakeWorldEntityManagersOwner = true;
		}

		virtual bool InstantTest() override
		{
			CA_ASSUME(EntityManager);

			// The test's own EntityManager is already initialized.
			// Register the engine subsystem type statically so it's known to the type system.
			FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<UMassTestEngineSubsystem>();

			// Re-register into the existing EntityManager's TypeManager so it sees it too
			// (the existing manager was already PostInitialized before our static registration)
			EntityManager->GetTypeManager().RegisterType<UMassTestEngineSubsystem>();

			// Set up a query with a subsystem requirement
			FMassEntityQuery EntityQuery(EntityManager.ToSharedRef());
			EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
			EntityQuery.AddSubsystemRequirement<UMassTestEngineSubsystem>(EMassFragmentAccess::ReadOnly);

			// Create an entity so the query has something to iterate
			const UScriptStruct* FragmentList[] = { FTestFragment_Float::StaticStruct() };
			FMassArchetypeHandle Archetype = EntityManager->CreateArchetype(FragmentList);
			EntityManager->CreateEntity(Archetype);

			// Execute the query - verify the subsystem is accessible
			UMassTestEngineSubsystem* ActualSubsystem = GEngine ? GEngine->GetEngineSubsystem<UMassTestEngineSubsystem>() : nullptr;
			const UMassTestEngineSubsystem* AccessedSubsystem = nullptr;
			bool bQueryExecuted = false;

			FMassExecutionContext ExecutionContext(*EntityManager);
			EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& Context)
			{
				bQueryExecuted = true;
				AccessedSubsystem = Context.GetSubsystem<UMassTestEngineSubsystem>();
			});

			AITEST_TRUE("Query executed at least once", bQueryExecuted);
			if (ActualSubsystem)
			{
				AITEST_EQUAL("Accessed subsystem matches actual engine subsystem", ActualSubsystem, AccessedSubsystem);
			}

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_StaticRegistration_ProcessorSubsystemRequirement, "System.Mass.TypeManager.StaticRegistration.ProcessorSubsystemRequirement");

	/** Assigning a new registration to an existing handle deregisters the old type. */
	struct FTypeManager_StaticRegistration_HandleReassignment : FExecutionTestBase
	{
		virtual bool InstantTest() override
		{
			// Register shared fragment first
			FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<FTestSharedFragment_Int>();
			const FTypeHandle SharedFragHandle = FTypeManager::MakeTypeHandle(FTestSharedFragment_Int::StaticStruct());

			// Now reassign the handle to hold a subsystem type instead
			Handle = FTypeManager::RegisterStaticType<UMassTestEngineSubsystem>();
			const FTypeHandle SubsystemHandle = FTypeManager::MakeTypeHandle(UMassTestEngineSubsystem::StaticClass());

			// Create a new manager and verify: old type gone, new type present
			TSharedRef<FMassEntityManager> TestManager = MakeInitializedEntityManager();

			const FTypeInfo* SharedFragInfo = TestManager->GetTypeManager().GetTypeInfo(SharedFragHandle);
			AITEST_NULL("Old type (shared fragment) should be deregistered", SharedFragInfo);

			const FTypeInfo* SubsystemInfo = TestManager->GetTypeManager().GetTypeInfo(SubsystemHandle);
			AITEST_NOT_NULL("New type (subsystem) should be registered", SubsystemInfo);
			AITEST_NOT_NULL("New type has subsystem traits", SubsystemInfo ? SubsystemInfo->GetAsSystemTraits() : nullptr);

			TestManager->Deinitialize();
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_StaticRegistration_HandleReassignment, "System.Mass.TypeManager.StaticRegistration.HandleReassignment");

	/** Dynamic (generic) FMassSystem wrappers are shared across EntityManagers and survive the death of the
	 * manager that first resolved them. FMassSystemBitSet's index space is process-wide, and requirement bitsets
	 * holding a wrapper's index can outlive any single manager - a GC'd wrapper would leave a permanently dead
	 * index behind (resolving to a null type at subsystem-caching time). */
	struct FTypeManager_DynamicWrapper_SurvivesManagerLifecycle : FExecutionTestBase
	{
		virtual bool InstantTest() override
		{
			UClass* SubsystemClass = UMassTestGameInstanceSubsystem::StaticClass();

			// Register via the runtime path (traits with no SystemStruct indication) - resolves to a dynamic wrapper
			TSharedPtr<FMassEntityManager> ManagerA = MakeInitializedEntityManager();
			ManagerA->GetTypeManager().RegisterType(SubsystemClass, FSystemTypeTraits::Make(SubsystemClass));
			const UScriptStruct* WrapperA = ManagerA->GetTypeManager().FindSystemStructForSubsystem(SubsystemClass);
			AITEST_NOT_NULL("Dynamic wrapper resolved for manager A", WrapperA);
			// Pins the "dynamic" part: the subsystem also has a statically declared wrapper, and resolving to
			// that one instead would leave the rest of the test passing without ever exercising a dynamic
			// wrapper's lifetime.
			AITEST_NOT_EQUAL("The runtime path resolves to something other than the statically declared wrapper"
				, WrapperA, static_cast<const UScriptStruct*>(FMassSystem_TestGameInstanceSubsystem::StaticStruct()));
			const int32 WrapperIndex = FMassSystemBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(WrapperA));

			// A second manager resolves the same subsystem class to the very same wrapper struct
			TSharedRef<FMassEntityManager> ManagerB = MakeInitializedEntityManager();
			ManagerB->GetTypeManager().RegisterType(SubsystemClass, FSystemTypeTraits::Make(SubsystemClass));
			const UScriptStruct* WrapperB = ManagerB->GetTypeManager().FindSystemStructForSubsystem(SubsystemClass);
			AITEST_EQUAL("Both managers resolve to the same wrapper struct", WrapperA, WrapperB);

			// Destroy manager A and force GC - the wrapper and its bitset index must remain valid for manager B
			ManagerA->Deinitialize();
			ManagerA.Reset();
			CollectGarbage(RF_NoFlags);

			const UScriptStruct* ResolvedAfterGC = FMassSystemBitSet::GetTypeAtIndex(WrapperIndex);
			AITEST_EQUAL("Wrapper's bitset index still resolves after the creating manager died", WrapperB, ResolvedAfterGC);

			// The CacheSubsystem path: manager B can still translate the wrapper back to the subsystem class
			const UClass* FoundClass = ManagerB->GetTypeManager().GetSystemToSubsystemMap().FindRef(WrapperB);
			AITEST_EQUAL("Wrapper still maps to the subsystem class in manager B", static_cast<const UClass*>(SubsystemClass), FoundClass);

			ManagerB->Deinitialize();
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_DynamicWrapper_SurvivesManagerLifecycle, "System.Mass.TypeManager.DynamicWrapper.SurvivesManagerLifecycle");

	/** Re-registering a subsystem with a different (static) wrapper must keep the superseded dynamic wrapper's
	 * bitset index and reverse mapping alive - requirement bitsets resolved before the re-registration still hold
	 * the old wrapper's index and need it translated back to the subsystem class. */
	struct FTypeManager_DynamicWrapper_SurvivesSupersede : FExecutionTestBase
	{
		virtual bool InstantTest() override
		{
			UClass* SubsystemClass = UMassTestLocalPlayerSubsystem::StaticClass();

			// First registration via the runtime path - resolves to a dynamic wrapper
			TSharedRef<FMassEntityManager> TestManager = MakeInitializedEntityManager();
			TestManager->GetTypeManager().RegisterType(SubsystemClass, FSystemTypeTraits::Make(SubsystemClass));
			const UScriptStruct* DynamicWrapper = TestManager->GetTypeManager().FindSystemStructForSubsystem(SubsystemClass);
			AITEST_NOT_NULL("Dynamic wrapper resolved", DynamicWrapper);
			const int32 DynamicWrapperIndex = FMassSystemBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(DynamicWrapper));

			// Re-register with the static wrapper, superseding the dynamic one
			TestManager->GetTypeManager().RegisterType(SubsystemClass, FSystemTypeTraits::Make<UMassTestLocalPlayerSubsystem>());
			const UScriptStruct* StaticWrapper = TestManager->GetTypeManager().FindSystemStructForSubsystem(SubsystemClass);
			AITEST_EQUAL("New resolutions get the static wrapper", static_cast<const UScriptStruct*>(FMassSystem_TestLocalPlayerSubsystem::StaticStruct()), StaticWrapper);

			CollectGarbage(RF_NoFlags);

			// The superseded wrapper's index and reverse mapping must still work (pre-supersede bitsets rely on them)
			const UScriptStruct* ResolvedAfterSupersede = FMassSystemBitSet::GetTypeAtIndex(DynamicWrapperIndex);
			AITEST_EQUAL("Superseded wrapper's bitset index still resolves", DynamicWrapper, ResolvedAfterSupersede);
			const UClass* FoundClass = TestManager->GetTypeManager().GetSystemToSubsystemMap().FindRef(DynamicWrapper);
			AITEST_EQUAL("Superseded wrapper still maps to the subsystem class", static_cast<const UClass*>(SubsystemClass), FoundClass);

			TestManager->Deinitialize();
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTypeManager_DynamicWrapper_SurvivesSupersede, "System.Mass.TypeManager.DynamicWrapper.SurvivesSupersede");
} // namespace UE::Mass::Test

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE