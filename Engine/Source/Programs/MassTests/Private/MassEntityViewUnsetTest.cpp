// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"

#include "TestHarness.h"
#include "Tests/EnsureScope.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

// Only compiles when DO_GUARD_SLOW is disabled.
// With it enabled, checkSlow already makes access on an unset view fatal.
#if !DO_GUARD_SLOW
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::EntityView::SharedFragmentAccessOnUnsetView", "[Mass][EntityView]")
{
	REQUIRE(EntityManager);

	FMassEntityHandle StaleHandle = EntityManager->CreateEntity(FloatsArchetype);
	EntityManager->DestroyEntity(StaleHandle);

	const FMassEntityView EntityView = FMassEntityView::TryMakeView(*EntityManager, StaleHandle);
	// a set view would never reach the archetype-less guard, making the null checks below vacuous
	INFO("TryMakeView on a destroyed entity's handle produces an unset view");
	REQUIRE_FALSE(EntityView.IsSet());

	// the two getters guard at distinct sites, one report each
	FReArmedEnsureScope EnsureScope(EnsureMessageContains(TEXT("Trying to access shared fragments while no archetype set")));
	INFO("Shared fragment access on an unset view returns null");
	CHECK(EntityView.GetSharedFragmentDataPtr<FTestSharedFragment_Int>() == nullptr);
	INFO("Const shared fragment access on an unset view returns null");
	CHECK(EntityView.GetConstSharedFragmentDataPtr<FTestConstSharedFragment_Int>() == nullptr);
	INFO("Each unset-view access is expected to be reported");
	CHECK(EnsureScope.GetCount() == 2);
}
#endif // !DO_GUARD_SLOW

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
