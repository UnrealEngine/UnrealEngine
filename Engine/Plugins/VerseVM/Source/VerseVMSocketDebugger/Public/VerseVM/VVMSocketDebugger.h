// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "HAL/Platform.h"

#include "SocketSubsystem.h"

#include <utility>

#define UE_API VERSEVMSOCKETDEBUGGER_API

#if WITH_VERSE_VM
namespace Verse
{
struct FIOContext;
}
#endif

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

#if WITH_VERSE_VM
	// Waits until a debug adapter has attached and configured its first breakpoints.  Without heap access, so that
	// garbage collector handshakes don't wait on this thread, along with anything waiting on them, e.g. attaching, which
	// this waits on.  A thread that scans its stack manually, e.g. the main thread, should also declare its stack empty
	// meanwhile, if so, so that collections can finish.
	UE_API void WaitForAttach(FIOContext) const;
#endif

private:
	bool bConstructed = false;

	explicit FDebuggerScope(bool bConstructed)
		: bConstructed(bConstructed)
	{
	}

	friend VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(ISocketSubsystem&, const FInternetAddr&);
	friend VERSEVMSOCKETDEBUGGER_API FDebuggerScope ListenTls(ISocketSubsystem&, const FInternetAddr&, int32& OutPort, TArray<uint8>& OutPreSharedKey);
	friend VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(const FString& Host, int32 Port);
	friend VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(int32 Port);
	friend VERSEVMSOCKETDEBUGGER_API FDebuggerScope ListenTls(int32 Port, TConstArrayView<uint8> PreSharedKey);
};

VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(ISocketSubsystem&, const FInternetAddr&);

// Like the above, but debug adapters must connect with TLS 1.2, authenticating with `OutPreSharedKey`, a key
// generated for this call.  Also sets `OutPort` to the port actually listened on, which differs from the port of the
// `FInternetAddr` when that port is 0 (i.e. ephemeral).  Fails if TLS is unavailable.  The outputs are left unchanged
// on failure.
VERSEVMSOCKETDEBUGGER_API FDebuggerScope ListenTls(ISocketSubsystem&, const FInternetAddr&, int32& OutPort, TArray<uint8>& OutPreSharedKey);

VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(const FString& Host, int32 Port);

VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen(int32 Port);

VERSEVMSOCKETDEBUGGER_API FDebuggerScope Listen();

// Like `Listen(int32 Port)`, but debug adapters must connect with TLS 1.2, authenticating with `PreSharedKey`, as with
// `ListenTls` above.  Fails if TLS is unavailable.  For testing the remote debugging path locally.
VERSEVMSOCKETDEBUGGER_API FDebuggerScope ListenTls(int32 Port, TConstArrayView<uint8> PreSharedKey);

VERSEVMSOCKETDEBUGGER_API FDebuggerScope ListenTls(TConstArrayView<uint8> PreSharedKey);
} // namespace Verse::SocketDebugger

#undef UE_API
