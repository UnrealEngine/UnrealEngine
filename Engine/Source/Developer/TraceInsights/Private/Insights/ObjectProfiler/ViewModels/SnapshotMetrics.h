// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace TraceServices
{
	class IAnalysisSession;
}

namespace UE::Insights::Metrics
{
	struct FMetricsViewInput;
}

namespace UE::Insights::ObjectProfiler
{

/**
 * Gets what the metrics view shows for a snapshot: the metrics collection taken with it, plus Snapshot.* values computed
 * from its objects. Returns false if the session has no such snapshot.
 */
bool GetSnapshotMetricsInput(const TraceServices::IAnalysisSession& Session, uint32 SnapshotId, Metrics::FMetricsViewInput& OutInput);

} // namespace UE::Insights::ObjectProfiler
