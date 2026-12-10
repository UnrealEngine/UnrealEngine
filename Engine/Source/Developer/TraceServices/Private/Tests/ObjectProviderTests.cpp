// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnalysisServicePrivate.h"
#include "Common/ProviderLock.h"
#include "Misc/AutomationTest.h"
#include "Model/ObjectProviderPrivate.h"
#include "TraceServices/Model/ObjectProvider.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Insights::Automation
{
FString GetTraceServicesUnitTestBaseName();
}

namespace TraceServices
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// Object snapshots: inclusive sizes and traced totals
//
// The tests below build snapshots through the editable object provider, as the object analyzer does, and check the
// inclusive sizes computed when a snapshot ends, the traced totals and their comparison with the inclusive sizes.
////////////////////////////////////////////////////////////////////////////////////////////////////

namespace ObjectProviderTestHelpers
{
	constexpr uint32 NoOuter = FObjectSnapshot::InvalidObjectId;

	// Ids 0-4 are the classes and id 5 the package FObjectSnapshot::Validate looks for, so a test snapshot validates without errors.
	constexpr uint32 ScriptPackageId = 5;
	// Validate takes an object of class 0 for a UClass.
	constexpr uint32 TestClassId = 3;

	struct FTestObject
	{
		uint32 Id = 0;
		uint32 OuterId = NoOuter;
		uint32 ClassId = TestClassId;
		uint64 SystemMemoryBytes = 0;
		uint64 VideoMemoryBytes = 0;
		bool bIsPackage = false;
	};

	struct FObjectProviderTestSession
	{
		FObjectProviderTestSession()
			: Session(0, TEXT("ObjectProviderTest"), TUniquePtr<UE::Trace::IInDataStream>())
			, Provider(Session)
		{
		}

		/** Begins a snapshot that holds the objects Validate expects, then the given objects. */
		IObjectEditableSnapshot* BeginSnapshot(TConstArrayView<FTestObject> TestObjects)
		{
			FProviderEditScopeLock _(Provider);
			IObjectEditableSnapshot* Snapshot = Provider.BeginSnapshot(0.0);

			const TCHAR* const ClassNames[] = { TEXT("Class"), TEXT("Function"), TEXT("Struct"), TEXT("Field"), TEXT("Package") };
			for (uint32 ClassId = 0; ClassId < UE_ARRAY_COUNT(ClassNames); ++ClassId)
			{
				FObjectInfo* Class = Provider.AddObject(ClassId, 0, ScriptPackageId, 0, ClassNames[ClassId]);
				Class->FlagsEx = EObjectInfoFlags::IsClass | EObjectInfoFlags::IsStruct | EObjectInfoFlags::IsField;
			}
			FObjectInfo* ScriptPackage = Provider.AddObject(ScriptPackageId, 4, NoOuter, 0, TEXT("/Script/CoreUObject"));
			ScriptPackage->FlagsEx = EObjectInfoFlags::IsPackage;

			for (const FTestObject& TestObject : TestObjects)
			{
				FObjectInfo* Object = Provider.AddObject(TestObject.Id, TestObject.ClassId, TestObject.OuterId, 0, TEXT("TestObject"));
				Object->SystemMemoryBytes = TestObject.SystemMemoryBytes;
				Object->VideoMemoryBytes = TestObject.VideoMemoryBytes;
				if (TestObject.bIsPackage)
				{
					Object->FlagsEx = EObjectInfoFlags::IsPackage;
				}
			}
			return Snapshot;
		}

		bool AddTracedTotal(uint32 ObjectId, uint64 SystemMemoryBytes, uint64 VideoMemoryBytes)
		{
			FProviderEditScopeLock _(Provider);
			return Provider.GetCurrentSnapshot()->AddTracedTotalMemorySize(ObjectId, SystemMemoryBytes, VideoMemoryBytes);
		}

		const IObjectSnapshot* EndSnapshot()
		{
			FProviderEditScopeLock _(Provider);
			return Provider.EndSnapshot(1.0);
		}

		FAnalysisSession Session;
		FObjectProvider Provider; // destroyed before the session
	};

	static void TestTotals(FAutomationTestBase& Test, const IObjectSnapshot& Snapshot, uint32 ObjectId, uint64 ExpectedSystemMemoryBytes, uint64 ExpectedVideoMemoryBytes)
	{
		const FObjectInfo* Object = Snapshot.GetObject(ObjectId);
		if (!Test.TestNotNull(*FString::Printf(TEXT("object %u is in the snapshot"), ObjectId), Object))
		{
			return;
		}
		Test.TestEqual(*FString::Printf(TEXT("object %u inclusive system memory"), ObjectId), int64(Object->TotalSystemMemoryBytes), int64(ExpectedSystemMemoryBytes));
		Test.TestEqual(*FString::Printf(TEXT("object %u inclusive video memory"), ObjectId), int64(Object->TotalVideoMemoryBytes), int64(ExpectedVideoMemoryBytes));
	}

	static bool IsOuterMissing(const IObjectSnapshot& Snapshot, uint32 ObjectId)
	{
		const FObjectInfo* Object = Snapshot.GetObject(ObjectId);
		return Object && EnumHasAnyFlags(Object->FlagsEx, EObjectInfoFlags::IsOuterMissing);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Roll-up: an object's inclusive size is its exclusive size plus the inclusive sizes of the objects outered to it, whatever
// the order of their ids. Packages are roots, and the roots add up to the snapshot's exclusive sums.
////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectProviderRollUpTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("ObjectProvider.RollUp"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FObjectProviderRollUpTest::RunTest(const FString& Parameters)
{
	using namespace ObjectProviderTestHelpers;

	const FTestObject TestObjects[] =
	{
		{ .Id = 7, .OuterId = 8, .SystemMemoryBytes = 20 },                          // sub-object, id below its outer's
		{ .Id = 8, .OuterId = 20, .SystemMemoryBytes = 10, .VideoMemoryBytes = 100 }, // top-level object
		{ .Id = 9, .OuterId = 8, .SystemMemoryBytes = 3 },                           // sibling of 7
		{ .Id = 20, .SystemMemoryBytes = 1, .bIsPackage = true },                   // package
		{ .Id = 30, .OuterId = 7, .SystemMemoryBytes = 5, .VideoMemoryBytes = 7 },   // inner of 7, id above its outer's
	};

	FObjectProviderTestSession TestSession;
	TestSession.BeginSnapshot(TestObjects);
	const IObjectSnapshot* Snapshot = TestSession.EndSnapshot();
	if (!TestNotNull(TEXT("The snapshot ends"), Snapshot))
	{
		return false;
	}

	TestTrue(TEXT("Inclusive sizes are available"), Snapshot->HasTotalMemorySizes());
	TestFalse(TEXT("No traced totals"), Snapshot->HasTracedTotalMemorySizes());
	TestTotals(*this, *Snapshot, 30, 5, 7);
	TestTotals(*this, *Snapshot, 7, 25, 7);
	TestTotals(*this, *Snapshot, 9, 3, 0);
	TestTotals(*this, *Snapshot, 8, 38, 107);
	TestTotals(*this, *Snapshot, 20, 39, 107);
	TestEqual(TEXT("No object misses its outer"), int64(Snapshot->GetOuterMissingObjectCount()), int64(0));

	const FObjectInfo* Package = Snapshot->GetObject(20);
	const FObjectInfo* ScriptPackage = Snapshot->GetObject(ScriptPackageId);
	if (TestNotNull(TEXT("The package is in the snapshot"), Package) && TestNotNull(TEXT("The script package is in the snapshot"), ScriptPackage))
	{
		TestEqual(TEXT("The roots add up to the exclusive system sum"), int64(Package->TotalSystemMemoryBytes + ScriptPackage->TotalSystemMemoryBytes), int64(Snapshot->GetSystemMemoryBytesSum()));
		TestEqual(TEXT("The roots add up to the exclusive video sum"), int64(Package->TotalVideoMemoryBytes + ScriptPackage->TotalVideoMemoryBytes), int64(Snapshot->GetVideoMemoryBytesSum()));
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// An object whose outer is not in the snapshot (the walk skips garbage objects) is a root, flagged and counted, and the
// objects outered to it add to it as to any other object.
////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectProviderOuterMissingTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("ObjectProvider.OuterMissing"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FObjectProviderOuterMissingTest::RunTest(const FString& Parameters)
{
	using namespace ObjectProviderTestHelpers;

	const FTestObject TestObjects[] =
	{
		{ .Id = 10, .OuterId = 15, .SystemMemoryBytes = 50, .VideoMemoryBytes = 5 }, // outer 15 not in the snapshot
		{ .Id = 11, .OuterId = 10, .SystemMemoryBytes = 7 },                         // inner of the outer-missing object
		{ .Id = 12, .OuterId = 20, .SystemMemoryBytes = 2 },
		{ .Id = 20, .SystemMemoryBytes = 1, .bIsPackage = true },
	};

	FObjectProviderTestSession TestSession;
	TestSession.BeginSnapshot(TestObjects);
	const IObjectSnapshot* Snapshot = TestSession.EndSnapshot();
	if (!TestNotNull(TEXT("The snapshot ends"), Snapshot))
	{
		return false;
	}

	TestTrue(TEXT("The object whose outer is missing is flagged"), IsOuterMissing(*Snapshot, 10));
	TestFalse(TEXT("Its inner is not flagged"), IsOuterMissing(*Snapshot, 11));
	TestFalse(TEXT("A package is not flagged"), IsOuterMissing(*Snapshot, 20));
	TestTotals(*this, *Snapshot, 10, 57, 5);
	TestTotals(*this, *Snapshot, 11, 7, 0);
	TestTotals(*this, *Snapshot, 20, 3, 0);
	TestEqual(TEXT("One object misses its outer"), int64(Snapshot->GetOuterMissingObjectCount()), int64(1));
	TestEqual(TEXT("Outer-missing system memory, its inner included"), int64(Snapshot->GetOuterMissingSystemMemoryBytes()), int64(57));
	TestEqual(TEXT("Outer-missing video memory"), int64(Snapshot->GetOuterMissingVideoMemoryBytes()), int64(5));

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// An outer chain that loops (only a corrupt trace has one) ends the roll-up with an error; its objects become roots.
////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectProviderCycleTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("ObjectProvider.Cycle"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FObjectProviderCycleTest::RunTest(const FString& Parameters)
{
	using namespace ObjectProviderTestHelpers;

	const FTestObject TestObjects[] =
	{
		{ .Id = 10, .OuterId = 11, .SystemMemoryBytes = 3 },
		{ .Id = 11, .OuterId = 10, .SystemMemoryBytes = 4 },
		{ .Id = 12, .OuterId = 10, .SystemMemoryBytes = 5 },
	};

	AddExpectedMessage(TEXT("outer chain that loops"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1, false);

	FObjectProviderTestSession TestSession;
	TestSession.BeginSnapshot(TestObjects);
	const IObjectSnapshot* Snapshot = TestSession.EndSnapshot();
	if (!TestNotNull(TEXT("The snapshot ends"), Snapshot))
	{
		return false;
	}

	TestTrue(TEXT("Object 10 of the loop is a root"), IsOuterMissing(*Snapshot, 10));
	TestTrue(TEXT("Object 11 of the loop is a root"), IsOuterMissing(*Snapshot, 11));
	TestFalse(TEXT("The inner of the loop is not"), IsOuterMissing(*Snapshot, 12));
	TestTotals(*this, *Snapshot, 10, 8, 0);
	TestTotals(*this, *Snapshot, 11, 4, 0);
	TestEqual(TEXT("Both objects of the loop are counted"), int64(Snapshot->GetOuterMissingObjectCount()), int64(2));

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Traced totals are kept apart from the inclusive sizes, in ascending id order; one out of order, or for an id with no
// object, is dropped.
////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectProviderTracedTotalsTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("ObjectProvider.TracedTotals"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FObjectProviderTracedTotalsTest::RunTest(const FString& Parameters)
{
	using namespace ObjectProviderTestHelpers;

	const FTestObject TestObjects[] =
	{
		{ .Id = 10, .OuterId = 20, .SystemMemoryBytes = 10 },
		{ .Id = 11, .OuterId = 10, .SystemMemoryBytes = 30 },
		{ .Id = 20, .bIsPackage = true },
	};

	FObjectProviderTestSession TestSession;
	TestSession.BeginSnapshot(TestObjects);
	TestTrue(TEXT("A total is stored"), TestSession.AddTracedTotal(10, 100, 1));
	TestTrue(TEXT("A total with a higher id is stored"), TestSession.AddTracedTotal(11, 40, 0));
	TestFalse(TEXT("A total with a lower id is dropped"), TestSession.AddTracedTotal(10, 200, 0));
	TestFalse(TEXT("A total for the same id is dropped"), TestSession.AddTracedTotal(11, 200, 0));
	TestFalse(TEXT("A total for an id with no object is dropped"), TestSession.AddTracedTotal(99, 200, 0));
	const IObjectSnapshot* Snapshot = TestSession.EndSnapshot();
	if (!TestNotNull(TEXT("The snapshot ends"), Snapshot))
	{
		return false;
	}

	TestTrue(TEXT("Inclusive sizes are available"), Snapshot->HasTotalMemorySizes());
	TestTrue(TEXT("Traced totals are available"), Snapshot->HasTracedTotalMemorySizes());
	const TConstArrayView<FObjectTracedTotal> TracedTotals = Snapshot->GetTracedTotalMemorySizes();
	if (TestEqual(TEXT("Two traced totals"), TracedTotals.Num(), 2))
	{
		TestEqual(TEXT("First traced total's object"), int64(TracedTotals[0].ObjectId), int64(10));
		TestEqual(TEXT("First traced total's system memory"), int64(TracedTotals[0].SystemMemoryBytes), int64(100));
		TestEqual(TEXT("First traced total's video memory"), int64(TracedTotals[0].VideoMemoryBytes), int64(1));
		TestEqual(TEXT("Second traced total's object"), int64(TracedTotals[1].ObjectId), int64(11));
		TestEqual(TEXT("Second traced total's system memory"), int64(TracedTotals[1].SystemMemoryBytes), int64(40));
	}
	TestTotals(*this, *Snapshot, 10, 40, 0);
	TestTotals(*this, *Snapshot, 11, 30, 0);

	return true;
}

} // namespace TraceServices

#endif // WITH_DEV_AUTOMATION_TESTS
