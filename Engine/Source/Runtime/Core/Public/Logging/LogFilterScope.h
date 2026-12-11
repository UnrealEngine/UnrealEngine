// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"

#if WITH_EDITORONLY_DATA || WITH_TESTS

namespace UE { class FLogRecord; }
namespace UE::Logging::Private { struct FLogFilters; }

namespace UE
{

/** What a log filter decides for a log record. */
enum class ELogFilterResult : uint8
{
	/** Log the record, unless another filter skips it. */
	Log,
	/** Skip the record. No other filter is asked, and it is not written to the log, to trace, or to any output device. */
	Skip,
};

/** The threads whose log records a log filter is asked about. */
enum class ELogFilterThreads : uint8
{
	/** The thread which constructs the scope, which must also destroy it. */
	Calling,
	/** Every thread. The filter is called on the thread which logs, and may be called on several threads at once. */
	All,
};

/**
 * Scope that asks a filter about every log record while it exists, and skips the records the filter says to skip.
 *
 * Filtering is not available for Fatal verbosity.
 * Filtering does not cover what is written directly to GLog, GWarn or another output device.
 * Everything else that passes through log macros (UE_LOGF and UE_LOGFMT and their variants and wrappers),
 * UE::Logging::DynamicLog, and UE::DispatchDynamicLogRecord is passed to the filter functions.
 *
 * Scopes may be nested and destroyed in any order.
 * Filters for the calling thread are asked, then the filters for every thread; and the most recent scope first in both.
 *
 * A record logged by a filter is not filtered. A filter must not construct or destroy a scope.
 * A filter must not wait for another thread that logs, because that thread can wait for the filter to return when
 * a scope for every thread is being constructed or destroyed.
 */
class FLogFilterScope
{
public:
	CORE_API explicit FLogFilterScope(ELogFilterThreads Threads, TNotNull<TUniqueFunction<ELogFilterResult (const FLogRecord& Record)>> Filter);
	CORE_API ~FLogFilterScope();

	FLogFilterScope(const FLogFilterScope&) = delete;
	FLogFilterScope& operator=(const FLogFilterScope&) = delete;

private:
	friend Logging::Private::FLogFilters;

	TUniqueFunction<ELogFilterResult (const FLogRecord& Record)> Filter;
	FLogFilterScope* Prev = nullptr;
	FLogFilterScope* Next = nullptr;
	ELogFilterThreads Threads;
	uint32 ThreadId;
};

} // UE

#endif // WITH_EDITORONLY_DATA || WITH_TESTS
