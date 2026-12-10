// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetricsProvider.h"

#include "Math/UnrealMathUtility.h"

namespace TraceServices
{

thread_local FProviderLock::FThreadLocalState GMetricsProviderLockState;

////////////////////////////////////////////////////////////////////////////////////////////////////

const FMetricValue* FMetricsCollection::FindMetric(FStringView Name) const
{
	return Metrics.FindByPredicate([Name](const FMetricValue& Metric)
		{
			return Name.Equals(Metric.Name, ESearchCase::CaseSensitive);
		});
}

////////////////////////////////////////////////////////////////////////////////////////////////////

uint32 FMetricsProvider::GetNumCollections() const
{
	ReadAccessCheck();
	return uint32(Collections.Num());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMetricsProvider::EnumerateCollections(TFunctionRef<bool(const IMetricsCollection&)> Callback) const
{
	ReadAccessCheck();
	for (const TUniquePtr<FMetricsCollection>& Collection : Collections)
	{
		if (!Callback(*Collection))
		{
			break;
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const IMetricsCollection* FMetricsProvider::FindCollection(uint32 CollectionId) const
{
	ReadAccessCheck();
	const int32* CollectionIndex = CollectionIndexById.Find(CollectionId);
	return CollectionIndex ? Collections[*CollectionIndex].Get() : nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMetricsProvider::BeginCollection(uint32 CollectionId, const TCHAR* Reason, double Time)
{
	EditAccessCheck();
	FIncompleteCollection& Incomplete = FindOrAddIncompleteCollection(CollectionId);
	Incomplete.Collection->Reason = Reason ? Reason : TEXT("");
	Incomplete.Collection->StartTime = Time;
	Incomplete.bHasBegin = true;
	PublishIfComplete(Incomplete);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMetricsProvider::EndCollection(uint32 CollectionId, double Time)
{
	EditAccessCheck();
	FIncompleteCollection& Incomplete = FindOrAddIncompleteCollection(CollectionId);
	Incomplete.Collection->EndTime = Time;
	Incomplete.bHasEnd = true;
	PublishIfComplete(Incomplete);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMetricsProvider::SetMetric(uint32 CollectionId, const FMetricValue& Metric)
{
	EditAccessCheck();
	check(Metric.Name);

	const int32* CollectionIndex = CollectionIndexById.Find(CollectionId);
	FMetricsCollection& Collection = CollectionIndex ? *Collections[*CollectionIndex] : *FindOrAddIncompleteCollection(CollectionId).Collection;

	const TCHAR* Name = Metric.Name;
	FMetricValue* ExistingMetric = Collection.Metrics.FindByPredicate([Name](const FMetricValue& Other)
		{
			return Other.Name == Name;
		});
	if (ExistingMetric)
	{
		*ExistingMetric = Metric;
	}
	else
	{
		Collection.Metrics.Add(Metric);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

int32 FMetricsProvider::DiscardIncompleteCollections()
{
	EditAccessCheck();
	const int32 NumDiscarded = IncompleteCollections.Num();
	IncompleteCollections.Reset();
	return NumDiscarded;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FMetricsProvider::FIncompleteCollection& FMetricsProvider::FindOrAddIncompleteCollection(uint32 CollectionId)
{
	FIncompleteCollection& Incomplete = IncompleteCollections.FindOrAdd(CollectionId);
	if (!Incomplete.Collection)
	{
		Incomplete.Collection = MakeUnique<FMetricsCollection>();
		Incomplete.Collection->Id = CollectionId;
	}
	return Incomplete;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMetricsProvider::PublishIfComplete(FIncompleteCollection& Incomplete)
{
	if (!Incomplete.bHasBegin || !Incomplete.bHasEnd)
	{
		return;
	}

	const uint32 CollectionId = Incomplete.Collection->Id;
	Incomplete.Collection->EndTime = FMath::Max(Incomplete.Collection->EndTime, Incomplete.Collection->StartTime);
	CollectionIndexById.Add(CollectionId, Collections.Num());
	Collections.Add(MoveTemp(Incomplete.Collection));
	IncompleteCollections.Remove(CollectionId);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FName GetMetricsProviderName()
{
	static const FName Name("MetricsProvider");
	return Name;
}

const IMetricsProvider* ReadMetricsProvider(const IAnalysisSession& Session)
{
	return Session.ReadProvider<IMetricsProvider>(GetMetricsProviderName());
}

} // namespace TraceServices
