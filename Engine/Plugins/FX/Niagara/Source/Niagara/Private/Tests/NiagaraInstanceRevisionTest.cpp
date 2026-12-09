// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "NiagaraCommon.h"
#include "NiagaraSystem.h"
#include "UObject/Package.h"

#define INSTANCE_REVISION_TEST_ROOT "Niagara.Runtime.InstanceRevision"

/**
 * Coverage for UNiagaraSystem's instance revision, which lets a stopped componentless host detect that the instance it
 * kept was built against data that has since changed. Such a host sits in no system simulation, so nothing can push a
 * rebuild at it; it compares revisions on its next activation instead.
 *
 * Deliberately world-free. What is *not* covered here is the push half - FNiagaraSystemUpdateContext reaching live
 * hosted instances through the system simulations and firing FNiagaraOnUpdateContextReset after commit - because that
 * needs a world and a compiled asset.
 */
namespace NiagaraInstanceRevisionTests
{

/**
 * Marks every system a test created as garbage when the test ends. They are transient and unrooted either way, but until
 * the next GC every TObjectIterator<UNiagaraSystem> - including FNiagaraSystemUpdateContext's - would still see them.
 */
struct FTestSystems
{
	~FTestSystems()
	{
		for (UNiagaraSystem* System : Systems)
		{
			System->MarkAsGarbage();
		}
	}

	UNiagaraSystem* Create()
	{
		return Systems.Add_GetRef(NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient));
	}

	TArray<UNiagaraSystem*> Systems;
};

constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

} // namespace NiagaraInstanceRevisionTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInstanceRevisionStartsAboveZeroTest, INSTANCE_REVISION_TEST_ROOT ".StartsAboveZero", NiagaraInstanceRevisionTests::TestFlags)
bool FNiagaraInstanceRevisionStartsAboveZeroTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraInstanceRevisionTests;

	// An instance that never recorded a revision holds zero. If a system could also read zero, the stale instance a
	// stopped host kept would compare equal and look current - the failure this whole mechanism exists to avoid.
	FTestSystems TestSystems;
	UNiagaraSystem* System = TestSystems.Create();
	TestTrue(TEXT("A system's revision never reads as a default initialised value"), System->GetInstanceRevision() > 0);

	const uint32 BeforeBump = System->GetInstanceRevision();
	System->IncrementInstanceRevision();
	TestTrue(TEXT("Bumping moves the revision"), System->GetInstanceRevision() != BeforeBump);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUpdateContextBumpsRevisionTest, INSTANCE_REVISION_TEST_ROOT ".UpdateContextBumpsRevision", NiagaraInstanceRevisionTests::TestFlags)
bool FNiagaraUpdateContextBumpsRevisionTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraInstanceRevisionTests;

	// The bump has to happen for the system itself, not for whatever happens to be running it: a stopped host owns no
	// component and sits in no simulation, so gathering is exactly what cannot find it.
	FTestSystems TestSystems;
	UNiagaraSystem* System = TestSystems.Create();
	UNiagaraSystem* OtherSystem = TestSystems.Create();

	const uint32 SystemRevision = System->GetInstanceRevision();
	const uint32 OtherRevision = OtherSystem->GetInstanceRevision();

	{
		FNiagaraSystemUpdateContext UpdateContext;
		UpdateContext.Add(System, /*bReInit*/ true);
		UpdateContext.CommitUpdate();
	}

	TestTrue(TEXT("Adding a system bumps its revision even with nothing running it"), System->GetInstanceRevision() != SystemRevision);
	TestEqual(TEXT("A system the update never mentioned keeps its revision"), OtherSystem->GetInstanceRevision(), OtherRevision);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraResetOnlyUpdateContextKeepsRevisionTest, INSTANCE_REVISION_TEST_ROOT ".ResetOnlyUpdateContextKeepsRevision", NiagaraInstanceRevisionTests::TestFlags)
bool FNiagaraResetOnlyUpdateContextKeepsRevisionTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraInstanceRevisionTests;

	// Only a reinit invalidates a kept instance: a reset leaves a component's emitters in place, even after a recache.
	// Bumping here would make every stopped host rebuild on its next activation after something like AddAll(false).
	FTestSystems TestSystems;
	UNiagaraSystem* System = TestSystems.Create();

	const uint32 SystemRevision = System->GetInstanceRevision();

	{
		FNiagaraSystemUpdateContext UpdateContext;
		UpdateContext.Add(System, /*bReInit*/ false);
		UpdateContext.CommitUpdate();
	}

	TestEqual(TEXT("A reset-only update leaves the revision alone"), System->GetInstanceRevision(), SystemRevision);

	return true;
}

#undef INSTANCE_REVISION_TEST_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
