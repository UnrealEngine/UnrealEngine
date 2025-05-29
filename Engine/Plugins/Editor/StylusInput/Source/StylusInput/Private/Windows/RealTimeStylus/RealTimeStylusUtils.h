// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <HAL/Platform.h>

#if PLATFORM_WINDOWS

#include <Containers/UnrealString.h>
#include <Misc/ScopeRWLock.h>
#include <Templates/SharedPointer.h>

namespace UE::StylusInput::Private::RealTimeStylus
{
	void LogCOMError(const FString& Preamble, HRESULT Result);

	inline bool Succeeded(const HRESULT Result, const FString& LogPreamble)
	{
		if (Result >= 0)
		{
			return true;
		}
		LogCOMError(LogPreamble, Result);
		return false;
	}

	inline bool Failed(const HRESULT Result, const FString& LogPreamble)
	{
		if (Result >= 0)
		{
			return false;
		}
		LogCOMError(LogPreamble, Result);
		return true;
	}
}

#endif
