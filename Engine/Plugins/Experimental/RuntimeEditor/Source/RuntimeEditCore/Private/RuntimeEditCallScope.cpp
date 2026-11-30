// Copyright Epic Games, Inc. All Rights Reserved.

#include "RuntimeEditCore/RuntimeEditCallScope.h"

#include "HAL/PlatformTLS.h"
#include "Misc/AssertionMacros.h"
#include "RuntimeEditCoreLog.h"

namespace UE::RuntimeEdit
{
	namespace Private
	{
		static thread_local const FCallScope* CurrentCallScope = nullptr;
	}

	FCallScope::FCallScope(const FRuntimeEditRequester& InRequester)
		: Requester(InRequester)
		, Previous(Private::CurrentCallScope)
		, OpeningThreadId(FPlatformTLS::GetCurrentThreadId())
	{
		Private::CurrentCallScope = this;
	}

	FCallScope::~FCallScope()
	{
		UE_CLOGF(FPlatformTLS::GetCurrentThreadId() != OpeningThreadId, LogRuntimeEdit, Fatal, "FCallScope closed on another thread than the one that opened it, which would keep pointing at it.");

		if (Private::CurrentCallScope == this)
		{
			Private::CurrentCallScope = Previous;
			return;
		}

		ensureMsgf(false, TEXT("FCallScope closed out of order."));
		Private::CurrentCallScope = nullptr;
	}

	TOptional<FRuntimeEditRequester> FCallScope::Capture()
	{
		if (const FCallScope* Scope = Private::CurrentCallScope)
		{
			return Scope->Requester;
		}
		return {};
	}
}
