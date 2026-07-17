// Copyright Epic Games, Inc. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NavLogTestFlags.h"
#include "NavLogCompactPath.h"
#include "NavLogTypes.h"

static FNavLogWidgetRef Node(const TCHAR* Cls, const TCHAR* Dbg)
{
	FNavLogWidgetRef R; R.ClassName = Cls; R.DebugName = Dbg; return R;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogCompactPathTest,
	"SlateNav.CompactPath.KeepsNamedDropsAnonymous", NavLogTest::Flags)

bool FNavLogCompactPathTest::RunTest(const FString&)
{
	TArray<FNavLogWidgetRef> Full;
	Full.Add(Node(TEXT("SOverlay"),  TEXT("SOverlay [SWindow.cpp(607)]")));      // anonymous
	Full.Add(Node(TEXT("SObjectWidget"), TEXT("AthenaFrontend [AthenaFrontend_C_0]"))); // named
	Full.Add(Node(TEXT("SBox"),      TEXT("SBox [SGameLayerManager.cpp(114)]"))); // anonymous
	Full.Add(Node(TEXT("SButton"),   TEXT("WBP_X [FocusButton]")));               // named leaf

	TArray<FNavLogWidgetRef> Out;
	NavLogCompactPath::BuildCompactPath(Full, Out);
	TestEqual(TEXT("Kept named + leaf, dropped 2 anonymous"), Out.Num(), 2);
	TestEqual(TEXT("First kept is the named frontend"), Out[0].DebugName, FString(TEXT("AthenaFrontend [AthenaFrontend_C_0]")));
	TestEqual(TEXT("Leaf preserved"), Out.Last().DebugName, FString(TEXT("WBP_X [FocusButton]")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogCompactPathLeafAlwaysKeptTest,
	"SlateNav.CompactPath.AllAnonymousKeepsLeaf", NavLogTest::Flags)

bool FNavLogCompactPathLeafAlwaysKeptTest::RunTest(const FString&)
{
	TArray<FNavLogWidgetRef> Full;
	Full.Add(Node(TEXT("SOverlay"), TEXT("SOverlay [A.cpp(1)]")));
	Full.Add(Node(TEXT("SBox"),     TEXT("SBox [B.cpp(2)]")));
	TArray<FNavLogWidgetRef> Out;
	NavLogCompactPath::BuildCompactPath(Full, Out);
	TestEqual(TEXT("All anonymous -> only leaf kept"), Out.Num(), 1);
	TestEqual(TEXT("Leaf is last node"), Out[0].DebugName, FString(TEXT("SBox [B.cpp(2)]")));
	return true;
}
#endif
