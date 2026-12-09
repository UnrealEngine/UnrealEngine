// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseModularTest.h"
#include "VerseContentScope.h"
#include "VerseComputationLimitControl.h"
#include "ModularTestLog.h"
#include "Engine/World.h"
#if WITH_VERSE_BPVM
#include "VerseTaskGroup.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseModularTest)

void UVerseTestSuite::SetupTestSuite_Implementation()
{
	// The ContentScopeGuard stays alive for the entire test bucket (across ticks).
	// The Verse hang detector measures wall-clock time from when the guard was pushed,
	// so it would fire between suite setup and test execution. Disable limits for the
	// duration of the suite - same approach as VerseTestScriptCmd/VerseTestNativeCmd.
	VerseComputationLimitControl::SetComputationLimits(false);

	UWorld* World = GetTestWorld();
	ContentScope = verse::MakeContentScope(World ? static_cast<UObject*>(World) : static_cast<UObject*>(this));
	ContentScopeGuard.Emplace(ContentScope.ToSharedRef());
	HoldTaskGroup();
	UE_LOGF(LogModularTest, Display, "[VerseTestSuite] ContentScope created (World: %ls)",
		World ? *World->GetName() : TEXT("none"));
}

void UVerseTestSuite::TeardownTestSuite_Implementation()
{
	ContentScopeGuard.Reset();
	ContentScope.Reset();
	HeldTaskGroup.Reset();
	VerseComputationLimitControl::SetComputationLimits(true);
	UE_LOGF(LogModularTest, Display, "[VerseTestSuite] ContentScope released");
}

bool UVerseTestSuite::RecoverTerminatedContentScope()
{
	if (!ContentScope.IsValid() || !ContentScope->WasTerminated())
	{
		return false;
	}
	// The phases are polled from MTF's tick, where this suite's guard is the only one pushed. Popping it from anywhere
	// else would leave the guard stack pointing at a destroyed guard.
	if (!ContentScopeGuard.IsSet() || !verse::FContentScopeGuard::IsActive()
		|| &verse::FContentScopeGuard::GetActiveScope().Get() != ContentScope.Get())
	{
		UE_LOGF(LogModularTest, Warning, "[VerseTestSuite] ContentScope was terminated, but its guard is not the active one; not resetting it here");
		return false;
	}
	// Popping the guard runs the terminated task group's pending Shutdown (HeldTaskGroup keeps it alive until then),
	// and any other OnInactive callbacks queued on the root guard since the suite started.
	ContentScopeGuard.Reset();
	ContentScope->ResetTerminationState();
	ContentScopeGuard.Emplace(ContentScope.ToSharedRef());
	HoldTaskGroup();
	UE_LOGF(LogModularTest, Display, "[VerseTestSuite] ContentScope was terminated by a Verse runtime error; reset it");
	return true;
}

void UVerseTestSuite::HoldTaskGroup()
{
#if WITH_VERSE_BPVM
	HeldTaskGroup.Reset(ContentScope->GetTaskGroup());
#endif
}

EMTFTestContext UVerseTestSuite::GetSupportedContexts_Implementation() const
{
	return EMTFTestContext::Server;
}

TSubclassOf<UModularTestSuite> UVerseModularTest::GetTestSuite_Implementation() const
{
	return UVerseTestSuite::StaticClass();
}
