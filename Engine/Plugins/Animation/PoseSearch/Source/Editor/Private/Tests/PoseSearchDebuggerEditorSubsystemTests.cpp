// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include <limits>

#include "Editor.h"
#include "IRewindDebugger.h"
#include "PoseSearchDebuggerEditorSubsystem.h"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace UE::PoseSearch::DebuggerEditorSubsystemTests
{

static UPoseSearchDebuggerEditorSubsystem* GetSubsystem(FAutomationTestBase& Test)
{
	UPoseSearchDebuggerEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UPoseSearchDebuggerEditorSubsystem>() : nullptr;
	Test.TestNotNull(TEXT("UPoseSearchDebuggerEditorSubsystem"), Subsystem);
	return Subsystem;
}

static bool IsRewindDebuggerSessionActive()
{
	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	return RewindDebugger && RewindDebugger->GetAnalysisSession();
}

} // namespace UE::PoseSearch::DebuggerEditorSubsystemTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchDebuggerEditorSubsystemNoSessionTest, "Animation.PoseSearch.Debugger.EditorSubsystem.NoSession.RaisesNotFound", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchDebuggerEditorSubsystemNoSessionTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch::DebuggerEditorSubsystemTests;

	const UPoseSearchDebuggerEditorSubsystem* Subsystem = GetSubsystem(*this);
	if (!Subsystem)
	{
		return false;
	}

	if (IsRewindDebuggerSessionActive())
	{
		AddInfo(TEXT("Skipped: a Rewind Debugger session is active, and this test needs none."));
		return true;
	}

	AddExpectedErrorPlain(TEXT("[NotFound:Session]"), EAutomationExpectedErrorFlags::Contains, 5);

	TestTrue(TEXT("ListPoseSearchObjects returns nothing"), Subsystem->ListPoseSearchObjects().IsEmpty());
	TestTrue(TEXT("GetSearchResults returns nothing"), Subsystem->GetSearchResults(1).IsEmpty());
	TestEqual(TEXT("GetSearchResult returns a default result"), Subsystem->GetSearchResult(1, 1).SearchId, static_cast<int32>(INDEX_NONE));
	TestTrue(TEXT("GetSearchCandidates returns nothing"), Subsystem->GetSearchCandidates(1, 1).IsEmpty());
	TestTrue(TEXT("GetPoseHistory returns nothing"), Subsystem->GetPoseHistory(1, 1).IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchDebuggerEditorSubsystemGetSearchResultsArgumentsTest, "Animation.PoseSearch.Debugger.EditorSubsystem.GetSearchResults.InvalidArgumentsRaise", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchDebuggerEditorSubsystemGetSearchResultsArgumentsTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch::DebuggerEditorSubsystemTests;

	const UPoseSearchDebuggerEditorSubsystem* Subsystem = GetSubsystem(*this);
	if (!Subsystem)
	{
		return false;
	}

	AddExpectedErrorPlain(TEXT("[InvalidArgument:StartTime]"), EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("A NaN StartTime returns nothing"), Subsystem->GetSearchResults(1, -1, std::numeric_limits<double>::quiet_NaN()).IsEmpty());

	AddExpectedErrorPlain(TEXT("[InvalidArgument:EndTime]"), EAutomationExpectedErrorFlags::Contains, 2);
	TestTrue(TEXT("An infinite EndTime returns nothing"), Subsystem->GetSearchResults(1, -1, -1.0, std::numeric_limits<double>::infinity()).IsEmpty());
	TestTrue(TEXT("An EndTime before StartTime returns nothing"), Subsystem->GetSearchResults(1, -1, 2.0, 1.0).IsEmpty());

	AddExpectedErrorPlain(TEXT("[InvalidArgument:MinBestCost]"), EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("A NaN MinBestCost returns nothing"), Subsystem->GetSearchResults(1, -1, -1.0, -1.0, std::numeric_limits<float>::quiet_NaN()).IsEmpty());

	AddExpectedErrorPlain(TEXT("[InvalidArgument:MaxBestCost]"), EAutomationExpectedErrorFlags::Contains, 2);
	TestTrue(TEXT("A NaN MaxBestCost returns nothing"), Subsystem->GetSearchResults(1, -1, -1.0, -1.0, -MAX_flt, std::numeric_limits<float>::quiet_NaN()).IsEmpty());
	TestTrue(TEXT("A MaxBestCost below MinBestCost returns nothing"), Subsystem->GetSearchResults(1, -1, -1.0, -1.0, 2.f, 1.f).IsEmpty());

	AddExpectedErrorPlain(TEXT("[InvalidArgument:MaxResults]"), EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("A MaxResults of zero returns nothing"), Subsystem->GetSearchResults(1, -1, -1.0, -1.0, -MAX_flt, MAX_flt, 0).IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchDebuggerEditorSubsystemGetSearchResultArgumentsTest, "Animation.PoseSearch.Debugger.EditorSubsystem.GetSearchResult.InvalidArgumentsRaise", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchDebuggerEditorSubsystemGetSearchResultArgumentsTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch::DebuggerEditorSubsystemTests;

	const UPoseSearchDebuggerEditorSubsystem* Subsystem = GetSubsystem(*this);
	if (!Subsystem)
	{
		return false;
	}

	AddExpectedErrorPlain(TEXT("[InvalidArgument:SearchId]"), EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("A SearchId of -1 returns a default result"), Subsystem->GetSearchResult(1, -1).SearchId, static_cast<int32>(INDEX_NONE));

	AddExpectedErrorPlain(TEXT("[InvalidArgument:Time]"), EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("A NaN Time returns a default result"), Subsystem->GetSearchResult(1, 1, std::numeric_limits<double>::quiet_NaN()).SearchId, static_cast<int32>(INDEX_NONE));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchDebuggerEditorSubsystemGetSearchCandidatesArgumentsTest, "Animation.PoseSearch.Debugger.EditorSubsystem.GetSearchCandidates.InvalidArgumentsRaise", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchDebuggerEditorSubsystemGetSearchCandidatesArgumentsTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch::DebuggerEditorSubsystemTests;

	const UPoseSearchDebuggerEditorSubsystem* Subsystem = GetSubsystem(*this);
	if (!Subsystem)
	{
		return false;
	}

	AddExpectedErrorPlain(TEXT("[InvalidArgument:SearchId]"), EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("A SearchId of -1 returns nothing"), Subsystem->GetSearchCandidates(1, -1).IsEmpty());

	AddExpectedErrorPlain(TEXT("[InvalidArgument:Time]"), EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("A NaN Time returns nothing"), Subsystem->GetSearchCandidates(1, 1, std::numeric_limits<double>::quiet_NaN()).IsEmpty());

	AddExpectedErrorPlain(TEXT("[InvalidArgument:MaxCandidates]"), EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("A negative MaxCandidates returns nothing"), Subsystem->GetSearchCandidates(1, 1, -1.0, -1).IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchDebuggerEditorSubsystemGetPoseHistoryArgumentsTest, "Animation.PoseSearch.Debugger.EditorSubsystem.GetPoseHistory.InvalidArgumentsRaise", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchDebuggerEditorSubsystemGetPoseHistoryArgumentsTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch::DebuggerEditorSubsystemTests;

	const UPoseSearchDebuggerEditorSubsystem* Subsystem = GetSubsystem(*this);
	if (!Subsystem)
	{
		return false;
	}

	AddExpectedErrorPlain(TEXT("[InvalidArgument:SearchId]"), EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("A SearchId of -1 returns nothing"), Subsystem->GetPoseHistory(1, -1).IsEmpty());

	AddExpectedErrorPlain(TEXT("[InvalidArgument:Time]"), EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("A NaN Time returns nothing"), Subsystem->GetPoseHistory(1, 1, std::numeric_limits<double>::quiet_NaN()).IsEmpty());

	AddExpectedErrorPlain(TEXT("[InvalidArgument:MaxEntries]"), EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("A negative MaxEntries returns nothing"), Subsystem->GetPoseHistory(1, 1, -1.0, NAME_None, -1).IsEmpty());

	return true;
}

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
