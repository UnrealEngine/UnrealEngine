// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#include "SocketSubsystem.h"

#include <utility>

#define UE_API VERSEVMSOCKETDEBUGGER_API

namespace Verse::SocketDebugger
{
// The socket debugger must be destroyed inside `main`.  `FAttachState`
// accomplishes this.
struct FDebuggerScope
{
	AUTORTFM_ENABLE FDebuggerScope() = default;

	FDebuggerScope(const FDebuggerScope&) = delete;

	AUTORTFM_ENABLE FDebuggerScope(FDebuggerScope&& Right)
		: bConstructed(Right.bConstructed)
	{
		Right.bConstructed = false;
	}

	AUTORTFM_DISABLE FDebuggerScope& operator=(FDebuggerScope Right)
	{
		Swap(Right);
		return *this;
	}

	AUTORTFM_DISABLE void Swap(FDebuggerScope& Right)
	{
		using std::swap;
		swap(bConstructed, Right.bConstructed);
	}

	AUTORTFM_ENABLE UE_API ~FDebuggerScope();

	AUTORTFM_ENABLE explicit operator bool() const
	{
		return bConstructed;
	}

private:
	bool bConstructed = false;

	explicit FDebuggerScope(bool bConstructed)
		: bConstructed(bConstructed)
	{
	}

	friend VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(ISocketSubsystem&, const FInternetAddr&, TFunction<bool(const FString&)> IsValidUserSessionIdToken);
	friend VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(ISocketSubsystem&, const FInternetAddr&, TFunction<bool(const FString&)> IsValidUserSessionIdToken, int32& OutPort);
	friend VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(const FString& Host, int32 Port, TFunction<bool(const FString&)> IsValidUserSessionIdToken);
	friend VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(int32 Port);
	friend VERSEVMSOCKETDEBUGGER_API FDebuggerScope WaitForAttach(int32 Port);
};

VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(ISocketSubsystem&, const FInternetAddr&, TFunction<bool(const FString&)> IsValidUserSessionIdToken);

// Like the above, but also sets `OutPort` to the port actually listened on, which differs from the port of the
// `FInternetAddr` when that port is 0 (i.e. ephemeral).  `OutPort` is left unchanged on failure.
VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(ISocketSubsystem&, const FInternetAddr&, TFunction<bool(const FString&)> IsValidUserSessionIdToken, int32& OutPort);

VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(const FString& Host, int32 Port, TFunction<bool(const FString&)> IsValidUserSessionIdToken);

VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(int32 Port);

VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen();

VERSEVMSOCKETDEBUGGER_API FDebuggerScope WaitForAttach(int32 Port);

VERSEVMSOCKETDEBUGGER_API FDebuggerScope WaitForAttach();
} // namespace Verse::SocketDebugger

#undef UE_API
