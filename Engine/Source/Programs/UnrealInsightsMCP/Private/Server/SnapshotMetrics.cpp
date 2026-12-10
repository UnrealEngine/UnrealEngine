// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SnapshotMetrics.h"

#include "TraceSession.h"

#include "Containers/StringView.h"
#include "TraceServices/Model/Metrics.h"
#include "TraceServices/Model/ObjectProvider.h"

namespace UE::InsightsMCP
{

namespace Private
{

static ESnapshotMetricUnit ToSnapshotMetricUnit(TraceServices::EMetricUnit Unit)
{
	switch (Unit)
	{
	case TraceServices::EMetricUnit::Count:
		return ESnapshotMetricUnit::Count;
	case TraceServices::EMetricUnit::Bytes:
		return ESnapshotMetricUnit::Bytes;
	case TraceServices::EMetricUnit::Enum:
		return ESnapshotMetricUnit::Enum;
	case TraceServices::EMetricUnit::Text:
		return ESnapshotMetricUnit::Text;
	}
	// A unit added to TraceServices later is shown as a plain number, as the metrics analyzer does for unknown runtime units.
	return ESnapshotMetricUnit::Count;
}

static FStringView GetMetricPrefix(FStringView Name)
{
	int32 DotIndex = INDEX_NONE;
	return Name.FindChar(TEXT('.'), DotIndex) ? Name.Left(DotIndex) : Name;
}

} // namespace Private

FObjectSnapshotMetrics CaptureSnapshotMetrics(const TraceServices::IObjectSnapshot& Snapshot, const TraceServices::IMetricsProvider* MetricsProvider)
{
	FObjectSnapshotMetrics Out;
	Out.SnapshotId = Snapshot.GetId();
	Out.StartTime = Snapshot.GetStartTime();
	Out.MetricsCollectionId = Snapshot.GetMetricsCollectionId();

	if (Out.MetricsCollectionId != 0)
	{
		const TraceServices::IMetricsCollection* Collection = MetricsProvider ? MetricsProvider->FindCollection(Out.MetricsCollectionId) : nullptr;
		if (Collection)
		{
			Out.CollectionStatus = ESnapshotMetricsCollectionStatus::Found;
			Out.CollectionReason = Collection->GetReason() ? Collection->GetReason() : TEXT("");
			for (const TraceServices::FMetricValue& Metric : Collection->GetMetrics())
			{
				FSnapshotMetric& Value = Out.Metrics.AddDefaulted_GetRef();
				Value.Name = Metric.Name;
				Value.Unit = Private::ToSnapshotMetricUnit(Metric.Unit);
				if (Value.Unit == ESnapshotMetricUnit::Text)
				{
					Value.TextValue = Metric.TextValue ? Metric.TextValue : TEXT("");
				}
				else
				{
					Value.IntValue = Metric.Value;
				}
			}
		}
		else
		{
			Out.CollectionStatus = ESnapshotMetricsCollectionStatus::NotFound;
		}
	}

	const auto AddComputed = [&Out](const TCHAR* Name, ESnapshotMetricUnit Unit, int64 IntValue, double SecondsValue)
	{
		Out.Metrics.RemoveAll([Name](const FSnapshotMetric& Metric)
		{
			return Metric.Name.Equals(Name, ESearchCase::IgnoreCase);
		});
		FSnapshotMetric& Value = Out.Metrics.AddDefaulted_GetRef();
		Value.Name = Name;
		Value.Unit = Unit;
		Value.IntValue = IntValue;
		Value.SecondsValue = SecondsValue;
		Value.bComputed = true;
	};

	const uint64 EstimatedSystemBytes = Snapshot.GetSystemMemoryBytesSum();
	const uint64 EstimatedVideoBytes = Snapshot.GetVideoMemoryBytesSum();
	AddComputed(TEXT("Snapshot.ObjectCount"), ESnapshotMetricUnit::Count, int64(Snapshot.GetObjectCount()), 0.0);
	AddComputed(TEXT("Snapshot.CaptureSeconds"), ESnapshotMetricUnit::Seconds, 0, Snapshot.GetEndTime() - Snapshot.GetStartTime());
	AddComputed(TEXT("Snapshot.EstimatedSystem"), ESnapshotMetricUnit::Bytes, int64(EstimatedSystemBytes), 0.0);
	AddComputed(TEXT("Snapshot.EstimatedVideo"), ESnapshotMetricUnit::Bytes, int64(EstimatedVideoBytes), 0.0);
	AddComputed(TEXT("Snapshot.EstimatedTotal"), ESnapshotMetricUnit::Bytes, int64(EstimatedSystemBytes + EstimatedVideoBytes), 0.0);

	Out.Metrics.Sort([](const FSnapshotMetric& A, const FSnapshotMetric& B)
	{
		const int32 PrefixOrder = Private::GetMetricPrefix(A.Name).Compare(Private::GetMetricPrefix(B.Name), ESearchCase::IgnoreCase);
		return PrefixOrder != 0 ? PrefixOrder < 0 : A.Name.Compare(B.Name, ESearchCase::IgnoreCase) < 0;
	});
	return Out;
}

} // namespace UE::InsightsMCP
