// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Mass/TypeManager.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

/** Helper to create, initialize, and optionally post-initialize a fresh FMassEntityManager.
 *  Mirrors FMassLLTFixture's construction (no UWorld; transient package as owner). */
static TSharedRef<FMassEntityManager> MakeInitializedEntityManager(const bool bCallPostInitialize = true)
{
	TSharedRef<FMassEntityManager> Manager = MakeShareable(new FMassEntityManager(GetTransientPackageAsObject()));

	FMassEntityManagerStorageInitParams InitializationParams;
#if WITH_MASS_CONCURRENT_RESERVE
	InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
#else
	InitializationParams.Emplace<FMassEntityManager_InitParams_SingleThreaded>();
#endif
	Manager->Initialize(InitializationParams);

	if (bCallPostInitialize)
	{
		Manager->PostInitialize();
	}
	return Manager;
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::TypeManager::StaticSubsystem", "[Mass][TypeManager]")
{
	const FSystemTypeTraits TestSubsystemTraits = FSystemTypeTraits::Make<UMassLLTWorldSubsystem>();

	INFO("Subsystem bGameThreadOnly value");
	CHECK(TestSubsystemTraits.bGameThreadOnly == TMassExternalSubsystemTraits<UMassLLTWorldSubsystem>::GameThreadOnly);
	INFO("Subsystem ThreadSafeWrite value");
	CHECK(TestSubsystemTraits.bThreadSafeWrite == TMassExternalSubsystemTraits<UMassLLTWorldSubsystem>::ThreadSafeWrite);

	const FSharedFragmentTypeTraits TestSharedFragmentTraits = FSharedFragmentTypeTraits::Make<FTestSharedFragment_Int>();
	INFO("Shared fragment bGameThreadOnly value");
	CHECK(TestSubsystemTraits.bGameThreadOnly == TMassExternalSubsystemTraits<UMassLLTWorldSubsystem>::GameThreadOnly);
}

//-------------------------------------------------------------------------
// Static type registration tests
//-------------------------------------------------------------------------

/** Verify that a statically registered subsystem type appears in a new TypeManager after RegisterBuiltInTypes. */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::TypeManager::StaticRegistration::Subsystem", "[Mass][TypeManager]")
{
	// Register a subsystem type statically via the RAII handle
	FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<UMassLLTWorldSubsystem>();
	INFO("Handle is valid after registration");
	CHECK(Handle.IsValid());

	// Create a fresh entity manager and initialize it — this triggers RegisterBuiltInTypes
	TSharedRef<FMassEntityManager> TestEntityManager = MakeInitializedEntityManager();

	// The statically registered type should be in the new TypeManager
	const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(UMassLLTWorldSubsystem::StaticClass());
	const FTypeInfo* TypeInfo = TestEntityManager->GetTypeManager().GetTypeInfo(TypeHandle);
	INFO("Statically registered subsystem type found in TypeManager");
	REQUIRE(TypeInfo != nullptr);
	INFO("TypeInfo has subsystem traits");
	CHECK(TypeInfo->GetAsSystemTraits() != nullptr);

	TestEntityManager->Deinitialize();
}

/** Verify that a statically registered shared fragment type appears in a new TypeManager after RegisterBuiltInTypes. */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::TypeManager::StaticRegistration::SharedFragment", "[Mass][TypeManager]")
{
	FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<FTestSharedFragment_Int>();
	INFO("Handle is valid after registration");
	CHECK(Handle.IsValid());

	TSharedRef<FMassEntityManager> TestEntityManager = MakeInitializedEntityManager();

	const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(FTestSharedFragment_Int::StaticStruct());
	const FTypeInfo* TypeInfo = TestEntityManager->GetTypeManager().GetTypeInfo(TypeHandle);
	INFO("Statically registered shared fragment type found in TypeManager");
	REQUIRE(TypeInfo != nullptr);
	INFO("TypeInfo has shared fragment traits");
	CHECK(TypeInfo->GetAsSharedFragmentTraits() != nullptr);

	TestEntityManager->Deinitialize();
}

/** Verify that destroying the RAII handle removes the type from the static registry. */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::TypeManager::StaticRegistration::HandleDeregisters", "[Mass][TypeManager]")
{
	{
		FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<FTestSharedFragment_Int>();
		// Handle goes out of scope and should deregister
	}

	// A new entity manager should NOT see the type
	TSharedRef<FMassEntityManager> TestEntityManager = MakeInitializedEntityManager();

	const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(FTestSharedFragment_Int::StaticStruct());
	const FTypeInfo* TypeInfo = TestEntityManager->GetTypeManager().GetTypeInfo(TypeHandle);
	INFO("Deregistered type should not be in new TypeManager");
	CHECK(TypeInfo == nullptr);

	TestEntityManager->Deinitialize();
}

/** Verify that handle move semantics work: moved-from handle does not deregister. */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::TypeManager::StaticRegistration::HandleMoveSemantics", "[Mass][TypeManager]")
{
	FTypeManager::FStaticTypeRegistrationHandle TargetHandle;
	{
		FTypeManager::FStaticTypeRegistrationHandle SourceHandle = FTypeManager::RegisterStaticType<FTestSharedFragment_Int>();
		INFO("Source handle is valid");
		CHECK(SourceHandle.IsValid());

		TargetHandle = MoveTemp(SourceHandle);
		INFO("Moved-from handle is invalid");
		CHECK_FALSE(SourceHandle.IsValid());
		INFO("Move target handle is valid");
		CHECK(TargetHandle.IsValid());
		// SourceHandle goes out of scope — should NOT deregister
	}

	// Type should still be in the static registry because TargetHandle holds ownership
	TSharedRef<FMassEntityManager> TestEntityManager = MakeInitializedEntityManager();

	const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(FTestSharedFragment_Int::StaticStruct());
	const FTypeInfo* TypeInfo = TestEntityManager->GetTypeManager().GetTypeInfo(TypeHandle);
	INFO("Type still registered after source handle destroyed");
	CHECK(TypeInfo != nullptr);

	TestEntityManager->Deinitialize();

	// Now destroy target handle — cleanup
	TargetHandle = FTypeManager::FStaticTypeRegistrationHandle();
}

/** Static registration survives across multiple EntityManager lifecycles. */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::TypeManager::StaticRegistration::MultiLifecycle", "[Mass][TypeManager]")
{
	FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<UMassLLTEngineSubsystem>();
	const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(UMassLLTEngineSubsystem::StaticClass());

	// First entity manager lifecycle
	{
		TSharedRef<FMassEntityManager> Manager1 = MakeInitializedEntityManager();
		const FTypeInfo* TypeInfo = Manager1->GetTypeManager().GetTypeInfo(TypeHandle);
		INFO("Type present in first EntityManager");
		REQUIRE(TypeInfo != nullptr);
		INFO("First manager has subsystem traits");
		CHECK(TypeInfo->GetAsSystemTraits() != nullptr);
		Manager1->Deinitialize();
	}

	// Second entity manager lifecycle — static registration should still be there
	{
		TSharedRef<FMassEntityManager> Manager2 = MakeInitializedEntityManager();
		const FTypeInfo* TypeInfo = Manager2->GetTypeManager().GetTypeInfo(TypeHandle);
		INFO("Type present in second EntityManager");
		CHECK(TypeInfo != nullptr);
		Manager2->Deinitialize();
	}

	// Third — for good measure
	{
		TSharedRef<FMassEntityManager> Manager3 = MakeInitializedEntityManager();
		const FTypeInfo* TypeInfo = Manager3->GetTypeManager().GetTypeInfo(TypeHandle);
		INFO("Type present in third EntityManager");
		CHECK(TypeInfo != nullptr);
		Manager3->Deinitialize();
	}
}

/** Delegate handler overrides statically registered type (delegate runs after static drain). */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::TypeManager::StaticRegistration::DelegateOverridesStatic", "[Mass][TypeManager]")
{
	// Inlined SetUp: register statically and bind the delegate before creating the manager
	FTypeManager::FStaticTypeRegistrationHandle StaticHandle = FTypeManager::RegisterStaticType<UMassLLTWorldSubsystem>();
	FDelegateHandle BuiltInTypesDelegateHandle = FTypeManager::OnRegisterBuiltInTypes.AddLambda([](FTypeManager& TypeMgr)
	{
		const FTypeInfo* TypeInfo = TypeMgr.GetTypeInfo(UMassLLTWorldSubsystem::StaticClass());
		const FSystemTypeTraits* DefaultTraits = TypeInfo ? TypeInfo->GetAsSystemTraits() : nullptr;
		if (DefaultTraits == nullptr)
		{
			// leave the registration untouched; the checks below will report the failure
			return;
		}
		FSystemTypeTraits OverriddenTraits = *DefaultTraits;
		// change the default values
		OverriddenTraits.bGameThreadOnly = !TMassExternalSubsystemTraits<UMassLLTWorldSubsystem>::GameThreadOnly;
		OverriddenTraits.bThreadSafeWrite = !TMassExternalSubsystemTraits<UMassLLTWorldSubsystem>::ThreadSafeWrite;
		TypeMgr.RegisterType(UMassLLTWorldSubsystem::StaticClass(), MoveTemp(OverriddenTraits));
	});

	{
		TSharedRef<FMassEntityManager> TestManager = MakeInitializedEntityManager();

		const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(UMassLLTWorldSubsystem::StaticClass());
		const FTypeInfo* TypeInfo = TestManager->GetTypeManager().GetTypeInfo(TypeHandle);
		INFO("Type is registered");
		REQUIRE(TypeInfo != nullptr);

		const FSystemTypeTraits* Traits = TypeInfo->GetAsSystemTraits();
		INFO("Has subsystem traits");
		REQUIRE(Traits != nullptr);

		// Delegate runs AFTER static drain, so the delegate's traits should win
		INFO("Delegate override: bGameThreadOnly should be different than defaults");
		CHECK(Traits->bGameThreadOnly != static_cast<bool>(TMassExternalSubsystemTraits<UMassLLTWorldSubsystem>::GameThreadOnly));
		INFO("Delegate override: bThreadSafeWrite should be different than defaults");
		CHECK(Traits->bThreadSafeWrite != static_cast<bool>(TMassExternalSubsystemTraits<UMassLLTWorldSubsystem>::ThreadSafeWrite));

		TestManager->Deinitialize();
	}

	// Inlined TearDown: unbind the delegate and release the static handle
	FTypeManager::OnRegisterBuiltInTypes.Remove(BuiltInTypesDelegateHandle);
	StaticHandle = FTypeManager::FStaticTypeRegistrationHandle();
}

/** Instance-level RegisterType (from subsystem Initialize) and static registration coexist.
 * Per-instance registration happens before PostInitialize, static drain happens during PostInitialize.
 * Static drain overwrites the per-instance data (it runs in RegisterBuiltInTypes which is after Initialize). */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::TypeManager::StaticRegistration::OverridePrecedence", "[Mass][TypeManager]")
{
	// Register statically with specific traits (use Make<> to get properly initialized traits, then override)
	FSystemTypeTraits StaticTraits = FSystemTypeTraits::Make<UMassLLTEngineSubsystem>();
	StaticTraits.bGameThreadOnly = false;
	StaticTraits.bThreadSafeWrite = true;
	FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType(
		UMassLLTEngineSubsystem::StaticClass(), MoveTemp(StaticTraits));

	// Create a manager, register the same type with different traits BEFORE PostInitialize
	TSharedRef<FMassEntityManager> TestManager = MakeInitializedEntityManager(/*bCallPostInitialize=*/false);

	// Simulate what a subsystem's Initialize() would do — register before PostInitialize
	FSystemTypeTraits InstanceTraits = FSystemTypeTraits::Make<UMassLLTEngineSubsystem>();
	InstanceTraits.bGameThreadOnly = true;
	InstanceTraits.bThreadSafeWrite = false;
	TestManager->GetTypeManager().RegisterType(UMassLLTEngineSubsystem::StaticClass(), MoveTemp(InstanceTraits));

	// Now PostInitialize — this drains static types (which re-registers with static traits)
	TestManager->PostInitialize();

	const FTypeHandle TypeHandle = FTypeManager::MakeTypeHandle(UMassLLTEngineSubsystem::StaticClass());
	const FTypeInfo* TypeInfo = TestManager->GetTypeManager().GetTypeInfo(TypeHandle);
	INFO("Type is registered");
	REQUIRE(TypeInfo != nullptr);

	const FSystemTypeTraits* Traits = TypeInfo->GetAsSystemTraits();
	INFO("Has subsystem traits");
	REQUIRE(Traits != nullptr);

	// Static drain runs during PostInitialize, AFTER instance-level registration,
	// so the static traits overwrite the instance traits
	INFO("Static override wins: bGameThreadOnly should be false");
	CHECK_FALSE(Traits->bGameThreadOnly);
	INFO("Static override wins: bThreadSafeWrite should be true");
	CHECK(Traits->bThreadSafeWrite);

	TestManager->Deinitialize();
}

/** Assigning a new registration to an existing handle deregisters the old type. */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::TypeManager::StaticRegistration::HandleReassignment", "[Mass][TypeManager]")
{
	// Register shared fragment first
	FTypeManager::FStaticTypeRegistrationHandle Handle = FTypeManager::RegisterStaticType<FTestSharedFragment_Int>();
	const FTypeHandle SharedFragHandle = FTypeManager::MakeTypeHandle(FTestSharedFragment_Int::StaticStruct());

	// Now reassign the handle to hold a subsystem type instead
	Handle = FTypeManager::RegisterStaticType<UMassLLTEngineSubsystem>();
	const FTypeHandle SubsystemHandle = FTypeManager::MakeTypeHandle(UMassLLTEngineSubsystem::StaticClass());

	// Create a new manager and verify: old type gone, new type present
	TSharedRef<FMassEntityManager> TestManager = MakeInitializedEntityManager();

	const FTypeInfo* SharedFragInfo = TestManager->GetTypeManager().GetTypeInfo(SharedFragHandle);
	INFO("Old type (shared fragment) should be deregistered");
	CHECK(SharedFragInfo == nullptr);

	const FTypeInfo* SubsystemInfo = TestManager->GetTypeManager().GetTypeInfo(SubsystemHandle);
	INFO("New type (subsystem) should be registered");
	REQUIRE(SubsystemInfo != nullptr);
	INFO("New type has subsystem traits");
	CHECK(SubsystemInfo->GetAsSystemTraits() != nullptr);

	TestManager->Deinitialize();
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
