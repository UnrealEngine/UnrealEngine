// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Async/Future.h"

bool FFutureState::WaitFor(const FTimespan& Duration) const
{
	if (CompletionEvent->Wait(Duration))
	{
		return true;
	}

	return false;
}

void FFutureState::MarkComplete()
{
	TUniqueFunction<void()> Continuation;
	{
		FScopeLock Lock(&Mutex);
		Continuation = MoveTemp(CompletionCallback);
		bComplete = true;
	}
	CompletionEvent->Trigger();

	if (Continuation)
	{
		Continuation();
	}
}

#if DO_CHECK

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnFutureResultAlreadySet()
{
	FDebug::AssertFailed("!IsComplete()", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("The result of a future was already set."));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnInvalidFutureState()
{
	FDebug::AssertFailed("State.IsValid()", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("The future has an invalid state. It is uninitialized or was moved to another instance."));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnBrokenPromise()
{
	FDebug::AssertFailed("State->IsComplete()", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("The promise was destroyed without its result being set."));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnFutureAlreadyRetrieved()
{
	FDebug::AssertFailed("!bFutureRetrieved", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("The future of this promise was already retrieved."));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnInvalidPromiseState()
{
	FDebug::AssertFailed("State.IsValid()", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("The promise has an invalid state. It was moved to another instance."));
}

#endif // DO_CHECK
