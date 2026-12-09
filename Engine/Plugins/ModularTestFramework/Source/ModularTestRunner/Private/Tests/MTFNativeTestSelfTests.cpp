// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFNativeTestSelfTests.h"

#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FeedbackContext.h"
#include "Misc/ScopeExit.h"
#include "ModularNativeTestHost.h"
#include "ModularSuiteLifecycleTest.h"
#include "ModularTestExecutor.h"
#include "ModularTestRegistry.h"
#include "ModularTestPluginTag.h"
#include "ModularTestRunner.h"
#include "ModularTestScheduler.h"
#include "MTFAutomationTest.h"
#include "MTFNativeTestIndex.h"
#include "MTFScopedSuspendErrorCapture.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFNativeTestSelfTests)

// Without the automation worker the engine macros declare no test instances, and nothing could host a row anyway.
#if WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER

// Dogfood: tests declared with the MTF_ macros, which a run of this plugin dispatches as hosted rows under their own paths.

MTF_IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMTFNativeDogfoodSimpleTest, "MTFDogfood.Native.Simple", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMTFNativeDogfoodSimpleTest::RunTest(const FString& Parameters)
{
	return TestTrue(TEXT("Ran"), true);
}

MTF_BEGIN_DEFINE_SPEC(FMTFNativeDogfoodSpec, "MTFDogfood.Native.Spec", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
MTF_END_DEFINE_SPEC(FMTFNativeDogfoodSpec)

void FMTFNativeDogfoodSpec::Define()
{
	Describe(TEXT("Group"), [this]()
	{
		It(TEXT("Passes"), [this]()
		{
			TestTrue(TEXT("Ran"), true);
		});
	});
}

namespace UE::MTF::Tests::NativeDogfood
{
	int32 HooksBeforeAllCount = 0;
	int32 HooksAfterAllCount = 0;
}

MTF_BEGIN_DEFINE_SPEC(FMTFNativeDogfoodHooksSpec, "MTFDogfood.Native.Hooks", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
MTF_END_DEFINE_SPEC(FMTFNativeDogfoodHooksSpec)

void FMTFNativeDogfoodHooksSpec::Define()
{
	Describe(TEXT("Group"), [this]()
	{
		BeforeAll([this]()
		{
			// The counters outlive the run, so this pass starts them rather than adding to whatever a previous pass left.
			UE::MTF::Tests::NativeDogfood::HooksBeforeAllCount = 0;
			UE::MTF::Tests::NativeDogfood::HooksAfterAllCount = 0;

			++UE::MTF::Tests::NativeDogfood::HooksBeforeAllCount;
		});

		It(TEXT("First"), [this]()
		{
			TestEqual(TEXT("BeforeAll ran once before the first It"), UE::MTF::Tests::NativeDogfood::HooksBeforeAllCount, 1);
		});

		It(TEXT("Second"), [this]()
		{
			TestEqual(TEXT("BeforeAll did not run again for the second It"), UE::MTF::Tests::NativeDogfood::HooksBeforeAllCount, 1);
		});

		AfterAll([this]()
		{
			++UE::MTF::Tests::NativeDogfood::HooksAfterAllCount;
		});
	});
}

// Dispatch is path-sorted ("Hooks." before "HooksO"), and the worker fires the leaving-section events before it dispatches this.
MTF_IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMTFNativeDogfoodHooksObserverTest, "MTFDogfood.Native.HooksObserverByPathOrder", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMTFNativeDogfoodHooksObserverTest::RunTest(const FString& Parameters)
{
	// A plain engine run can select this test without the hooks spec; then there is nothing to observe.
	if (UE::MTF::Tests::NativeDogfood::HooksBeforeAllCount == 0 && UE::MTF::Tests::NativeDogfood::HooksAfterAllCount == 0)
	{
		AddInfo(TEXT("MTFDogfood.Native.Hooks did not run before this test."));
		return true;
	}

	TestEqual(TEXT("BeforeAll ran once for the hosted spec"), UE::MTF::Tests::NativeDogfood::HooksBeforeAllCount, 1);
	TestEqual(TEXT("AfterAll ran once for the hosted spec"), UE::MTF::Tests::NativeDogfood::HooksAfterAllCount, 1);

	// A second pass (RunCount) must start from zero.
	UE::MTF::Tests::NativeDogfood::HooksBeforeAllCount = 0;
	UE::MTF::Tests::NativeDogfood::HooksAfterAllCount = 0;

	return true;
}

namespace UE::MTF::Tests::NativeDogfood
{
	const TCHAR* const RefusedRowPath = TEXT("MTFDogfood.Native.RefusedRow.2Refused");

	bool bRefuseRow = false;
	bool bRowWasRefused = false;
	int32 RefusedRowStartCount = 0;
	int32 RefusedRowEndCount = 0;
	FDelegateHandle RefusedRowStartHandle;
	FDelegateHandle RefusedRowEndHandle;

	void StopObservingRefusedRow()
	{
		FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
		Framework.OnTestStartEvent.Remove(RefusedRowStartHandle);
		Framework.OnTestEndEvent.Remove(RefusedRowEndHandle);
		RefusedRowStartHandle.Reset();
		RefusedRowEndHandle.Reset();

		bRefuseRow = false;
		bRowWasRefused = false;
	}

	/** Refuses its environment while armed, so a run reaches its row without the engine ever beginning it. */
	class FRefusingTestBase : public FAutomationTestBase
	{
	public:
		FRefusingTestBase(const FString& InName, const bool bInComplexTask)
			: FAutomationTestBase(InName, bInComplexTask)
		{
		}

		virtual bool CanRunInEnvironment(const FString& TestParams, FString* OutReason, bool* OutWarn) const override
		{
			if (!bRefuseRow)
			{
				return true;
			}

			bRowWasRefused = true;

			if (OutReason != nullptr)
			{
				*OutReason = TEXT("Refused on purpose by MTFDogfood.Native.RefusedRow.1Arm");
			}

			return false;
		}
	};
}

// Dispatch is path-sorted, so the arm, the refused row and the observer run in that order.
MTF_IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMTFNativeDogfoodRefusedRowArmTest, "MTFDogfood.Native.RefusedRow.1Arm", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMTFNativeDogfoodRefusedRowArmTest::RunTest(const FString& Parameters)
{
	using namespace UE::MTF::Tests::NativeDogfood;

	StopObservingRefusedRow();
	RefusedRowStartCount = 0;
	RefusedRowEndCount = 0;

	FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
	RefusedRowStartHandle = Framework.OnTestStartEvent.AddLambda([](FAutomationTestBase* StartedTest)
	{
		if (StartedTest != nullptr && StartedTest->GetTestFullName() == RefusedRowPath)
		{
			++RefusedRowStartCount;
		}
	});
	RefusedRowEndHandle = Framework.OnTestEndEvent.AddLambda([](FAutomationTestBase* EndedTest)
	{
		if (EndedTest != nullptr && EndedTest->GetTestFullName() == RefusedRowPath)
		{
			++RefusedRowEndCount;
		}
	});

	bRefuseRow = true;

	return true;
}

MTF_IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FMTFNativeDogfoodRefusedRowTest, UE::MTF::Tests::NativeDogfood::FRefusingTestBase, "MTFDogfood.Native.RefusedRow.2Refused", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMTFNativeDogfoodRefusedRowTest::RunTest(const FString& Parameters)
{
	return true;
}

MTF_IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMTFNativeDogfoodRefusedRowObserverTest, "MTFDogfood.Native.RefusedRow.3Observer", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMTFNativeDogfoodRefusedRowObserverTest::RunTest(const FString& Parameters)
{
	using namespace UE::MTF::Tests::NativeDogfood;

	const bool bArmed = RefusedRowStartHandle.IsValid();
	const bool bRefused = bRowWasRefused;
	const bool bRunOwnsRow = FAutomationTestFramework::Get().FindExecutorFor(RefusedRowPath).IsValid();
	const int32 StartCount = RefusedRowStartCount;
	const int32 EndCount = RefusedRowEndCount;

	StopObservingRefusedRow();

	// A plain engine run refuses the row itself, and a run selecting part of the trio never armed it or never registered the row.
	if (!bArmed || !bRunOwnsRow)
	{
		AddInfo(TEXT("MTFDogfood.Native.RefusedRow.2Refused was not dispatched as a hosted row before this test."));
		return true;
	}

	// A run filters its rows at registration, so a row it owns was dispatched and its environment check had to refuse it.
	TestTrue(TEXT("The hosted row was refused by its environment check"), bRefused);

	// The engine never began the row, so its listeners can learn of it only from the executor's own pair.
	TestEqual(TEXT("Listeners saw the refused row start once"), StartCount, 1);
	TestEqual(TEXT("Listeners saw the refused row end once"), EndCount, 1);

	return true;
}

MTF_IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMTFNativeDogfoodTaggedTest, "MTFDogfood.Native.Tagged", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter, "[MTFNativeTagProbe]")

bool FMTFNativeDogfoodTaggedTest::RunTest(const FString& Parameters)
{
	return true;
}

// The engine judges a hosted test, so its expected-error rule absorbs this line through the whole executor path.
MTF_IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMTFNativeDogfoodExpectedLogErrorTest, "MTFDogfood.Native.ExpectedLogError", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMTFNativeDogfoodExpectedLogErrorTest::RunTest(const FString& Parameters)
{
	AddExpectedError(TEXT("MTFDogfoodExpectedLogError"), EAutomationExpectedErrorFlags::Contains, 1);
	UE_LOGF(LogTemp, Error, "MTFDogfoodExpectedLogError: logged on purpose");

	return true;
}

namespace UE::MTF::Tests::NativeHostFixtures
{
	const FName RunnerModule("ModularTestRunner");

	bool bCommandRan = false;
	bool bSawItselfCurrent = false;

	/** A throwaway engine test for Its that need one of their own; it is in the engine's list only while it lives. */
	class FProbeTest : public FAutomationTestBase
	{
	public:
		explicit FProbeTest(const TCHAR* InName, uint32 InRequiredDeviceNum = 1, EAutomationTestFlags InFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
			: FAutomationTestBase(InName, false)
			, RequiredDeviceNum(InRequiredDeviceNum)
			, Flags(InFlags)
		{
		}

		virtual ~FProbeTest() override
		{
			FAutomationTestFramework::Get().UnregisterAutomationTest(TestName);
		}

		virtual EAutomationTestFlags GetTestFlags() const override
		{
			return Flags;
		}

		virtual FString GetBeautifiedTestName() const override
		{
			return FString::Printf(TEXT("MTFProbe.%ls"), *TestName);
		}

		virtual uint32 GetRequiredDeviceNum() const override
		{
			return RequiredDeviceNum;
		}

	protected:
		virtual void GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const override
		{
			OutBeautifiedNames.Add(GetBeautifiedTestName());
			OutTestCommands.Add(FString());
		}

		virtual bool RunTest(const FString& Parameters) override
		{
			return true;
		}

	private:
		uint32 RequiredDeviceNum = 1;
		EAutomationTestFlags Flags = EAutomationTestFlags::None;
	};

	/** A probe that records one error at a fixed location; a captured callstack frame would differ by build and could be missing. */
	class FLocatedErrorProbeTest : public FProbeTest
	{
	public:
		using FProbeTest::FProbeTest;

	protected:
		virtual bool RunTest(const FString& Parameters) override
		{
			const FAutomationEvent LocatedEvent(EAutomationEventType::Error, TEXT("MTFProbeLocatedError\nSecondLine"), TEXT("MTFProbeContext"));

			FAutomationExecutionEntry LocatedEntry(LocatedEvent, TEXT("MTFProbeFile.cpp"), 4242);
			LocatedEntry.Timestamp = FDateTime(2001, 2, 3);

			ExecutionInfo.AddEntry(LocatedEntry);

			return true;
		}
	};

	/** A probe that returns false without recording an error. */
	class FReturnsFalseProbeTest : public FProbeTest
	{
	public:
		using FProbeTest::FProbeTest;

	protected:
		virtual bool RunTest(const FString& Parameters) override
		{
			return false;
		}
	};

	/** A probe that expects an error exactly once and then records it twice. */
	class FExpectedErrorTwiceProbeTest : public FProbeTest
	{
	public:
		using FProbeTest::FProbeTest;

	protected:
		virtual bool RunTest(const FString& Parameters) override
		{
			AddExpectedError(TEXT("MTFProbeExpected"), EAutomationExpectedErrorFlags::Contains, 1);
			AddError(TEXT("MTFProbeExpected first"));
			AddError(TEXT("MTFProbeExpected second"));

			return true;
		}
	};

	/** A probe that queues a latent command which finishes at once. */
	class FQueuesLatentCommandProbeTest : public FProbeTest
	{
	public:
		using FProbeTest::FProbeTest;

	protected:
		virtual bool RunTest(const FString& Parameters) override
		{
			ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([]()
			{
				bCommandRan = true;
				return true;
			}));

			return true;
		}
	};

	/** A probe that records whether it is the framework's current test while it runs. */
	class FRecordsCurrentTestProbeTest : public FProbeTest
	{
	public:
		using FProbeTest::FProbeTest;

	protected:
		virtual bool RunTest(const FString& Parameters) override
		{
			bSawItselfCurrent = FAutomationTestFramework::Get().GetCurrentTest() == this;

			return true;
		}
	};

	/** A probe that queues a latent command which never finishes. */
	class FNeverFinishesProbeTest : public FProbeTest
	{
	public:
		using FProbeTest::FProbeTest;

	protected:
		virtual bool RunTest(const FString& Parameters) override
		{
			ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([]()
			{
				return false;
			}));

			return true;
		}
	};

	/** A never-finishing probe whose own expectation would absorb the error reported for the commands that never ran. */
	class FExpectsErrorsNeverFinishesProbeTest : public FProbeTest
	{
	public:
		using FProbeTest::FProbeTest;

	protected:
		virtual bool RunTest(const FString& Parameters) override
		{
			AddExpectedError(TEXT("never ran"), EAutomationExpectedErrorFlags::Contains, 0);

			ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([]()
			{
				return false;
			}));

			return true;
		}
	};

	/** A probe that records one telemetry point and one analytics item. */
	class FRecordsTelemetryProbeTest : public FProbeTest
	{
	public:
		using FProbeTest::FProbeTest;

	protected:
		virtual bool RunTest(const FString& Parameters) override
		{
			AddTelemetryData(TEXT("MTFProbeTelemetry"), 42.0, TEXT("MTFProbeContext"));
			AddAnalyticsItem(TEXT("MTFProbeAnalytics"));

			return true;
		}
	};

	/** A two-It spec that is in the engine's list only while it lives. */
	class FSpecProbeTest : public FAutomationSpecBase
	{
	public:
		explicit FSpecProbeTest(const TCHAR* InName)
			: FAutomationSpecBase(InName, false)
		{
		}

		virtual EAutomationTestFlags GetTestFlags() const override
		{
			return EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
		}

		virtual FString GetBeautifiedTestName() const override
		{
			return TEXT("MTFProbe.Spec");
		}

	protected:
		virtual void Define() override
		{
			Describe(TEXT("Group"), [this]()
			{
				It(TEXT("First"), [this]()
				{
					TestTrue(TEXT("Ran"), true);
				});

				It(TEXT("Second"), [this]()
				{
					TestTrue(TEXT("Ran"), true);
				});
			});
		}
	};

	/** A two-row complex test whose environment check refuses one row by its parameter. */
	class FEnvironmentProbeTest : public FAutomationTestBase
	{
	public:
		explicit FEnvironmentProbeTest(const TCHAR* InName)
			: FAutomationTestBase(InName, true)
		{
		}

		virtual ~FEnvironmentProbeTest() override
		{
			FAutomationTestFramework::Get().UnregisterAutomationTest(TestName);
		}

		virtual EAutomationTestFlags GetTestFlags() const override
		{
			return EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
		}

		virtual FString GetBeautifiedTestName() const override
		{
			return TEXT("MTFProbe.Environment");
		}

		virtual uint32 GetRequiredDeviceNum() const override
		{
			return 1;
		}

		virtual bool CanRunInEnvironment(const FString& TestParams, FString* OutReason, bool* OutWarn) const override
		{
			if (TestParams != TEXT("Refused"))
			{
				return true;
			}

			if (OutReason != nullptr)
			{
				*OutReason = TEXT("MTFProbeRefused");
			}

			return false;
		}

	protected:
		virtual void GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const override
		{
			OutBeautifiedNames.Add(TEXT("Allowed"));
			OutTestCommands.Add(TEXT("Allowed"));

			OutBeautifiedNames.Add(TEXT("Refused"));
			OutTestCommands.Add(TEXT("Refused"));
		}

		virtual bool RunTest(const FString& Parameters) override
		{
			return true;
		}
	};

	UModularNativeTestHost* MakeHost(FAutomationTestBase& Test)
	{
		UModularNativeTestHost* Host = NewObject<UModularNativeTestHost>(GetTransientPackage());
		Host->Bind(Test, RunnerModule);

		return Host;
	}

	FString GetOnlyRowPath(UModularNativeTestHost& Host)
	{
		TArray<FString> RowPaths;
		Host.EnumerateRowPaths(RowPaths);

		return RowPaths.IsEmpty() ? FString() : RowPaths[0];
	}

	// MTF's own capture is suspended so the engine alone judges the row, as for a dispatched one.
	void RunOnlyRow(UModularNativeTestHost& Host)
	{
		constexpr int32 MaxPumps = 16;
		[[maybe_unused]] FMTFScopedSuspendErrorCapture Suspend;

		Host.RunRow(GetOnlyRowPath(Host), nullptr);
		for (int32 Pump = 0; Pump < MaxPumps && !Host.IsTestComplete(); ++Pump)
		{
		}

		// A row that did not finish must not stay begun into the next It, where it would only show up as a refusal.
		Host.AbandonRow();
	}

	bool HasErrorContaining(const UModularTest& Test, const TCHAR* Text)
	{
		return Test.GetExecutionInfo().GetEntries().ContainsByPredicate([Text](const FAutomationExecutionEntry& Entry)
		{
			return Entry.Event.Type == EAutomationEventType::Error && Entry.Event.Message.Contains(Text);
		});
	}

	const FAutomationExecutionEntry* FindEntryContaining(const TArray<FAutomationExecutionEntry>& Entries, const TCHAR* Text)
	{
		return Entries.FindByPredicate([Text](const FAutomationExecutionEntry& Entry)
		{
			return Entry.Event.Message.Contains(Text);
		});
	}

	bool HasIndexEntryNamed(const TArray<UE::MTF::FNativeTestEntry>& Entries, const FString& BeautifiedName)
	{
		return Entries.ContainsByPredicate([&BeautifiedName](const UE::MTF::FNativeTestEntry& Entry)
		{
			return Entry.Test != nullptr && Entry.Test->GetBeautifiedTestName() == BeautifiedName && Entry.OwningModule == RunnerModule;
		});
	}

	bool HasNativeTestNamed(const FModularTestRegistration& Registration, const FString& BeautifiedName)
	{
		return Registration.NativeTests.ContainsByPredicate([&BeautifiedName](const FRegisteredNativeTest& Entry)
		{
			return Entry.Test != nullptr && Entry.Test->GetBeautifiedTestName() == BeautifiedName;
		});
	}

	const FAutomationTestInfo* FindListedRow(const TArray<FAutomationTestInfo>& Rows, const FString& Path)
	{
		return Rows.FindByPredicate([&Path](const FAutomationTestInfo& Row)
		{
			return Row.GetFullTestPath() == Path;
		});
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER

#if WITH_TESTS

void UMTFNativeTestIndex_Spec::Define()
{
#if WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER
	using namespace UE::MTF;
	using namespace UE::MTF::Tests::NativeHostFixtures;

	Describe(TEXT("FNativeTestIndex"), [this]()
	{
		It(TEXT("indexes MTF_ simple and spec tests under the declaring module"), [this]()
		{
			const TArray<FNativeTestEntry> Entries = FNativeTestIndex::Get().GetEntriesForModules({ RunnerModule });

			TEST_ASSERT_TRUE(TEXT("The MTF_ simple test is indexed under ModularTestRunner"), HasIndexEntryNamed(Entries, TEXT("MTFDogfood.Native.Simple")));
			TEST_ASSERT_TRUE(TEXT("The MTF_ spec is indexed under ModularTestRunner"), HasIndexEntryNamed(Entries, TEXT("MTFDogfood.Native.Spec")));
		});

		It(TEXT("removes an entry when its registration ends"), [this]()
		{
			FNativeTestIndex& Index = FNativeTestIndex::Get();
			FProbeTest Probe(TEXT("FMTFNativeTestIndexProbeTest"));

			int32 RemovedCount = 0;
			const FDelegateHandle RemovedHandle = Index.OnTestRemoved().AddLambda([&RemovedCount]()
			{
				++RemovedCount;
			});

			{
				const FNativeTestRegistration Registration(Probe, TEXT("ModularTestRunner"));
				TEST_ASSERT_TRUE(TEXT("Indexed while registered"), Index.Contains(Probe));
				TEST_ASSERT_EQUAL_INT(TEXT("Adding notifies nobody"), RemovedCount, 0);
			}

			TEST_ASSERT_FALSE(TEXT("Gone once the registration ends"), Index.Contains(Probe));
			TEST_ASSERT_EQUAL_INT(TEXT("One notification for the removal"), RemovedCount, 1);

			Index.OnTestRemoved().Remove(RemovedHandle);
		});

		It(TEXT("ported tests stay in the engine list"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("The MTF_ simple test is still a registered engine test"), FAutomationTestFramework::Get().ContainsTest(TEXT("FMTFNativeDogfoodSimpleTest")));
		});
	});
#endif
}

void UMTFNativeTestHost_Spec::Define()
{
#if WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER
	using namespace UE::MTF::Tests::NativeHostFixtures;

	Describe(TEXT("UModularNativeTestHost"), [this]()
	{
		It(TEXT("a false return with no error fails the row"), [this]()
		{
			FReturnsFalseProbeTest Probe(TEXT("FMTFNativeHostReturnsFalseProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);
			RunOnlyRow(*Host);

			TEST_ASSERT_TRUE(TEXT("The row failed"), Host->HasErrors());
			TEST_ASSERT_TRUE(TEXT("The failure says the test returned false"), HasErrorContaining(*Host, TEXT("returned false")));
		});

		It(TEXT("an exact-count expected error seen twice fails the row"), [this]()
		{
			FExpectedErrorTwiceProbeTest Probe(TEXT("FMTFNativeHostExpectedErrorTwiceProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);
			RunOnlyRow(*Host);

			TEST_ASSERT_TRUE(TEXT("Two matches for an exactly-once expectation fail the row"), Host->HasErrors());
			TEST_ASSERT_TRUE(TEXT("The failure is the expectation's count"), HasErrorContaining(*Host, TEXT("found 2 time(s)")));
			TEST_ASSERT_FALSE(TEXT("The failure is the engine's verdict, not a refused start"), HasErrorContaining(*Host, TEXT("refused")));
			TEST_ASSERT_FALSE(TEXT("The row ended"), FAutomationTestFramework::Get().IsHostedTestActive());
		});

		It(TEXT("a queued latent command runs before the row ends"), [this]()
		{
			bCommandRan = false;
			FQueuesLatentCommandProbeTest Probe(TEXT("FMTFNativeHostQueuesLatentCommandProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);
			RunOnlyRow(*Host);

			TEST_ASSERT_TRUE(TEXT("The command ran"), bCommandRan);
			TEST_ASSERT_FALSE(TEXT("The row passed"), Host->HasErrors());
		});

		It(TEXT("the dispatched test is the framework's current test"), [this]()
		{
			bSawItselfCurrent = false;
			FRecordsCurrentTestProbeTest Probe(TEXT("FMTFNativeHostRecordsCurrentTestProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);
			RunOnlyRow(*Host);

			TEST_ASSERT_TRUE(TEXT("The probe saw itself as the current test"), bSawItselfCurrent);
			TEST_ASSERT_TRUE(TEXT("No current test once the row ended"), FAutomationTestFramework::Get().GetCurrentTest() == nullptr);
			TEST_ASSERT_FALSE(TEXT("No hosted test once the row ended"), FAutomationTestFramework::Get().IsHostedTestActive());
		});

		It(TEXT("abandoning a running row ends it and restores GWarn"), [this]()
		{
			constexpr int32 MaxPumps = 16;
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			FFeedbackContext* const WarnBefore = GWarn;
			FNeverFinishesProbeTest Probe(TEXT("FMTFNativeHostNeverFinishesProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);

			{
				[[maybe_unused]] FMTFScopedSuspendErrorCapture Suspend;

				// A failed assertion returns early; the row must still end.
				ON_SCOPE_EXIT
				{
					Host->AbandonRow();
				};

				Host->RunRow(GetOnlyRowPath(*Host), nullptr);
				for (int32 Pump = 0; Pump < MaxPumps; ++Pump)
				{
					Host->IsTestComplete();
				}

				TEST_ASSERT_TRUE(TEXT("Still running before the abandon"), Framework.IsHostedTestActive());
			}

			TEST_ASSERT_FALSE(TEXT("The abandon ended the hosted test"), Framework.IsHostedTestActive());
			TEST_ASSERT_TRUE(TEXT("GWarn is restored"), GWarn == WarnBefore);

			Host->AbandonRow();

			TEST_ASSERT_FALSE(TEXT("A second abandon changes nothing"), Framework.IsHostedTestActive());
			TEST_ASSERT_TRUE(TEXT("GWarn is still restored"), GWarn == WarnBefore);
		});

		It(TEXT("a row abandoned with latent commands still queued fails"), [this]()
		{
			constexpr int32 MaxPumps = 4;
			FNeverFinishesProbeTest Probe(TEXT("FMTFNativeHostNeverFinishesProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);

			{
				[[maybe_unused]] FMTFScopedSuspendErrorCapture Suspend;

				Host->RunRow(GetOnlyRowPath(*Host), nullptr);
				for (int32 Pump = 0; Pump < MaxPumps; ++Pump)
				{
					Host->IsTestComplete();
				}

				Host->AbandonRow();
			}

			TEST_ASSERT_TRUE(TEXT("The abandoned row failed"), Host->HasErrors());
			TEST_ASSERT_TRUE(TEXT("The failure says queued commands never ran"), HasErrorContaining(*Host, TEXT("latent command")));
		});

		It(TEXT("an expected-error pattern cannot absorb the failure for commands that never ran"), [this]()
		{
			constexpr int32 MaxPumps = 4;
			FExpectsErrorsNeverFinishesProbeTest Probe(TEXT("FMTFNativeHostExpectsErrorsNeverFinishesProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);

			{
				[[maybe_unused]] FMTFScopedSuspendErrorCapture Suspend;

				Host->RunRow(GetOnlyRowPath(*Host), nullptr);
				for (int32 Pump = 0; Pump < MaxPumps; ++Pump)
				{
					Host->IsTestComplete();
				}

				Host->AbandonRow();
			}

			TEST_ASSERT_TRUE(TEXT("The abandoned row still failed"), Host->HasErrors());
			TEST_ASSERT_TRUE(TEXT("The pattern took the message, so the failure is the engine's verdict"), HasErrorContaining(*Host, TEXT("returned false")));
			TEST_ASSERT_FALSE(TEXT("The failure is not a refused start"), HasErrorContaining(*Host, TEXT("refused")));
		});

		It(TEXT("a row the engine began reports it once, and a skipped row never does"), [this]()
		{
			FRecordsTelemetryProbeTest RanProbe(TEXT("FMTFNativeHostRanRowProbeTest"));
			UModularNativeTestHost* Host = MakeHost(RanProbe);
			RunOnlyRow(*Host);

			TEST_ASSERT_TRUE(TEXT("The engine began the row that ran"), Host->ConsumeEngineBeganRow());
			TEST_ASSERT_FALSE(TEXT("Reading it clears it, so one row reports once"), Host->ConsumeEngineBeganRow());

			FEnvironmentProbeTest Probe(TEXT("FMTFNativeHostBeganRowProbeTest"));
			UModularNativeTestHost* SkippedHost = MakeHost(Probe);

			[[maybe_unused]] FMTFScopedSuspendErrorCapture Suspend;
			ON_SCOPE_EXIT
			{
				SkippedHost->AbandonRow();
			};

			SkippedHost->RunRow(TEXT("MTFProbe.Environment.Refused"), nullptr);

			TEST_ASSERT_TRUE(TEXT("The skipped row asked to be skipped"), SkippedHost->IsSkipRequested());
			TEST_ASSERT_FALSE(TEXT("The engine never began it, so its listeners need the executor's own events"), SkippedHost->ConsumeEngineBeganRow());
		});

		It(TEXT("the row keeps the test's telemetry and analytics"), [this]()
		{
			FRecordsTelemetryProbeTest Probe(TEXT("FMTFNativeHostRecordsTelemetryProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);
			RunOnlyRow(*Host);

			const FAutomationTestExecutionInfo& Info = Host->GetExecutionInfo();
			const bool bHasTelemetry = Info.TelemetryItems.ContainsByPredicate([](const FAutomationTelemetryData& Item)
			{
				return Item.DataPoint == TEXT("MTFProbeTelemetry") && Item.Measurement == 42.0 && Item.Context == TEXT("MTFProbeContext");
			});

			TEST_ASSERT_TRUE(TEXT("The telemetry point reached the row"), bHasTelemetry);
			TEST_ASSERT_TRUE(TEXT("The analytics item reached the row"), Info.AnalyticsItems.Contains(TEXT("MTFProbeAnalytics")));
		});

		It(TEXT("the row's report keeps the source location the engine recorded for a failure"), [this]()
		{
			FLocatedErrorProbeTest Probe(TEXT("FMTFNativeHostLocatedErrorProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);
			RunOnlyRow(*Host);

			FAutomationTestExecutionInfo Report;
			FModularTestExecutor::AppendReportEntries(*Host, /*bDowngradeErrors=*/false, Report);

			const FAutomationExecutionEntry* Reported = FindEntryContaining(Report.GetEntries(), TEXT("MTFProbeLocatedError"));
			TEST_REQUIRE_TRUE(TEXT("The engine's error is in the report"), Reported != nullptr);

			TEST_ASSERT_TRUE(TEXT("It is still an error"), Reported->Event.Type == EAutomationEventType::Error);
			TEST_ASSERT_EQUAL_STRING(TEXT("The file the engine recorded"), Reported->Filename, FString(TEXT("MTFProbeFile.cpp")));
			TEST_ASSERT_EQUAL_INT(TEXT("The line the engine recorded"), Reported->LineNumber, 4242);
			TEST_ASSERT_EQUAL_STRING(TEXT("The context the engine recorded"), Reported->Event.Context, FString(TEXT("MTFProbeContext")));
			TEST_ASSERT_TRUE(TEXT("The time the engine recorded"), Reported->Timestamp == FDateTime(2001, 2, 3));
			TEST_ASSERT_FALSE(TEXT("The message is one line"), Reported->Event.Message.Contains(TEXT("\n")));
			TEST_ASSERT_EQUAL_INT(TEXT("The report counts it as an error"), Report.GetErrorTotal(), 1);
		});

		It(TEXT("an error downgraded for an expected failure keeps its source location"), [this]()
		{
			FLocatedErrorProbeTest Probe(TEXT("FMTFNativeHostLocatedErrorProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);
			RunOnlyRow(*Host);

			FAutomationTestExecutionInfo Report;
			FModularTestExecutor::AppendReportEntries(*Host, /*bDowngradeErrors=*/true, Report);

			const FAutomationExecutionEntry* Reported = FindEntryContaining(Report.GetEntries(), TEXT("MTFProbeLocatedError"));
			TEST_REQUIRE_TRUE(TEXT("The engine's error is in the report"), Reported != nullptr);

			TEST_ASSERT_TRUE(TEXT("It became an info line"), Reported->Event.Type == EAutomationEventType::Info);
			TEST_ASSERT_TRUE(TEXT("Marked as an expected failure"), Reported->Event.Message.StartsWith(TEXT("XFAIL: ")));
			TEST_ASSERT_EQUAL_STRING(TEXT("The file the engine recorded"), Reported->Filename, FString(TEXT("MTFProbeFile.cpp")));
			TEST_ASSERT_EQUAL_INT(TEXT("The line the engine recorded"), Reported->LineNumber, 4242);
			TEST_ASSERT_EQUAL_STRING(TEXT("The context the engine recorded"), Reported->Event.Context, FString(TEXT("MTFProbeContext")));
			TEST_ASSERT_EQUAL_INT(TEXT("The report counts no error"), Report.GetErrorTotal(), 0);
		});

		It(TEXT("an error the host records itself reports no source location"), [this]()
		{
			FProbeTest Probe(TEXT("FMTFNativeHostOwnErrorProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);

			{
				[[maybe_unused]] FMTFScopedSuspendErrorCapture Suspend;
				Host->RunRow(TEXT("MTFProbe.NoSuchRow"), nullptr);
			}

			const FAutomationExecutionEntry* Recorded = FindEntryContaining(Host->GetExecutionInfo().GetEntries(), TEXT("No row"));
			TEST_REQUIRE_TRUE(TEXT("The host recorded its own error"), Recorded != nullptr);

			// A build that captures no callstack location leaves nothing to strip, so nothing here could fail.
			if (Recorded->Filename.IsEmpty())
			{
				MarkSkipped(TEXT("No callstack location was captured for the host's error."));
				return;
			}

			FAutomationTestExecutionInfo Report;
			FModularTestExecutor::AppendReportEntries(*Host, /*bDowngradeErrors=*/false, Report);

			const FAutomationExecutionEntry* Reported = FindEntryContaining(Report.GetEntries(), TEXT("No row"));
			TEST_REQUIRE_TRUE(TEXT("The host's error is in the report"), Reported != nullptr);

			// The location captured for it is a frame inside the framework, so the report must not carry it.
			TEST_ASSERT_TRUE(TEXT("No file is reported"), Reported->Filename.IsEmpty());
			TEST_ASSERT_EQUAL_INT(TEXT("No line is reported"), Reported->LineNumber, -1);
		});

		It(TEXT("a row its test refuses in this environment is skipped without starting"), [this]()
		{
			FEnvironmentProbeTest Probe(TEXT("FMTFNativeHostEnvironmentProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);

			TArray<FString> RowPaths;
			Host->EnumerateRowPaths(RowPaths);
			TEST_REQUIRE_TRUE(TEXT("The probe lists its refused row"), RowPaths.Contains(TEXT("MTFProbe.Environment.Refused")));

			FString ClassReason;
			TEST_ASSERT_FALSE(TEXT("The test as a whole may run here"), Host->ShouldSkip(ClassReason));

			[[maybe_unused]] FMTFScopedSuspendErrorCapture Suspend;
			ON_SCOPE_EXIT
			{
				Host->AbandonRow();
			};

			Host->RunRow(TEXT("MTFProbe.Environment.Refused"), nullptr);

			TEST_ASSERT_FALSE(TEXT("The engine never began the refused row"), FAutomationTestFramework::Get().IsHostedTestActive());
			TEST_ASSERT_TRUE(TEXT("The row asked to be skipped"), Host->IsSkipRequested());
			TEST_ASSERT_TRUE(TEXT("The skip carries the test's own reason"), Host->GetSkipReason().Contains(TEXT("MTFProbeRefused")));
		});

		It(TEXT("spec rows carry their legacy paths"), [this]()
		{
			FSpecProbeTest Probe(TEXT("FMTFNativeHostSpecProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);

			TArray<FString> RowPaths;
			Host->EnumerateRowPaths(RowPaths);

			TArray<FAutomationTestInfo> EngineInfos;
			Probe.GenerateTestNames(EngineInfos);

			TEST_ASSERT_EQUAL_INT(TEXT("One row per It"), RowPaths.Num(), 2);
			TEST_ASSERT_EQUAL_INT(TEXT("As many rows as the engine lists"), RowPaths.Num(), EngineInfos.Num());

			for (int32 Index = 0; Index < FMath::Min(RowPaths.Num(), EngineInfos.Num()); ++Index)
			{
				TEST_ASSERT_EQUAL_STRING(TEXT("Row path is the engine's full path"), RowPaths[Index], EngineInfos[Index].GetFullTestPath());
			}
		});

		It(TEXT("a multi-device test is skipped with a reason"), [this]()
		{
			FProbeTest Probe(TEXT("FMTFNativeHostMultiDeviceProbeTest"), 2);
			UModularNativeTestHost* Host = MakeHost(Probe);

			FString Reason;
			const bool bSkipped = Host->ShouldSkip(Reason);

			TEST_ASSERT_TRUE(TEXT("A hosted row cannot provide the devices"), bSkipped);
			TEST_ASSERT_TRUE(TEXT("The reason names the device count"), Reason.Contains(TEXT("2 devices")));
		});

		It(TEXT("a test naming only features the process lacks cannot run"), [this]()
		{
			const FString Reason = UModularNativeTestHost::GetUnavailableFeatureReason(EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI, EAutomationTestFlags::RequiresUser);

			TEST_ASSERT_TRUE(TEXT("The reason names the missing feature"), Reason.Contains(TEXT("NonNullRHI")));
			TEST_ASSERT_FALSE(TEXT("The reason leaves out a feature the test never named"), Reason.Contains(TEXT("RequiresUser")));
		});

		It(TEXT("a test naming two features runs when either is available, as the engine lists it"), [this]()
		{
			const FString Reason = UModularNativeTestHost::GetUnavailableFeatureReason(EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::RequiresUser, EAutomationTestFlags::NonNullRHI);

			TEST_ASSERT_TRUE(TEXT("One available feature is enough"), Reason.IsEmpty());
		});

		It(TEXT("a test naming no feature runs where none is available"), [this]()
		{
			const FString Reason = UModularNativeTestHost::GetUnavailableFeatureReason(EAutomationTestFlags::EngineFilter, EAutomationTestFlags::None);

			TEST_ASSERT_TRUE(TEXT("Nothing is missing"), Reason.IsEmpty());
		});

		It(TEXT("a test that requires a user is skipped exactly when nobody is attending"), [this]()
		{
			FProbeTest Probe(TEXT("FMTFNativeHostRequiresUserProbeTest"), 1, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::RequiresUser);
			UModularNativeTestHost* Host = MakeHost(Probe);

			FString Reason;
			const bool bSkipped = Host->ShouldSkip(Reason);

			TEST_ASSERT_TRUE(TEXT("Skipped only in an unattended process"), bSkipped == FApp::IsUnattended());
			TEST_ASSERT_TRUE(TEXT("A skip names the feature"), !bSkipped || Reason.Contains(TEXT("RequiresUser")));
		});

		It(TEXT("a test that runs only in a program is skipped rather than run anywhere"), [this]()
		{
			FProbeTest Probe(TEXT("FMTFNativeHostProgramOnlyProbeTest"), 1, EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter);
			UModularNativeTestHost* Host = MakeHost(Probe);

			FString Reason;
			const bool bSkipped = Host->ShouldSkip(Reason);

			TEST_ASSERT_TRUE(TEXT("No modular test host is a program"), bSkipped);
			TEST_ASSERT_TRUE(TEXT("The reason names the program restriction"), Reason.Contains(TEXT("program")));
		});

		It(TEXT("a test whose name another test holds fails its row rather than report the other test's result"), [this]()
		{
			FProbeTest NameHolder(TEXT("FMTFNativeHostSharedNameProbeTest"));

			AddExpectedError(TEXT("Failed to register test"), EAutomationExpectedErrorFlags::Contains, 1, false);
			FProbeTest Rejected(TEXT("FMTFNativeHostSharedNameProbeTest"));

			UModularNativeTestHost* Host = MakeHost(Rejected);
			RunOnlyRow(*Host);

			TEST_ASSERT_TRUE(TEXT("The row failed"), Host->HasErrors());
			TEST_ASSERT_TRUE(TEXT("The failure names the shared registration"), HasErrorContaining(*Host, TEXT("Another test is registered")));
			TEST_ASSERT_FALSE(TEXT("The other test's run was ended"), FAutomationTestFramework::Get().IsHostedTestActive());
		});

		It(TEXT("the framework refuses to begin a test that is not registered"), [this]()
		{
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			AddExpectedError(TEXT("is not registered"), EAutomationExpectedErrorFlags::Contains, 1, false);

			const bool bBegan = Framework.BeginHostedTest(TEXT("FMTFNoSuchHostedTest"), TEXT("MTFProbe.NoSuchHostedTest"));

			TEST_ASSERT_FALSE(TEXT("BeginHostedTest refuses"), bBegan);
			TEST_ASSERT_FALSE(TEXT("Nothing was begun"), Framework.IsHostedTestActive());
			TEST_ASSERT_TRUE(TEXT("No test was made current"), Framework.GetCurrentTest() == nullptr);
		});
	});
#endif
}

void UMTFNativeDiscovery_Spec::Define()
{
#if WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER
	using namespace UE::MTF;
	using namespace UE::MTF::Tests::NativeHostFixtures;

	Describe(TEXT("FindDuplicateRowPaths"), [this]()
	{
		It(TEXT("reports a path two different tests claim"), [this]()
		{
			const UObject* First = NewObject<UModularNativeTestHost>(GetTransientPackage());
			const UObject* Second = NewObject<UModularNativeTestHost>(GetTransientPackage());
			const TArray<TPair<FString, const UObject*>> Rows = { { TEXT("A.Shared"), First }, { TEXT("A.Only"), First }, { TEXT("A.Shared"), Second } };

			const TArray<FString> Duplicates = FModularTestRunner::FindDuplicateRowPaths(Rows);

			TEST_ASSERT_EQUAL_INT(TEXT("One duplicate"), Duplicates.Num(), 1);
			TEST_ASSERT_TRUE(TEXT("The shared path is reported"), Duplicates.Contains(TEXT("A.Shared")));
		});

		It(TEXT("ignores a path one test lists twice"), [this]()
		{
			const UObject* Only = NewObject<UModularNativeTestHost>(GetTransientPackage());
			const TArray<TPair<FString, const UObject*>> Rows = { { TEXT("A.Same"), Only }, { TEXT("A.Same"), Only }, { TEXT("A.Other"), Only } };

			TEST_ASSERT_EQUAL_INT(TEXT("No duplicate"), FModularTestRunner::FindDuplicateRowPaths(Rows).Num(), 0);
		});
	});

	Describe(TEXT("Discovery"), [this]()
	{
		It(TEXT("registers the companion's MTF_ tests as native tests, and never the host class"), [this]()
		{
			const FModularTestRegistration* Registration = FModularTestRegistry::Get().FindRegistration(TEXT("ModularTestFramework"));
			TEST_REQUIRE_TRUE(TEXT("The framework's own registration exists"), Registration != nullptr);

			TEST_ASSERT_TRUE(TEXT("The MTF_ simple test is registered"), HasNativeTestNamed(*Registration, TEXT("MTFDogfood.Native.Simple")));
			TEST_ASSERT_TRUE(TEXT("The MTF_ spec is registered"), HasNativeTestNamed(*Registration, TEXT("MTFDogfood.Native.Spec")));

			const bool bHostClassRegistered = Registration->TestClasses.ContainsByPredicate([](const FRegisteredTestClass& Entry)
			{
				return Entry.TestClass.IsValid() && Entry.TestClass->IsChildOf(UModularNativeTestHost::StaticClass());
			});
			TEST_ASSERT_TRUE(TEXT("Class discovery ran for the companion"), !Registration->TestClasses.IsEmpty());
			TEST_ASSERT_FALSE(TEXT("The host class is not discovered as a test"), bHostClassRegistered);
		});

		It(TEXT("a test leaving the index leaves the registry and unbinds its hosts"), [this]()
		{
			const TCHAR* const ProbeParent = TEXT("MTFNativeDiscoveryProbeParent");
			const TCHAR* const ProbeCompanion = TEXT("MTFNativeDiscoveryProbeCompanion");
			FModularTestRegistry& Registry = FModularTestRegistry::Get();
			FProbeTest Probe(TEXT("FMTFNativeDiscoveryProbeTest"));
			UModularNativeTestHost* Host = NewObject<UModularNativeTestHost>(GetTransientPackage());

			// A failed assertion returns early; the probe companion must still leave the live registry.
			ON_SCOPE_EXIT
			{
				Registry.RemoveCompanion(ProbeCompanion);
			};

			{
				const FNativeTestRegistration Registration(Probe, TEXT("ModularTestRunner"));
				Registry.AddDiscoveredNativeTest(ProbeParent, ProbeCompanion, Probe, RunnerModule);
				Host->Bind(Probe, RunnerModule);

				TEST_ASSERT_TRUE(TEXT("Registered while indexed"), Registry.FindRegistration(ProbeParent) != nullptr);
				TEST_ASSERT_TRUE(TEXT("The host is bound while indexed"), Host->GetNativeTest() == &Probe);
			}

			TEST_ASSERT_TRUE(TEXT("The registry dropped the test"), Registry.FindRegistration(ProbeParent) == nullptr);
			TEST_ASSERT_TRUE(TEXT("The host no longer points at the test"), Host->GetNativeTest() == nullptr);
		});

		It(TEXT("a parent sharing a companion gets the native tests only the owner discovered"), [this]()
		{
			const TCHAR* const OwnerParent = TEXT("MTFNativeMirrorOwnerParent");
			const TCHAR* const ClaimantParent = TEXT("MTFNativeMirrorClaimantParent");
			const TCHAR* const SharedCompanion = TEXT("MTFNativeMirrorCompanion");
			FModularTestRegistry& Registry = FModularTestRegistry::Get();
			FProbeTest Probe(TEXT("FMTFNativeMirrorProbeTest"));

			ON_SCOPE_EXIT
			{
				Registry.RemoveCompanion(SharedCompanion);
			};

			Registry.AddDiscoveredNativeTest(OwnerParent, SharedCompanion, Probe, RunnerModule);

			FModularTestCompanionOwners Owners;
			FModularTestCompanionOwner& Ownership = Owners.Add(SharedCompanion);
			Ownership.OwnerName = OwnerParent;
			Ownership.ClaimantsInClaimOrder = { OwnerParent, ClaimantParent };

			TEST_REQUIRE_TRUE(TEXT("Only the owner discovered the companion"), Registry.FindRegistration(ClaimantParent) == nullptr);

			FModularTestRunner::MirrorOwnerRegistrationsToClaimants(Owners);

			const FModularTestRegistration* MirroredRegistration = Registry.FindRegistration(ClaimantParent);

			TEST_REQUIRE_TRUE(TEXT("The claimant now has a registration"), MirroredRegistration != nullptr);
			TEST_REQUIRE_TRUE(TEXT("It carries the owner's native test"), MirroredRegistration->NativeTests.Num() == 1);
			TEST_ASSERT_TRUE(TEXT("It is the same engine test"), MirroredRegistration->NativeTests[0].Test == &Probe);
		});
	});
#endif
}

void UMTFNativeRun_Spec::Define()
{
#if WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER
	using namespace UE::MTF::Tests::NativeHostFixtures;

	Describe(TEXT("Hosted rows in a run"), [this]()
	{
		It(TEXT("keep their own test paths"), [this]()
		{
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			const bool bOwnsLegacyPath = Framework.FindExecutorFor(TEXT("MTFDogfood.Native.Simple")).IsValid();
			const bool bOwnsPrefixedPath = Framework.FindExecutorFor(TEXT("ModularTest.ModularTestFramework.DefaultModularTestSuite.ModularNativeTestHost.MTFDogfood.Native.Simple")).IsValid();

			// A run filtered down to this spec never registered the dogfood row under either path.
			if (!bOwnsLegacyPath && !bOwnsPrefixedPath)
			{
				AddInfo(TEXT("MTFDogfood.Native.Simple is not part of this run."));
				return;
			}

			TEST_ASSERT_TRUE(TEXT("The executor owns the legacy path"), bOwnsLegacyPath);
			TEST_ASSERT_FALSE(TEXT("No ModularTest-prefixed path exists for it"), bOwnsPrefixedPath);
		});

		It(TEXT("report the test's own flags"), [this]()
		{
			TSharedPtr<IAutomationTestExecutor> Executor = FAutomationTestFramework::Get().FindExecutorFor(TEXT("MTFDogfood.Native.Simple"));

			// The row's presence is the previous It's assertion; a run filtered down to this spec has no row to list.
			if (!Executor.IsValid())
			{
				AddInfo(TEXT("MTFDogfood.Native.Simple is not part of this run."));
				return;
			}

			TArray<FAutomationTestInfo> Rows;
			Executor->GetTests(Rows);
			const FAutomationTestInfo* Row = FindListedRow(Rows, TEXT("MTFDogfood.Native.Simple"));
			TEST_REQUIRE_TRUE(TEXT("The hosted row is listed"), Row != nullptr);

			TEST_ASSERT_TRUE(TEXT("EngineFilter carries through"), EnumHasAnyFlags(Row->GetTestFlags(), EAutomationTestFlags::EngineFilter));
			TEST_ASSERT_FALSE(TEXT("MTF's uniform priority is not stamped on it"), EnumHasAnyFlags(Row->GetTestFlags(), EAutomationTestFlags::MediumPriority));
		});

		It(TEXT("leave the engine's tags for the test alone"), [this]()
		{
			const FString Tags = FAutomationTestFramework::Get().GetTagsForAutomationTest(TEXT("MTFDogfood.Native.Tagged"));

			TEST_ASSERT_TRUE(TEXT("The test's own tag survives registration"), Tags.Contains(TEXT("[MTFNativeTagProbe]")));
		});

		It(TEXT("carry a plugin tag during the run"), [this]()
		{
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			const FString TaggedPath = TEXT("MTFDogfood.Native.Tagged");

			// A run filtered down to this spec never registered the tagged dogfood row.
			if (!Framework.FindExecutorFor(TaggedPath).IsValid())
			{
				AddInfo(TEXT("MTFDogfood.Native.Tagged is not part of this run."));
				return;
			}

			const FString Tags = Framework.GetTagsForAutomationTest(TaggedPath);
			TEST_ASSERT_TRUE(TEXT("The row carries a plugin tag"), Tags.Contains(TEXT("[MTFPlugin-")));
			TEST_ASSERT_TRUE(TEXT("The row keeps its own tag"), Tags.Contains(TEXT("[MTFNativeTagProbe]")));
		});

		It(TEXT("go back to the engine when the run releases them"), [this]()
		{
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			FProbeTest Probe(TEXT("FMTFRunReleaseProbeTest"));

			UModularNativeTestHost* Host = MakeHost(Probe);
			TArray<FString> RowPaths;
			Host->EnumerateRowPaths(RowPaths);
			TEST_REQUIRE_TRUE(TEXT("The probe has one row"), RowPaths.Num() == 1);

			TSharedRef<FModularTestBucket> Bucket = MakeShared<FModularTestBucket>();
			Bucket->PluginName = TEXT("MTFReleaseProbe");
			Bucket->TestCompanion = TEXT("MTFReleaseProbe");

			TSharedRef<FModularTestExecutor> Executor = MakeShared<FModularTestExecutor>();
			Executor->RegisterBucket(Bucket->MakeKey(), Bucket, RowPaths, { Host }, RowPaths, 0);
			Framework.RegisterExecutor(Executor);

			TArray<FAutomationTestInfo> ListedBefore;
			Executor->GetTests(ListedBefore);
			TEST_ASSERT_TRUE(TEXT("Owned while the run holds it"), Framework.FindExecutorFor(RowPaths[0]).IsValid());
			TEST_ASSERT_TRUE(TEXT("Listed while the run holds it"), FindListedRow(ListedBefore, RowPaths[0]) != nullptr);

			Executor->ReleaseOwnPathRows();

			TArray<FAutomationTestInfo> Listed;
			Executor->GetTests(Listed);
			TEST_ASSERT_FALSE(TEXT("The engine routes the path elsewhere once released"), Framework.FindExecutorFor(RowPaths[0]).IsValid());
			TEST_ASSERT_TRUE(TEXT("The executor stops listing the row"), FindListedRow(Listed, RowPaths[0]) == nullptr);
		});

		It(TEXT("stay runnable by name once the run releases them"), [this]()
		{
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			FProbeTest Probe(TEXT("FMTFRunNameProbeTest"));

			UModularNativeTestHost* Host = MakeHost(Probe);
			const FString RowPath = GetOnlyRowPath(*Host);
			TEST_REQUIRE_TRUE(TEXT("The probe has a row"), !RowPath.IsEmpty());

			TSharedRef<FModularTestBucket> Bucket = MakeShared<FModularTestBucket>();
			Bucket->PluginName = TEXT("MTFNameProbe");
			Bucket->TestCompanion = TEXT("MTFNameProbe");

			TSharedRef<FModularTestExecutor> Executor = MakeShared<FModularTestExecutor>();
			Executor->RegisterBucket(Bucket->MakeKey(), Bucket, { RowPath }, { Host }, { RowPath }, 0);

			TArray<FAutomationTestInfo> Listed;
			Executor->GetTests(Listed);
			const FAutomationTestInfo* Row = FindListedRow(Listed, RowPath);
			TEST_REQUIRE_TRUE(TEXT("The row is listed"), Row != nullptr);

			// A controller list outlives the run that built it, so the name it carries has to be the one the engine answers to.
			Executor->ReleaseOwnPathRows();

			FString Reason;
			TEST_ASSERT_TRUE(TEXT("The listed name is the engine's own test name"), Framework.CanRunTestInEnvironment(Row->GetTestName(), &Reason, nullptr));
		});

		It(TEXT("go back to the engine when the run is cancelled"), [this]()
		{
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			FProbeTest Probe(TEXT("FMTFRunCancelProbeTest"));

			UModularNativeTestHost* Host = MakeHost(Probe);
			const FString RowPath = GetOnlyRowPath(*Host);
			TEST_REQUIRE_TRUE(TEXT("The probe has a row"), !RowPath.IsEmpty());

			TSharedRef<FModularTestBucket> Bucket = MakeShared<FModularTestBucket>();
			Bucket->PluginName = TEXT("MTFCancelProbe");
			Bucket->TestCompanion = TEXT("MTFCancelProbe");

			TSharedRef<FModularTestExecutor> Executor = MakeShared<FModularTestExecutor>();
			Executor->RegisterBucket(Bucket->MakeKey(), Bucket, { RowPath }, { Host }, { RowPath }, 0);
			Framework.RegisterExecutor(Executor);

			TArray<FAutomationTestInfo> ListedBefore;
			Executor->GetTests(ListedBefore);
			TEST_ASSERT_TRUE(TEXT("Owned while the run holds it"), Framework.FindExecutorFor(RowPath).IsValid());
			TEST_ASSERT_TRUE(TEXT("Listed while the run holds it"), FindListedRow(ListedBefore, RowPath) != nullptr);

			Executor->CancelCurrentRun();

			TArray<FAutomationTestInfo> Listed;
			Executor->GetTests(Listed);
			TEST_ASSERT_FALSE(TEXT("The engine routes the path elsewhere once cancelled"), Framework.FindExecutorFor(RowPath).IsValid());
			TEST_ASSERT_TRUE(TEXT("The executor stops listing the row"), FindListedRow(Listed, RowPath) == nullptr);
		});

		It(TEXT("an exclusionary tag filter still selects an untagged hosted row"), [this]()
		{
			TArray<FString> Matched;
			FAutomationTestFramework::Get().GetTestFullNamesMatchingTagPattern(Matched, TEXT("NOT [MTFNativeTagProbe]"));

			TEST_ASSERT_TRUE(TEXT("An untagged hosted row is a candidate the filter can keep"), Matched.Contains(TEXT("MTFDogfood.Native.Simple")));
			TEST_ASSERT_FALSE(TEXT("A hosted row carrying the excluded tag is still excluded"), Matched.Contains(TEXT("MTFDogfood.Native.Tagged")));
		});

		It(TEXT("leave the engine's tags alone when the run cleans up"), [this]()
		{
			const FString TaggedPath = TEXT("MTFDogfood.Native.Tagged");
			UModularNativeTestHost* Host = MakeHost(FMTFNativeDogfoodTaggedTestAutomationTestInstance);

			TSharedRef<FModularTestBucket> Bucket = MakeShared<FModularTestBucket>();
			Bucket->PluginName = TEXT("MTFCleanupProbe");
			Bucket->TestCompanion = TEXT("MTFCleanupProbe");

			TSharedRef<FModularTestExecutor> Executor = MakeShared<FModularTestExecutor>();
			Executor->RegisterBucket(Bucket->MakeKey(), Bucket, { TaggedPath }, { Host }, { TaggedPath }, 0);
			Executor->Cleanup();

			TEST_ASSERT_TRUE(TEXT("The test's own tag survives a cleanup that owns its row"), FAutomationTestFramework::Get().GetTagsForAutomationTest(TaggedPath).Contains(TEXT("[MTFNativeTagProbe]")));
		});
	});

	Describe(TEXT("Plugin tag"), [this]()
	{
		auto MakeProbeBucket = []()
		{
			TSharedRef<FModularTestBucket> Bucket = MakeShared<FModularTestBucket>();
			Bucket->PluginName = TEXT("MTFPluginTagProbe");
			Bucket->TestCompanion = TEXT("MTFPluginTagProbe");
			return Bucket;
		};

		It(TEXT("builds the tag from the plugin name"), [this]()
		{
			TEST_ASSERT_EQUAL_STRING(TEXT("The tag wraps the plugin name"), UE::MTF::PluginTag::MakeTag(TEXT("Foo")), FString(TEXT("[MTFPlugin-Foo]")));
		});

		It(TEXT("appends the tag after the test's own tags"), [this]()
		{
			TEST_ASSERT_EQUAL_STRING(TEXT("The own tags come first"), UE::MTF::PluginTag::AppendTag(TEXT("[A][B]"), TEXT("Foo")), FString(TEXT("[A][B][MTFPlugin-Foo]")));
		});

		It(TEXT("tags an untagged test"), [this]()
		{
			TEST_ASSERT_EQUAL_STRING(TEXT("The tag stands alone"), UE::MTF::PluginTag::AppendTag(FString(), TEXT("Foo")), FString(TEXT("[MTFPlugin-Foo]")));
		});

		It(TEXT("replaces a plugin tag already present"), [this]()
		{
			TEST_ASSERT_EQUAL_STRING(TEXT("The old tag is gone and the new one is last"), UE::MTF::PluginTag::AppendTag(TEXT("[A][MTFPlugin-Old][B]"), TEXT("Foo")), FString(TEXT("[A][B][MTFPlugin-Foo]")));
		});

		It(TEXT("tags an MTF path with its bucket's plugin"), [this, MakeProbeBucket]()
		{
			const FString Path = TEXT("ModularTest.MTFPluginTagProbe.ProbeSuite.ProbeTest");
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			Framework.RegisterAutomationTestTags(Path, TEXT("[Own]"));

			TSharedRef<FModularTestBucket> Bucket = MakeProbeBucket();

			TSharedRef<FModularTestExecutor> Executor = MakeShared<FModularTestExecutor>();
			ON_SCOPE_EXIT { Executor->Cleanup(); };
			Executor->RegisterBucket(Bucket->MakeKey(), Bucket, { Path }, { NewObject<UModularSuiteLifecycleTest>(GetTransientPackage()) }, { FString() }, 0);
			Executor->ApplyPluginTags();

			TEST_ASSERT_EQUAL_STRING(TEXT("The own tag stays and the plugin's tag follows"), Framework.GetTagsForAutomationTest(Path), FString(TEXT("[Own][MTFPlugin-MTFPluginTagProbe]")));
		});

		It(TEXT("tags suite lifecycle paths"), [this, MakeProbeBucket]()
		{
			const FString SetupPath = TEXT("ModularTest.MTFPluginTagProbe.ProbeSuite.SuiteSetup");
			const FString TeardownPath = TEXT("ModularTest.MTFPluginTagProbe.ProbeSuite.SuiteTeardown");
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			Framework.RegisterAutomationTestTags(SetupPath, TEXT("[Own]"));
			Framework.RegisterAutomationTestTags(TeardownPath, TEXT("[Own]"));

			TSharedRef<FModularTestBucket> Bucket = MakeProbeBucket();

			TSharedRef<FModularTestExecutor> Executor = MakeShared<FModularTestExecutor>();
			ON_SCOPE_EXIT { Executor->Cleanup(); };
			Executor->RegisterBucket(Bucket->MakeKey(), Bucket, {}, {}, {}, 0);
			const bool bRegistered = Executor->RegisterSuiteLifecycle(Bucket->MakeKey(), NewObject<UModularSuiteLifecycleTest>(GetTransientPackage()), SetupPath, 0, NewObject<UModularSuiteLifecycleTest>(GetTransientPackage()), TeardownPath, 0);
			TEST_ASSERT_TRUE(TEXT("The lifecycle paths registered"), bRegistered);
			Executor->ApplyPluginTags();

			TEST_ASSERT_EQUAL_STRING(TEXT("SuiteSetup carries the tag"), Framework.GetTagsForAutomationTest(SetupPath), FString(TEXT("[Own][MTFPlugin-MTFPluginTagProbe]")));
			TEST_ASSERT_EQUAL_STRING(TEXT("SuiteTeardown carries the tag"), Framework.GetTagsForAutomationTest(TeardownPath), FString(TEXT("[Own][MTFPlugin-MTFPluginTagProbe]")));
		});

		It(TEXT("leaves exactly one tag when applied twice"), [this, MakeProbeBucket]()
		{
			const FString Path = TEXT("ModularTest.MTFPluginTagProbe.ProbeSuite.ProbeTest");
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			Framework.RegisterAutomationTestTags(Path, TEXT("[Own]"));

			TSharedRef<FModularTestBucket> Bucket = MakeProbeBucket();

			TSharedRef<FModularTestExecutor> Executor = MakeShared<FModularTestExecutor>();
			ON_SCOPE_EXIT { Executor->Cleanup(); };
			Executor->RegisterBucket(Bucket->MakeKey(), Bucket, { Path }, { NewObject<UModularSuiteLifecycleTest>(GetTransientPackage()) }, { FString() }, 0);
			Executor->ApplyPluginTags();
			Executor->ApplyPluginTags();

			TEST_ASSERT_EQUAL_STRING(TEXT("One tag, not two"), Framework.GetTagsForAutomationTest(Path), FString(TEXT("[Own][MTFPlugin-MTFPluginTagProbe]")));
		});

		It(TEXT("is invisible to a tag filter before it is applied and after clean-up"), [this, MakeProbeBucket]()
		{
			const FString Path = TEXT("ModularTest.MTFPluginTagProbe.ProbeSuite.ProbeTest");
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			Framework.RegisterAutomationTestTags(Path, TEXT("[Own]"));

			TSharedRef<FModularTestBucket> Bucket = MakeProbeBucket();

			TSharedRef<FModularTestExecutor> Executor = MakeShared<FModularTestExecutor>();
			bool bCleanedUp = false;
			ON_SCOPE_EXIT { if (!bCleanedUp) { Executor->Cleanup(); } };
			Executor->RegisterBucket(Bucket->MakeKey(), Bucket, { Path }, { NewObject<UModularSuiteLifecycleTest>(GetTransientPackage()) }, { FString() }, 0);

			TArray<FString> Matched;
			Framework.GetTestFullNamesMatchingTagPattern(Matched, TEXT("MTFPluginTagProbe"));
			TEST_ASSERT_FALSE(TEXT("Not matched before the tag is applied"), Matched.Contains(Path));

			Executor->ApplyPluginTags();
			Framework.GetTestFullNamesMatchingTagPattern(Matched, TEXT("MTFPluginTagProbe"));
			TEST_ASSERT_TRUE(TEXT("Matched while the tag is applied"), Matched.Contains(Path));

			Executor->Cleanup();
			bCleanedUp = true;
			Framework.GetTestFullNamesMatchingTagPattern(Matched, TEXT("MTFPluginTagProbe"));
			TEST_ASSERT_FALSE(TEXT("Not matched after clean-up"), Matched.Contains(Path));
		});

		auto MakeTaggedExecutor = [MakeProbeBucket](const FString& Path, UModularNativeTestHost* Host)
		{
			TSharedRef<FModularTestBucket> Bucket = MakeProbeBucket();

			TSharedRef<FModularTestExecutor> Executor = MakeShared<FModularTestExecutor>();
			Executor->RegisterBucket(Bucket->MakeKey(), Bucket, { Path }, { Host }, { Path }, 0);
			return Executor;
		};

		It(TEXT("adds the tag to a hosted row and keeps its own tags"), [this, MakeTaggedExecutor]()
		{
			const FString TaggedPath = TEXT("MTFDogfood.Native.Tagged");
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			TSharedPtr<FModularTestExecutor> Executor = MakeTaggedExecutor(TaggedPath, MakeHost(FMTFNativeDogfoodTaggedTestAutomationTestInstance));
			Executor->ApplyPluginTags();
			const FString During = Framework.GetTagsForAutomationTest(TaggedPath);
			Executor->ReleaseOwnPathRows();

			TEST_ASSERT_TRUE(TEXT("The row keeps its own tag"), During.Contains(TEXT("[MTFNativeTagProbe]")));
			TEST_ASSERT_TRUE(TEXT("The row carries the plugin tag"), During.Contains(TEXT("[MTFPlugin-MTFPluginTagProbe]")));
		});

		It(TEXT("gives a hosted row its tags back when the run releases its rows"), [this, MakeTaggedExecutor]()
		{
			const FString TaggedPath = TEXT("MTFDogfood.Native.Tagged");
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			const FString Before = Framework.GetTagsForAutomationTest(TaggedPath);
			TSharedPtr<FModularTestExecutor> Executor = MakeTaggedExecutor(TaggedPath, MakeHost(FMTFNativeDogfoodTaggedTestAutomationTestInstance));
			Executor->ApplyPluginTags();
			Executor->ReleaseOwnPathRows();

			TEST_ASSERT_EQUAL_STRING(TEXT("The registered tags are the ones from before"), Framework.GetTagsForAutomationTest(TaggedPath), Before);
		});

		It(TEXT("gives a hosted row its tags back when the run is cancelled"), [this, MakeTaggedExecutor]()
		{
			const FString TaggedPath = TEXT("MTFDogfood.Native.Tagged");
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			const FString Before = Framework.GetTagsForAutomationTest(TaggedPath);
			TSharedPtr<FModularTestExecutor> Executor = MakeTaggedExecutor(TaggedPath, MakeHost(FMTFNativeDogfoodTaggedTestAutomationTestInstance));
			Executor->ApplyPluginTags();
			Executor->CancelCurrentRun();

			TEST_ASSERT_EQUAL_STRING(TEXT("The registered tags are the ones from before"), Framework.GetTagsForAutomationTest(TaggedPath), Before);
		});

		It(TEXT("gives a hosted row its tags back when the run is replaced"), [this, MakeTaggedExecutor]()
		{
			const FString TaggedPath = TEXT("MTFDogfood.Native.Tagged");
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			const FString Before = Framework.GetTagsForAutomationTest(TaggedPath);
			TSharedPtr<FModularTestExecutor> Executor = MakeTaggedExecutor(TaggedPath, MakeHost(FMTFNativeDogfoodTaggedTestAutomationTestInstance));
			Executor->ApplyPluginTags();
			Executor->AbandonRun();

			TEST_ASSERT_EQUAL_STRING(TEXT("The registered tags are the ones from before"), Framework.GetTagsForAutomationTest(TaggedPath), Before);
		});

		It(TEXT("gives a hosted row its tags back when the executor is destroyed"), [this, MakeTaggedExecutor]()
		{
			const FString TaggedPath = TEXT("MTFDogfood.Native.Tagged");
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			const FString Before = Framework.GetTagsForAutomationTest(TaggedPath);
			TSharedPtr<FModularTestExecutor> Executor = MakeTaggedExecutor(TaggedPath, MakeHost(FMTFNativeDogfoodTaggedTestAutomationTestInstance));
			Executor->ApplyPluginTags();
			Executor.Reset();

			TEST_ASSERT_EQUAL_STRING(TEXT("The registered tags are the ones from before"), Framework.GetTagsForAutomationTest(TaggedPath), Before);
		});

		It(TEXT("leaves a hosted row that had no tag entry unregistered"), [this, MakeTaggedExecutor]()
		{
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			FProbeTest Probe(TEXT("FMTFPluginTagUntaggedProbeTest"));
			UModularNativeTestHost* Host = MakeHost(Probe);
			const FString RowPath = GetOnlyRowPath(*Host);
			TEST_REQUIRE_TRUE(TEXT("The probe has a row"), !RowPath.IsEmpty());

			TSharedPtr<FModularTestExecutor> Executor = MakeTaggedExecutor(RowPath, Host);
			Executor->ApplyPluginTags();
			Executor->ReleaseOwnPathRows();

			TArray<FString> Matched;
			Framework.GetTestFullNamesMatchingTagPattern(Matched, TEXT("NOT [MTFNoSuchTag]"));
			TEST_ASSERT_FALSE(TEXT("The row has no tag entry again"), Matched.Contains(RowPath));
		});
	});
#endif
}

#endif // WITH_TESTS
