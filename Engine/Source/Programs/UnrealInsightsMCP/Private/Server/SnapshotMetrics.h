// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

struct FObjectSnapshotMetrics;

namespace TraceServices
{
	class IMetricsProvider;
	class IObjectSnapshot;
}

namespace UE::InsightsMCP
{

/**
 * What the editor's Snapshot Metrics window shows for a snapshot: the metrics collection traced with it plus the
 * Snapshot.* values computed from its objects, keyed by name case-insensitively with a computed value replacing a
 * traced one, and sorted by name prefix then name.
 *
 * Mirrors UE::Insights::ObjectProfiler::GetSnapshotMetricsInput (SnapshotMetrics.cpp) and
 * UE::Insights::Metrics::BuildMetricRows (MetricsTable.cpp) in TraceInsights, which this program can't link; a
 * Snapshot.* value added there needs adding here too.
 *
 * Call with the object provider's read lock held, and the metrics provider's when MetricsProvider is not null.
 */
[[nodiscard]] FObjectSnapshotMetrics CaptureSnapshotMetrics(const TraceServices::IObjectSnapshot& Snapshot, const TraceServices::IMetricsProvider* MetricsProvider);

} // namespace UE::InsightsMCP
