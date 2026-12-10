// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/EnumClassFlags.h"
#include "Trace/Trace.h"
#include "UObject/NameTypes.h"

#ifndef UE_TRACE_METRICS_ENABLED
#define UE_TRACE_METRICS_ENABLED UE_TRACE_MINIMAL_ENABLED
#endif // UE_TRACE_METRICS_ENABLED

namespace UE::Trace
{

/** Traced as a uint8; append new values only. */
enum class EMetricUnit : uint8
{
	Count = 0,
	Bytes = 1,
	Enum = 2,
};

} // namespace UE::Trace

#if UE_TRACE_METRICS_ENABLED

UE_TRACE_MINIMAL_CHANNEL_EXTERN(TraceMetricsChannel, CORE_API);

namespace UE::Trace
{

/** What a contributor reports through. Only valid during the contributor's call; do not keep it. */
struct FMetricsCollectionContext
{
	UE_NONCOPYABLE(FMetricsCollectionContext);

	FName GetReason() const { return Reason; }

	/**
	 * Names ("Group.Metric") are referenced by the viewer config, so do not rename them. Omit values that are not known
	 * rather than reporting 0.
	 */
	CORE_API void OutputMetric(FAnsiStringView Name, int64 Value, EMetricUnit Unit) const;
	CORE_API void OutputMetricText(FAnsiStringView Name, FStringView Value) const;

private:
	friend class FMetricsTrace;

	FMetricsCollectionContext(FName InReason, uint32 InCollectionId)
		: Reason(InReason)
		, CollectionId(InCollectionId)
	{
	}

	FName Reason;
	uint32 CollectionId;
};

using FMetricsContributor = TDelegate<void(const FMetricsCollectionContext&)>;

enum class EMetricsCollectFlags : uint8
{
	None = 0,
	/** Turns TraceMetricsChannel on for this collection only, if it is off. */
	EnableChannel = 1 << 0,
};
ENUM_CLASS_FLAGS(EMetricsCollectFlags);

/**
 * Point-in-time collections of named process-level metrics, traced on TraceMetricsChannel so they are available with
 * minimal tracing in Shipping. Callers store the id Collect returns in their own events; modules that own figures
 * register contributors, which report through the FMetricsCollectionContext they are called with.
 *
 * Game thread only; contributors run inside Collect. Collections do not nest, and contributor order is undefined.
 */
class FMetricsTrace
{
public:
	/**
	 * Calls the contributors registered for Reason and for every reason (NAME_None).
	 * @return The collection id to reference from other events, or 0 if TraceMetricsChannel is off or a collection is running.
	 */
	CORE_API static uint32 Collect(FName Reason, EMetricsCollectFlags Flags = EMetricsCollectFlags::None);

	/** Registers a contributor for one reason, or for every reason with NAME_None. */
	CORE_API static FDelegateHandle AddContributor(FName Reason, FMetricsContributor Contributor);
	CORE_API static void RemoveContributor(FDelegateHandle Handle);
};

} // namespace UE::Trace

#endif // UE_TRACE_METRICS_ENABLED
