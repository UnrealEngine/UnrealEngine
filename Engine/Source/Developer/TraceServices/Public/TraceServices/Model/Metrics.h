// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

// TraceServices
#include "TraceServices/Model/AnalysisSession.h"

namespace TraceServices
{

/** Numeric values match UE::Trace::EMetricUnit; add new runtime units here and map them in the analyzer. Text marks text metrics. */
enum class EMetricUnit : uint8
{
	Count = 0,
	Bytes = 1,
	Enum = 2,
	Text = 255,
};

struct FMetricValue
{
	/** Dotted name, "Group.Metric". Persistent for the lifetime of the session. */
	const TCHAR* Name = nullptr;
	int64 Value = 0;
	/** Set only when Unit is Text. Persistent for the lifetime of the session. */
	const TCHAR* TextValue = nullptr;
	EMetricUnit Unit = EMetricUnit::Count;
};

class IMetricsCollection
{
public:
	virtual ~IMetricsCollection() = default;

	virtual uint32 GetId() const = 0;
	/** Why the collection was requested, e.g. "MemorySnapshot". Persistent for the lifetime of the session. */
	virtual const TCHAR* GetReason() const = 0;
	virtual double GetStartTime() const = 0;
	virtual double GetEndTime() const = 0;
	/**
	 * Metrics in the order they were first traced. Metrics that arrive after the collection ended still add or update
	 * entries, so the view is valid only under the current read lock.
	 */
	virtual TConstArrayView<FMetricValue> GetMetrics() const = 0;
	/** The resulting pointer is valid only under the current read lock. */
	virtual const FMetricValue* FindMetric(FStringView Name) const = 0;
};

class IMetricsProvider : public IProvider
{
public:
	virtual ~IMetricsProvider() = default;

	virtual void BeginRead() const override = 0;
	virtual void EndRead() const override = 0;
	virtual void ReadAccessCheck() const override = 0;

	virtual uint32 GetNumCollections() const = 0;

	/**
	 * Enumerates the completed collections in the order they ended.
	 * The enumeration stops if the callback returns false.
	 */
	virtual void EnumerateCollections(TFunctionRef<bool(const IMetricsCollection&)> Callback) const = 0;

	/**
	 * Finds a completed collection by the id traced by the runtime.
	 * The resulting pointer is valid only under the current read lock.
	 */
	virtual const IMetricsCollection* FindCollection(uint32 CollectionId) const = 0;
};

TRACESERVICES_API FName GetMetricsProviderName();
TRACESERVICES_API const IMetricsProvider* ReadMetricsProvider(const IAnalysisSession& Session);

} // namespace TraceServices
