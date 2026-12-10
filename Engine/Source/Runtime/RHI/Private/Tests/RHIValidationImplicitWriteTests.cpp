// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHIValidationCommon.h"

#if ENABLE_RHI_VALIDATION && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Templates/UnrealTemplate.h"

namespace RHIValidation
{
	extern int32 GBreakOnTransitionError;
	extern int32 GValidateImplicitWrites;
}

namespace RHIValidationImplicitWriteTests
{
	using namespace RHIValidation;

	static const TCHAR* ImplicitWriteErrorText = TEXT("implicit GPU write");
	static const TCHAR* AccessDuringTransitionErrorText = TEXT("whilst an asynchronous resource transition is in progress");
	static const TCHAR* TestResourcePrefix = TEXT("ImplicitWriteTest_");

	class FTestResource : public FResource
	{
	public:
		FTestResource(const FString& Name)
		{
			InitBarrierTracking(2, 1, 1, ERHIAccess::SRVCompute, *Name);
		}
	};

	class FErrorCounter : public FOutputDevice
	{
	public:
		int32 NumImplicitWriteErrors = 0;
		int32 NumAccessDuringTransitionErrors = 0;

		// Expected errors reach output devices demoted to verbose, so any verbosity counts.
		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			static const FName LogRHIName(TEXT("LogRHI"));
			if (Category != LogRHIName || !FCString::Strstr(Message, TestResourcePrefix))
			{
				return;
			}

			if (FCString::Strstr(Message, ImplicitWriteErrorText))
			{
				++NumImplicitWriteErrors;
			}

			if (FCString::Strstr(Message, AccessDuringTransitionErrorText))
			{
				++NumAccessDuringTransitionErrors;
			}
		}

		virtual bool CanBeUsedOnAnyThread() const override
		{
			return true;
		}
	};

	struct FCaseOps
	{
		TArray<FOperation> Graphics;
		TArray<FOperation> AsyncCompute;
		TArray<FOperation> GraphicsAfterGPUIdle;
		TArray<FOperation> AsyncComputeAfterGPUIdle;
		TArray<FFence*> UnawaitedFences;
	};

	struct FCaseErrors
	{
		int32 NumImplicitWriteErrors = 0;
		int32 NumAccessDuringTransitionErrors = 0;
	};

	static FFence* MakeFence(ERHIPipeline SrcPipe, ERHIPipeline DstPipe)
	{
		FFence* Fence = new FFence();
		Fence->SrcPipe = SrcPipe;
		Fence->DstPipe = DstPipe;
		return Fence;
	}

	static FState SRVState(ERHIPipeline Pipeline)
	{
		return FState(ERHIAccess::SRVCompute, Pipeline);
	}

	static FOperation ImplicitWriteOp(FTestResource& Resource)
	{
		return FOperation::ImplicitWrite(Resource.GetWholeResourceIdentity(), TEXT("TestUpload"));
	}

	static FOperation AssertOp(FTestResource& Resource, ERHIPipeline Pipeline)
	{
		return FOperation::Assert(Resource.GetWholeResourceIdentity(), SRVState(Pipeline));
	}

	static FResourceIdentity MipIdentity(FTestResource& Resource, uint32 MipIndex)
	{
		FResourceIdentity Identity = Resource.GetWholeResourceIdentity();
		Identity.SubresourceRange.MipIndex = MipIndex;
		Identity.SubresourceRange.NumMips = 1;
		return Identity;
	}

	static FOperation MipImplicitWriteOp(FTestResource& Resource, uint32 MipIndex)
	{
		return FOperation::ImplicitWrite(MipIdentity(Resource, MipIndex), TEXT("TestUpload"));
	}

	static FOperation MipAssertOp(FTestResource& Resource, uint32 MipIndex, ERHIPipeline Pipeline)
	{
		return FOperation::Assert(MipIdentity(Resource, MipIndex), SRVState(Pipeline));
	}

	static FOperation BeginTransitionOp(FTestResource& Resource, FState PreviousState, FState NextState)
	{
		return FOperation::BeginTransitionResource(Resource.GetWholeResourceIdentity(), PreviousState, NextState, EResourceTransitionFlags::None, ERHITransitionCreateFlags::None, nullptr);
	}

	static FOperation EndTransitionOp(FTestResource& Resource, FState PreviousState, FState NextState)
	{
		return FOperation::EndTransitionResource(Resource.GetWholeResourceIdentity(), PreviousState, NextState, EResourceTransitionFlags::None, nullptr);
	}

	// Replays both queues the way submission does: each queue runs until it is empty or blocked on an unsignaled wait.
	static void ExecuteQueues(FOpQueueState& FirstQueue, FOpQueueState& SecondQueue)
	{
		bool bProgressMade = true;
		while (bProgressMade)
		{
			const bool bFirstProgressed = FirstQueue.Execute();
			const bool bSecondProgressed = SecondQueue.Execute();
			bProgressMade = bFirstProgressed || bSecondProgressed;
		}

		check(FirstQueue.Ops.IsEmpty() && SecondQueue.Ops.IsEmpty());
	}

	static void ReplayQueues(FCaseOps&& CaseOps, ERHIPipeline FirstPipeline)
	{
		FOpQueueState Queues[] = { ERHIPipeline::Graphics, ERHIPipeline::AsyncCompute };
		FOpQueueState& Graphics = Queues[0];
		FOpQueueState& AsyncCompute = Queues[1];
		Graphics.Ops.Emplace(MoveTemp(CaseOps.Graphics));
		AsyncCompute.Ops.Emplace(MoveTemp(CaseOps.AsyncCompute));

		const bool bIsGraphicsFirst = FirstPipeline == ERHIPipeline::Graphics;
		FOpQueueState& FirstQueue = bIsGraphicsFirst ? Graphics : AsyncCompute;
		FOpQueueState& SecondQueue = bIsGraphicsFirst ? AsyncCompute : Graphics;
		ExecuteQueues(FirstQueue, SecondQueue);

		const bool bHasOpsAfterGPUIdle = !CaseOps.GraphicsAfterGPUIdle.IsEmpty() || !CaseOps.AsyncComputeAfterGPUIdle.IsEmpty();
		if (bHasOpsAfterGPUIdle)
		{
			MarkGPUIdle(Queues);
			Graphics.Ops.Emplace(MoveTemp(CaseOps.GraphicsAfterGPUIdle));
			AsyncCompute.Ops.Emplace(MoveTemp(CaseOps.AsyncComputeAfterGPUIdle));
			ExecuteQueues(FirstQueue, SecondQueue);
		}

		for (FFence* Fence : CaseOps.UnawaitedFences)
		{
			delete Fence;
		}
	}

	static FCaseErrors RunCase(const TCHAR* CaseName, ERHIPipeline FirstPipeline, FErrorCounter& Counter, TFunctionRef<void(FCaseOps&, FTestResource&)> BuildOps)
	{
		static int32 RunIndex = 0;
		++RunIndex;

		const TCHAR* OrderName = FirstPipeline == ERHIPipeline::Graphics ? TEXT("GraphicsFirst") : TEXT("AsyncComputeFirst");
		FTestResource Resource(FString::Printf(TEXT("%s%s_%s_%d"), TestResourcePrefix, CaseName, OrderName, RunIndex));

		FCaseOps CaseOps;
		BuildOps(CaseOps, Resource);

		GLog->Flush();
		const FCaseErrors Before{ Counter.NumImplicitWriteErrors, Counter.NumAccessDuringTransitionErrors };

		ReplayQueues(MoveTemp(CaseOps), FirstPipeline);

		GLog->Flush();
		return FCaseErrors{ Counter.NumImplicitWriteErrors - Before.NumImplicitWriteErrors, Counter.NumAccessDuringTransitionErrors - Before.NumAccessDuringTransitionErrors };
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIValidationImplicitWriteTest, "System.RHI.Validation.ImplicitWrites",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIValidationImplicitWriteTest::RunTest(const FString&)
{
	using namespace RHIValidationImplicitWriteTests;

	const ERHIPipeline G = ERHIPipeline::Graphics;
	const ERHIPipeline A = ERHIPipeline::AsyncCompute;

	// Set directly: render thread safe cvar refs update on the render thread, after this test has replayed.
	TGuardValue<int32> DisableDebugBreak(RHIValidation::GBreakOnTransitionError, 0);
	TGuardValue<int32> EnableImplicitWrites(RHIValidation::GValidateImplicitWrites, 1);

	AddExpectedError(ImplicitWriteErrorText, EAutomationExpectedErrorFlags::Contains, 14);
	AddExpectedError(AccessDuringTransitionErrorText, EAutomationExpectedErrorFlags::Contains, 4);

	FErrorCounter Counter;
	GLog->AddOutputDevice(&Counter);
	ON_SCOPE_EXIT
	{
		GLog->Flush();
		GLog->RemoveOutputDevice(&Counter);
	};

	// Each case runs with either queue replaying first and expects the same number of implicit write errors unless noted.
	auto ExpectImplicitWriteErrors = [this, &Counter](const TCHAR* CaseName, int32 NumGraphicsFirst, int32 NumAsyncComputeFirst, TFunctionRef<void(FCaseOps&, FTestResource&)> BuildOps)
	{
		const FCaseErrors GraphicsFirst = RunCase(CaseName, ERHIPipeline::Graphics, Counter, BuildOps);
		const FCaseErrors AsyncComputeFirst = RunCase(CaseName, ERHIPipeline::AsyncCompute, Counter, BuildOps);
		TestEqual(FString::Printf(TEXT("%s, graphics replays first"), CaseName), GraphicsFirst.NumImplicitWriteErrors, NumGraphicsFirst);
		TestEqual(FString::Printf(TEXT("%s, async compute replays first"), CaseName), AsyncComputeFirst.NumImplicitWriteErrors, NumAsyncComputeFirst);
	};

	ExpectImplicitWriteErrors(TEXT("ReadWithoutWait"), 1, 1, [G, A](FCaseOps& Ops, FTestResource& Resource)
	{
		FFence* Fence = MakeFence(G, A);
		Ops.Graphics = { ImplicitWriteOp(Resource), FOperation::Signal(Fence) };
		Ops.AsyncCompute = { AssertOp(Resource, A) };
		Ops.UnawaitedFences = { Fence };
	});

	ExpectImplicitWriteErrors(TEXT("ReadAfterWait"), 0, 0, [G, A](FCaseOps& Ops, FTestResource& Resource)
	{
		FFence* Fence = MakeFence(G, A);
		Ops.Graphics = { ImplicitWriteOp(Resource), FOperation::Signal(Fence) };
		Ops.AsyncCompute = { FOperation::Wait(Fence), AssertOp(Resource, A) };
	});

	ExpectImplicitWriteErrors(TEXT("WriteAfterUnorderedRead"), 1, 1, [A](FCaseOps& Ops, FTestResource& Resource)
	{
		Ops.Graphics = { ImplicitWriteOp(Resource) };
		Ops.AsyncCompute = { AssertOp(Resource, A) };
	});

	ExpectImplicitWriteErrors(TEXT("WriteAfterWaitOnRead"), 0, 0, [G, A](FCaseOps& Ops, FTestResource& Resource)
	{
		FFence* Fence = MakeFence(A, G);
		Ops.Graphics = { FOperation::Wait(Fence), ImplicitWriteOp(Resource) };
		Ops.AsyncCompute = { AssertOp(Resource, A), FOperation::Signal(Fence) };
	});

	ExpectImplicitWriteErrors(TEXT("WriteBeforeWaitOnRead"), 1, 1, [G, A](FCaseOps& Ops, FTestResource& Resource)
	{
		FFence* Fence = MakeFence(A, G);
		Ops.Graphics = { ImplicitWriteOp(Resource), FOperation::Wait(Fence) };
		Ops.AsyncCompute = { AssertOp(Resource, A), FOperation::Signal(Fence) };
	});

	ExpectImplicitWriteErrors(TEXT("OtherMipUnordered"), 0, 0, [A](FCaseOps& Ops, FTestResource& Resource)
	{
		Ops.Graphics = { MipImplicitWriteOp(Resource, 0) };
		Ops.AsyncCompute = { MipAssertOp(Resource, 1, A) };
	});

	ExpectImplicitWriteErrors(TEXT("SameMipUnordered"), 1, 1, [A](FCaseOps& Ops, FTestResource& Resource)
	{
		Ops.Graphics = { MipImplicitWriteOp(Resource, 0) };
		Ops.AsyncCompute = { MipAssertOp(Resource, 0, A) };
	});

	// The whole resource transition races mip 0's write (begin and end); mip 1 keeps its own, empty history.
	ExpectImplicitWriteErrors(TEXT("OtherMipAfterWholeTransition"), 2, 0, [A](FCaseOps& Ops, FTestResource& Resource)
	{
		Ops.Graphics = { MipImplicitWriteOp(Resource, 0) };
		Ops.AsyncCompute = { BeginTransitionOp(Resource, SRVState(A), SRVState(A)), EndTransitionOp(Resource, SRVState(A), SRVState(A)), MipAssertOp(Resource, 1, A) };
	});

	ExpectImplicitWriteErrors(TEXT("SamePipe"), 0, 0, [G](FCaseOps& Ops, FTestResource& Resource)
	{
		Ops.Graphics = { ImplicitWriteOp(Resource), AssertOp(Resource, G) };
	});

	ExpectImplicitWriteErrors(TEXT("CrossPipeTransition"), 0, 0, [G, A](FCaseOps& Ops, FTestResource& Resource)
	{
		FFence* Fence = MakeFence(G, A);
		Ops.Graphics = { ImplicitWriteOp(Resource), BeginTransitionOp(Resource, SRVState(G), SRVState(A)), FOperation::Signal(Fence) };
		Ops.AsyncCompute = { FOperation::Wait(Fence), EndTransitionOp(Resource, SRVState(G), SRVState(A)) };
	});

	ExpectImplicitWriteErrors(TEXT("ReadAfterGPUIdle"), 0, 0, [A](FCaseOps& Ops, FTestResource& Resource)
	{
		Ops.Graphics = { ImplicitWriteOp(Resource) };
		Ops.AsyncComputeAfterGPUIdle = { AssertOp(Resource, A) };
	});

	ExpectImplicitWriteErrors(TEXT("WriteAfterGPUIdle"), 1, 1, [A](FCaseOps& Ops, FTestResource& Resource)
	{
		Ops.GraphicsAfterGPUIdle = { ImplicitWriteOp(Resource) };
		Ops.AsyncComputeAfterGPUIdle = { AssertOp(Resource, A) };
	});

	// Transitions check against implicit writes but don't record an access.
	ExpectImplicitWriteErrors(TEXT("TransitionsDontRecord"), 2, 0, [A](FCaseOps& Ops, FTestResource& Resource)
	{
		Ops.Graphics = { ImplicitWriteOp(Resource) };
		Ops.AsyncCompute = { BeginTransitionOp(Resource, SRVState(A), SRVState(A)), EndTransitionOp(Resource, SRVState(A), SRVState(A)) };
	});

	for (ERHIPipeline FirstPipeline : { G, A })
	{
		const FCaseErrors Errors = RunCase(TEXT("WriteDuringTransition"), FirstPipeline, Counter, [G](FCaseOps& Ops, FTestResource& Resource)
		{
			const FState CopyDestState(ERHIAccess::CopyDest, G);
			Ops.Graphics = { BeginTransitionOp(Resource, SRVState(G), CopyDestState), ImplicitWriteOp(Resource), EndTransitionOp(Resource, SRVState(G), CopyDestState) };
		});
		TestEqual(TEXT("WriteDuringTransition"), Errors.NumAccessDuringTransitionErrors, 1);
		TestEqual(TEXT("WriteDuringTransition, implicit write errors"), Errors.NumImplicitWriteErrors, 0);
	}

	for (ERHIPipeline FirstPipeline : { G, A })
	{
		const FCaseErrors Errors = RunCase(TEXT("WriteDuringCrossPipeTransition"), FirstPipeline, Counter, [G, A](FCaseOps& Ops, FTestResource& Resource)
		{
			FFence* Fence = MakeFence(G, A);
			Ops.Graphics = { BeginTransitionOp(Resource, SRVState(G), SRVState(A)), ImplicitWriteOp(Resource), FOperation::Signal(Fence) };
			Ops.AsyncCompute = { FOperation::Wait(Fence), EndTransitionOp(Resource, SRVState(G), SRVState(A)) };
		});
		TestEqual(TEXT("WriteDuringCrossPipeTransition"), Errors.NumAccessDuringTransitionErrors, 1);
		TestEqual(TEXT("WriteDuringCrossPipeTransition, implicit write errors"), Errors.NumImplicitWriteErrors, 0);
	}

	return true;
}

#endif // ENABLE_RHI_VALIDATION && WITH_DEV_AUTOMATION_TESTS
