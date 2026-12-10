// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "AutoRTFM.h"
#include "HAL/Thread.h"
#include "Templates/Function.h"
#include "Tests/EnsureScope.h"
#include "VerseRuntimeTests.h"
#include "VerseVM/VVMExecutionBlock.h"
#include "VerseVM/VVMExecutionContext.h"

#if WITH_VERSE_VM
#include "UObject/GarbageCollection.h"
#include "VerseVM/Inline/VVMEnterVMInline.h"
#endif

// The named namespace keeps using-directives local to this file in unity builds.
namespace VerseVMExecutionBlockBuildTests
{
using namespace verse;

// Runs Body and counts this thread's ensures, or returns -1 if ensures are disabled.
// Resets ensure state so previously reported ensures can fire again.
int32 CountEnsures(TFunctionRef<void()> Body)
{
#if DO_ENSURE
	ResetEnsureState();
	FEnsureScopeNoBreak EnsureScope;
	Body();
	return EnsureScope.GetCount();
#else
	Body();
	return -1;
#endif
}

void TestEnsureCount(FAutomationTestBase& Test, const TCHAR* What, int32 NumEnsures, int32 Expected)
{
#if DO_ENSURE
	Test.TestEqual(What, NumEnsures, Expected);
#endif
}
} // namespace VerseVMExecutionBlockBuildTests

BEGIN_DEFINE_SPEC(FVerseVMExecutionBlockBuildTestFixture, "VerseVMExecutionBlock.Build",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVerseVMExecutionBlockBuildTestFixture)

void FVerseVMExecutionBlockBuildTestFixture::Define()
{
	using namespace VerseVMExecutionBlockBuildTests;

	AfterEach([this] {
		TestFalse(TEXT("Execution is left unblocked"), IsExecutionBlocked());
	});

	It("Block and release scopes restore the previous state", [this] {
		TestFalse(TEXT("Unblocked with no scope"), IsExecutionBlocked());
		{
			FScopedBlockExecutionForBuild Outer;
			TestTrue(TEXT("Blocked by a block scope"), IsExecutionBlocked());
			{
				FScopedBlockExecutionForBuild Inner;
				TestTrue(TEXT("Blocked by a nested block scope"), IsExecutionBlocked());
			}
			TestTrue(TEXT("Still blocked after the nested block scope"), IsExecutionBlocked());
			{
				FScopedAllowExecutionForBuild Release;
				TestFalse(TEXT("Unblocked by a release scope"), IsExecutionBlocked());
				{
					FScopedBlockExecutionForBuild BlockInRelease;
					TestTrue(TEXT("Blocked by a block scope inside a release scope"), IsExecutionBlocked());
				}
				TestFalse(TEXT("Unblocked after the block scope inside the release scope"), IsExecutionBlocked());
				{
					FScopedAllowExecutionForBuild ReleaseInRelease;
					TestFalse(TEXT("Unblocked by a nested release scope"), IsExecutionBlocked());
				}
				TestFalse(TEXT("Still unblocked after the nested release scope"), IsExecutionBlocked());
			}
			TestTrue(TEXT("Blocked again after the release scope"), IsExecutionBlocked());
		}
		TestFalse(TEXT("Unblocked after the outer block scope"), IsExecutionBlocked());
		{
			FScopedAllowExecutionForBuild Release;
			TestFalse(TEXT("Unblocked in a release scope with no build"), IsExecutionBlocked());
		}
		TestFalse(TEXT("Unblocked after a release scope with no build"), IsExecutionBlocked());

		int32 NumEnsuresOnOtherThread = -1;
		{
			FScopedBlockExecutionForBuild Build;
			FThread(TEXT("VerseExecutionBlockTest"), [&NumEnsuresOnOtherThread] {
				NumEnsuresOnOtherThread = CountEnsures([] { FScopedAllowExecutionForBuild Release; });
			}).Join();
			TestTrue(TEXT("Still blocked after a release scope on another thread"), IsExecutionBlocked());
		}
		TestEnsureCount(*this, TEXT("A release scope on another thread ensures once"), NumEnsuresOnOtherThread, 1);
	});

	It("Taking an execution context while blocked ensures, unless the build releases the block", [this] {
#if WITH_VERSE_VM
		VerseRuntimeTestsCpp::EnterVMContext();
#endif
		FExecutionContext Context = FExecutionContext::GetActiveContext();
		auto TakeContexts = [&Context] AUTORTFM_ENABLE {
			FExecutionContext Active = FExecutionContext::GetActiveContext();
			FExecutionContext Copy(Context);
		};
		int32 NumEnsuresWhileBuilding = -1;
		int32 NumEnsuresWhileReleased = -1;
		{
			FScopedBlockExecutionForBuild Build;
			NumEnsuresWhileBuilding = CountEnsures(TakeContexts);
			NumEnsuresWhileReleased = CountEnsures([&TakeContexts] {
				FScopedAllowExecutionForBuild Release;
				TakeContexts();
			});
		}
		const int32 NumEnsuresAfterBuild = CountEnsures(TakeContexts);
		// Taking contexts in a transaction with no build commits.
		bool bRanClosed = false;
		AutoRTFM::ETransactionResult TransactionResult = AutoRTFM::ETransactionResult::AbortedByRequest;
		const int32 NumEnsuresInTransaction = CountEnsures([&] {
			TransactionResult = AutoRTFM::Transact([&] AUTORTFM_ENABLE {
				bRanClosed = AutoRTFM::IsClosed();
				TakeContexts();
			});
		});
#if WITH_VERSE_VM
		VerseRuntimeTestsCpp::ExitVMContext();
#endif
		TestEnsureCount(*this, TEXT("GetActiveContext and the copy constructor each ensure during a build"), NumEnsuresWhileBuilding, 2);
		TestEnsureCount(*this, TEXT("Neither ensures inside a release scope during a build"), NumEnsuresWhileReleased, 0);
		TestEnsureCount(*this, TEXT("Neither ensures after the build"), NumEnsuresAfterBuild, 0);
		TestEqual(TEXT("The transaction runs closed where AutoRTFM is enabled"), bRanClosed, AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled());
		TestEqual(TEXT("Taking execution contexts in a transaction commits"), TransactionResult, AutoRTFM::ETransactionResult::Committed);
		TestEnsureCount(*this, TEXT("Neither ensures in a transaction with no build"), NumEnsuresInTransaction, 0);
	});

#if WITH_VERSE_VM
	Describe("With FrankenGC", [this] {
		BeforeEach([] {
			VerseRuntimeTestsCpp::EnterFrankenGCContext();
			VerseRuntimeTestsCpp::ExitVMContext();
		});
		AfterEach([] {
			VerseRuntimeTestsCpp::EnterVMContext();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			VerseRuntimeTestsCpp::ResetGlobalProgramAndExitFrankenGCContext();
		});

		It("The game thread can run Verse in a release scope during a build", [this] {
			VerseRuntimeTestsCpp::EnterVMContext();
			bool bRan = false;
			int32 NumEnsures = -1;
			{
				FScopedBlockExecutionForBuild Build;
				FScopedAllowExecutionForBuild Release;
				Verse::FRunningContext GameThreadContext = Verse::FRunningContextPromise{};
				GameThreadContext.EnterVM([&bRan, &NumEnsures] {
					// Count after EnterVM installs the game thread's persistent hang-detection ensure handler.
					NumEnsures = CountEnsures([] {
						FExecutionContext Active = FExecutionContext::GetActiveContext();
						FExecutionContext Copy(Active);
					});
					bRan = true;
				});
			}
			VerseRuntimeTestsCpp::ExitVMContext();
			TestTrue(TEXT("Verse runs on the game thread inside the build scope"), bRan);
			TestEnsureCount(*this, TEXT("Running Verse in a release scope during a build does not ensure"), NumEnsures, 0);
		});
	});
#endif
}
