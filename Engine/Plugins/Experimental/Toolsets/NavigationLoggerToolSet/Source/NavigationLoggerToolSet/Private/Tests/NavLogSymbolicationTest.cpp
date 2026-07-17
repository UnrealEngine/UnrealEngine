// Copyright Epic Games, Inc. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NavLogTestFlags.h"
#include "NavLogSymbolication.h"
#include "NavLogTypes.h"
#include "HAL/PlatformStackWalk.h"

// Capturing real addresses here and resolving them must yield at least one named frame,
// and must be idempotent (second call does not duplicate).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogSymbolicateTest,
	"SlateNav.Symbolication.ResolvesNames", NavLogTest::Flags)

bool FNavLogSymbolicateTest::RunTest(const FString&)
{
	FNavLogRecord R;
	uint64 Addrs[16] = {0};
	const uint32 Depth = FPlatformStackWalk::CaptureStackBackTrace(Addrs, 16);
	TestTrue(TEXT("Captured some frames"), Depth > 0);
	for (uint32 i = 0; i < Depth; ++i) { if (Addrs[i]) { R.CallstackAddrs.Add(Addrs[i]); } }

	NavLogSymbolication::SymbolicateInPlace(R);
	TestTrue(TEXT("Produced at least one name"), R.Callstack.Num() > 0);

	const int32 First = R.Callstack.Num();
	NavLogSymbolication::SymbolicateInPlace(R); // idempotent
	TestEqual(TEXT("Idempotent"), R.Callstack.Num(), First);
	return true;
}

// Empty address list must yield empty names and not crash.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogSymbolicateEmptyTest,
	"SlateNav.Symbolication.EmptyIsSafe", NavLogTest::Flags)

bool FNavLogSymbolicateEmptyTest::RunTest(const FString&)
{
	FNavLogRecord R;
	NavLogSymbolication::SymbolicateInPlace(R);
	TestEqual(TEXT("No names from no addresses"), R.Callstack.Num(), 0);
	return true;
}
#endif
