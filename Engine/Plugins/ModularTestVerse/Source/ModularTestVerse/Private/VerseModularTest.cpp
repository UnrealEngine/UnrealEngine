// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseModularTest.h"
#include "VerseContentScope.h"
#include "VerseComputationLimitControl.h"
#include "ModularTestLog.h"
#include "Engine/World.h"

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
	UE_LOGF(LogModularTest, Display, "[VerseTestSuite] ContentScope created (World: %ls)",
		World ? *World->GetName() : TEXT("none"));
}

void UVerseTestSuite::TeardownTestSuite_Implementation()
{
	ContentScopeGuard.Reset();
	ContentScope.Reset();
	VerseComputationLimitControl::SetComputationLimits(true);
	UE_LOGF(LogModularTest, Display, "[VerseTestSuite] ContentScope released");
}

EMTFTestContext UVerseTestSuite::GetSupportedContexts_Implementation() const
{
	return EMTFTestContext::Server;
}

TSubclassOf<UModularTestSuite> UVerseModularTest::GetTestSuite_Implementation() const
{
	return UVerseTestSuite::StaticClass();
}
