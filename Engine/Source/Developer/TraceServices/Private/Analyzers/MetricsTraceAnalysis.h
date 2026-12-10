// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Trace/Analyzer.h"

namespace TraceServices
{

class IAnalysisSession;
class FMetricsProvider;

/** Analyzes the Metrics.* events traced by UE::Trace::FMetricsTrace. */
class FMetricsAnalyzer : public UE::Trace::IAnalyzer
{
private:
	enum : uint16
	{
		RouteId_BeginCollection,
		RouteId_EndCollection,
		RouteId_Metric,
		RouteId_MetricText,
	};

public:
	FMetricsAnalyzer(IAnalysisSession& InSession, FMetricsProvider& InProvider);
	virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
	virtual void OnAnalysisEnd() override;
	virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override;

private:
	IAnalysisSession& Session;
	FMetricsProvider& Provider;

	uint32 NumWarnings = 0;
	static constexpr uint32 MaxWarningMessages = 100;
};

} // namespace TraceServices
