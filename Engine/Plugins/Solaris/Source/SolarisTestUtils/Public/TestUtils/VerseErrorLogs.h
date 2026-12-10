// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/ArrayView.h"
#include "Logging/LogCategory.h"
#include "Logging/LogVerbosity.h"
#include "CoreGlobals.h"  // for LogScript
#include "VerseVM/VVMRuntimeError.h"  // for LogVerseRuntime

class FVerseErrorLogs
{
public:
	static void Suppress()
	{
#if !NO_LOGGING
		for (const LogToSuppress& Entry : GetLogsToSuppress())
		{
			Entry.LogCategory->SetVerbosity(::ELogVerbosity::Fatal);
		}
#endif
	}

	static void Unsuppress()
	{
#if !NO_LOGGING
		for (const LogToSuppress& Entry : GetLogsToSuppress())
		{
			Entry.LogCategory->SetVerbosity(Entry.OriginalVerbosity);
		}
#endif
	}

private:
#if !NO_LOGGING
	struct LogToSuppress
	{
		FLogCategoryBase* LogCategory;
		::ELogVerbosity::Type OriginalVerbosity;
	};

	static TArrayView<const LogToSuppress> GetLogsToSuppress()
	{
		static const LogToSuppress SuppressedLogs[] =
		{
			{&LogScript,       LogScript.GetVerbosity()},
			{&LogVerseRuntime, LogVerseRuntime.GetVerbosity()},
		};
		return SuppressedLogs;
	}
#endif
};
