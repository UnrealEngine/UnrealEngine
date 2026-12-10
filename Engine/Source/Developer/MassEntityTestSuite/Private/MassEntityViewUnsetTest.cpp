// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MassEntityTestTypes.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test
{

// Only compiles when DO_GUARD_SLOW is disabled; with it enabled, checkSlow already makes access on an unset view fatal.
#if !DO_GUARD_SLOW
struct FEntityView_SharedFragmentAccessOnUnsetView : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		FMassEntityHandle StaleHandle = EntityManager->CreateEntity(FloatsArchetype);
		EntityManager->DestroyEntity(StaleHandle);

		const FMassEntityView EntityView = FMassEntityView::TryMakeView(*EntityManager.Get(), StaleHandle);
		AITEST_FALSE("TryMakeView on a destroyed entity's handle produces an unset view", EntityView.IsSet());

		MASS_SCOPED_ENSURE_TEST(TEXT("Trying to access shared fragments while no archetype set"), 2);
		AITEST_NULL("Shared fragment access on an unset view returns null", EntityView.GetSharedFragmentDataPtr<FTestSharedFragment_Int>());
		AITEST_NULL("Const shared fragment access on an unset view returns null", EntityView.GetConstSharedFragmentDataPtr<FTestConstSharedFragment_Int>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityView_SharedFragmentAccessOnUnsetView, "System.Mass.EntityView.SharedFragmentAccessOnUnsetView");
#endif // !DO_GUARD_SLOW

} // UE::Mass::Test

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
