// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#if WITH_EOS_SDK

#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "EOSSharedTypes.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTLS.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"

#include "eos_sessions_types.h"

#include <atomic>

#define EOS_THREADED_CALLBACK_TAG "[EOSCallbackLifetime][EOSThreadedCallback]"

namespace
{
	// Records which thread ran the destructor, which is the whole point of disabling before releasing the owner.
	struct FThreadedOwner
	{
		explicit FThreadedOwner(std::atomic<uint32>& InDestroyedOnThread)
			: DestroyedOnThread(InDestroyedOnThread)
		{
		}
		~FThreadedOwner()
		{
			DestroyedOnThread = FPlatformTLS::GetCurrentThreadId();
		}
		std::atomic<uint32>& DestroyedOnThread;
	};

	// Any notification signature works; the wrapper only cares about ClientData.
	using FThreadedTestCallback = TEOSGlobalThreadedCallback<EOS_Sessions_OnJoinSessionAcceptedCallback, EOS_Sessions_JoinSessionAcceptedCallbackInfo, FThreadedOwner>;

	bool WaitUntil(const TFunctionRef<bool()>& Condition, double TimeoutSeconds = 5.0)
	{
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!Condition())
		{
			if (FPlatformTime::Seconds() > Deadline)
			{
				return false;
			}
			FPlatformProcess::Sleep(0.001f);
		}
		return true;
	}
}

TEST_CASE("TEOSGlobalThreadedCallback::Disable waits for the in-flight dispatch, blocks later ones, and leaves destruction to the game thread", EOS_THREADED_CALLBACK_TAG)
{
	std::atomic<uint32> DestroyedOnThread = 0;
	std::atomic<int32> Invocations = 0;
	std::atomic<bool> bDispatchRunning = false;
	std::atomic<bool> bReleaseDispatch = false;
	std::atomic<bool> bDisableReturned = false;
	std::atomic<bool> bInvokedAfterDisable = false;

	TSharedPtr<FThreadedOwner> Owner = MakeShared<FThreadedOwner>(DestroyedOnThread);
	// Parked in production; destroyed at scope exit here, after the fake SDK thread has been joined below.
	TUniquePtr<FThreadedTestCallback> CallbackObj = MakeUnique<FThreadedTestCallback>(Owner.ToWeakPtr());
	CallbackObj->CallbackLambda = [&](const EOS_Sessions_JoinSessionAcceptedCallbackInfo*)
	{
		if (bDisableReturned)
		{
			bInvokedAfterDisable = true;
		}
		Invocations++;
		// Hold the dispatch open so the test can call Disable while it is in flight.
		bDispatchRunning = true;
		while (!bReleaseDispatch)
		{
			FPlatformProcess::Sleep(0.001f);
		}
		bDispatchRunning = false;
	};

	// What the SDK holds: the static C function pointer and the ClientData it passes back on dispatch.
	const EOS_Sessions_OnJoinSessionAcceptedCallback SdkStoredFnPtr = CallbackObj->GetCallbackPtr();
	EOS_Sessions_JoinSessionAcceptedCallbackInfo Notification = {};
	Notification.ClientData = CallbackObj.Get();

	// The "SDK audio thread": one dispatch that stays in flight, then a burst of late dispatches after the owner unbound.
	TFuture<void> SdkThread = Async(EAsyncExecution::Thread, [&]()
	{
		SdkStoredFnPtr(&Notification);
		for (int32 Index = 0; Index < 100; ++Index)
		{
			SdkStoredFnPtr(&Notification);
		}
	});
	TFuture<void> Releaser;

	// A failed assertion unwinds past the joins below; release the held dispatch and drain both threads before the locals die.
	ON_SCOPE_EXIT
	{
		bReleaseDispatch = true;
		if (Releaser.IsValid())
		{
			Releaser.Wait();
		}
		SdkThread.Wait();
	};

	REQUIRE(WaitUntil([&]() { return bDispatchRunning.load(); }));

	// Release the held dispatch shortly after the game thread has started waiting in Disable.
	Releaser = Async(EAsyncExecution::Thread, [&]()
	{
		FPlatformProcess::Sleep(0.05f);
		bReleaseDispatch = true;
	});

	// Game thread teardown order: disable first, release the owner second.
	CallbackObj->Disable();
	// Dispatches that started before Disable acquired the write lock are allowed (readers may barge ahead of a waiting
	// writer); the guarantee is that none start after it returns.
	const int32 InvocationsAtDisable = Invocations;
	bDisableReturned = true;

	// Disable must not have returned while the dispatch was still inside the lambda.
	CHECK(!bDispatchRunning);
	// Nor while the SDK thread still held its pin, or dropping the reference below could leave the last one on that thread
	CHECK(Owner.GetSharedReferenceCount() == 1);

	Releaser.Wait();
	SdkThread.Wait();

	// The in-flight dispatch ran; nothing ran after Disable returned, the remaining late dispatches found no owner.
	CHECK(InvocationsAtDisable >= 1);
	CHECK(Invocations == InvocationsAtDisable);
	CHECK(!bInvokedAfterDisable);

	// The pin taken on the SDK thread was released while this thread still held its reference, so destruction happens here.
	CHECK(DestroyedOnThread == 0);
	Owner.Reset();
	CHECK(DestroyedOnThread == FPlatformTLS::GetCurrentThreadId());
}

TEST_CASE("TEOSGlobalThreadedCallback dispatch with a live owner invokes the lambda", EOS_THREADED_CALLBACK_TAG)
{
	std::atomic<uint32> DestroyedOnThread = 0;
	bool bLambdaCalled = false;

	TSharedPtr<FThreadedOwner> Owner = MakeShared<FThreadedOwner>(DestroyedOnThread);
	TUniquePtr<FThreadedTestCallback> CallbackObj = MakeUnique<FThreadedTestCallback>(Owner.ToWeakPtr());
	CallbackObj->CallbackLambda = [&bLambdaCalled](const EOS_Sessions_JoinSessionAcceptedCallbackInfo*)
	{
		bLambdaCalled = true;
	};

	EOS_Sessions_JoinSessionAcceptedCallbackInfo Notification = {};
	Notification.ClientData = CallbackObj.Get();
	CallbackObj->GetCallbackPtr()(&Notification);
	CHECK(bLambdaCalled);
}

TEST_CASE("TEOSGlobalThreadedCallback allows SDK listeners to queue game-thread teardown", EOS_THREADED_CALLBACK_TAG)
{
	std::atomic<uint32> DestroyedOnThread = 0;
	std::atomic<int32> Invocations = 0;
	bool bTeardownFinished = false;

	TSharedPtr<FThreadedOwner, ESPMode::ThreadSafe> Owner = MakeShared<FThreadedOwner, ESPMode::ThreadSafe>(DestroyedOnThread);
	TUniquePtr<FThreadedTestCallback> CallbackObj = MakeUnique<FThreadedTestCallback>(Owner.ToWeakPtr());
	CallbackObj->CallbackLambda = [&](const EOS_Sessions_JoinSessionAcceptedCallbackInfo*)
	{
		++Invocations;
		// Return to SDK dispatch before the game thread disables the callback and releases its owner.
		AsyncTask(ENamedThreads::GameThread, [&]()
		{
			CallbackObj->Disable();
			Owner.Reset();
			bTeardownFinished = true;
		});
	};

	const EOS_Sessions_OnJoinSessionAcceptedCallback SdkStoredFnPtr = CallbackObj->GetCallbackPtr();
	EOS_Sessions_JoinSessionAcceptedCallbackInfo Notification = {};
	Notification.ClientData = CallbackObj.Get();

	Async(EAsyncExecution::Thread, [&]() { SdkStoredFnPtr(&Notification); }).Wait();
	CHECK(!bTeardownFinished);
	CHECK(DestroyedOnThread == 0);

	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	CHECK(bTeardownFinished);
	CHECK(DestroyedOnThread == FPlatformTLS::GetCurrentThreadId());

	// Keep callback storage alive for a dispatch that definitely starts after Disable has returned.
	Async(EAsyncExecution::Thread, [&]() { SdkStoredFnPtr(&Notification); }).Wait();
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	CHECK(Invocations == 1);
}

#endif // WITH_EOS_SDK
