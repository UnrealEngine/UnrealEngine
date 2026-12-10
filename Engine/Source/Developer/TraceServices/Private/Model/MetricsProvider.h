// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Templates/UniquePtr.h"

// TraceServices
#include "Common/ProviderLock.h"
#include "TraceServices/Model/Metrics.h"

namespace TraceServices
{

extern thread_local FProviderLock::FThreadLocalState GMetricsProviderLockState;

class FMetricsCollection : public IMetricsCollection
{
	friend class FMetricsProvider;

public:
	virtual uint32 GetId() const override { return Id; }
	virtual const TCHAR* GetReason() const override { return Reason; }
	virtual double GetStartTime() const override { return StartTime; }
	virtual double GetEndTime() const override { return EndTime; }
	virtual TConstArrayView<FMetricValue> GetMetrics() const override { return Metrics; }
	virtual const FMetricValue* FindMetric(FStringView Name) const override;

private:
	uint32 Id = 0;
	const TCHAR* Reason = TEXT("");
	double StartTime = 0.0;
	double EndTime = 0.0;
	TArray<FMetricValue> Metrics;
};

class FMetricsProvider : public IMetricsProvider, public IEditableProvider
{
public:
	FMetricsProvider() = default;
	virtual ~FMetricsProvider() = default;

	//////////////////////////////////////////////////
	// Read operations

	virtual void BeginRead() const override { Lock.BeginRead(GMetricsProviderLockState); }
	virtual void EndRead() const override { Lock.EndRead(GMetricsProviderLockState); }
	virtual void ReadAccessCheck() const override { Lock.ReadAccessCheck(GMetricsProviderLockState); }

	virtual uint32 GetNumCollections() const override;
	virtual void EnumerateCollections(TFunctionRef<bool(const IMetricsCollection&)> Callback) const override;
	virtual const IMetricsCollection* FindCollection(uint32 CollectionId) const override;

	//////////////////////////////////////////////////
	// Edit operations

	virtual void BeginEdit() const override { Lock.BeginWrite(GMetricsProviderLockState); }
	virtual void EndEdit() const override { Lock.EndWrite(GMetricsProviderLockState); }
	virtual void EditAccessCheck() const override { Lock.WriteAccessCheck(GMetricsProviderLockState); }

	/** Records the start of a collection; it is published once its end is also received. Reason must be persistent. */
	void BeginCollection(uint32 CollectionId, const TCHAR* Reason, double Time);
	/** Records the end of a collection; it is published once its start is also received. */
	void EndCollection(uint32 CollectionId, double Time);
	/**
	 * Adds a metric to a collection, or replaces the value of the one with the same name. Strings must come from the
	 * session string store. The collection may not have begun yet, or may already be published.
	 */
	void SetMetric(uint32 CollectionId, const FMetricValue& Metric);
	int32 DiscardIncompleteCollections();

private:
	struct FIncompleteCollection
	{
		TUniquePtr<FMetricsCollection> Collection;
		bool bHasBegin = false;
		bool bHasEnd = false;
	};

	FIncompleteCollection& FindOrAddIncompleteCollection(uint32 CollectionId);
	void PublishIfComplete(FIncompleteCollection& Incomplete);

	mutable FProviderLock Lock;

	TArray<TUniquePtr<FMetricsCollection>> Collections;
	TMap<uint32, int32> CollectionIndexById;
	TMap<uint32, FIncompleteCollection> IncompleteCollections;
};

} // namespace TraceServices
