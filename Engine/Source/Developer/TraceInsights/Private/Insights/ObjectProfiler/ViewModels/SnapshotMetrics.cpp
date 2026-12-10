// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SnapshotMetrics.h"

// TraceServices
#include "Common/ProviderLock.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/ObjectProvider.h"

// TraceInsights
#include "Insights/Metrics/ViewModels/MetricsTable.h"
#include "Insights/Metrics/Widgets/SMetricsCollectionView.h"

namespace UE::Insights::ObjectProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

bool GetSnapshotMetricsInput(const TraceServices::IAnalysisSession& Session, uint32 SnapshotId, Metrics::FMetricsViewInput& OutInput)
{
	using Metrics::EMetricFormat;
	using Metrics::FExtraMetric;

	const TraceServices::IObjectProvider* ObjectProvider = TraceServices::ReadObjectProvider(Session);
	if (!ObjectProvider)
	{
		return false;
	}

	TraceServices::FProviderReadScopeLock ProviderReadScope(*ObjectProvider);
	const TraceServices::IObjectSnapshot* Snapshot = ObjectProvider->GetSnapshot(SnapshotId);
	if (!Snapshot)
	{
		return false;
	}

	OutInput.CollectionId = Snapshot->GetMetricsCollectionId();

	const uint64 EstimatedSystemBytes = Snapshot->GetSystemMemoryBytesSum();
	const uint64 EstimatedVideoBytes = Snapshot->GetVideoMemoryBytesSum();

	OutInput.ExtraMetrics.Add(FExtraMetric{ TEXT("Snapshot.ObjectCount"), double(Snapshot->GetObjectCount()), EMetricFormat::Count });
	OutInput.ExtraMetrics.Add(FExtraMetric{ TEXT("Snapshot.CaptureSeconds"), Snapshot->GetEndTime() - Snapshot->GetStartTime(), EMetricFormat::Seconds });
	OutInput.ExtraMetrics.Add(FExtraMetric{ TEXT("Snapshot.EstimatedSystem"), double(EstimatedSystemBytes), EMetricFormat::Bytes });
	OutInput.ExtraMetrics.Add(FExtraMetric{ TEXT("Snapshot.EstimatedVideo"), double(EstimatedVideoBytes), EMetricFormat::Bytes });
	OutInput.ExtraMetrics.Add(FExtraMetric{ TEXT("Snapshot.EstimatedTotal"), double(EstimatedSystemBytes + EstimatedVideoBytes), EMetricFormat::Bytes });
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler
