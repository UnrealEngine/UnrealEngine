// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"

#include "Insights/Config.h"

namespace TraceServices { class IAnalysisSession; }

namespace UE::Insights::ObjectProfiler
{

extern TRACEINSIGHTS_API const FName ObjectProfilerExtenderFeatureName;
extern TRACEINSIGHTS_API const FName ObjectProfilerTabId;

struct FObjectProfilerExtenderTickParams
{
	FObjectProfilerExtenderTickParams(const TraceServices::IAnalysisSession* InAnalysisSession)
		: AnalysisSession(InAnalysisSession)
	{}

	const TraceServices::IAnalysisSession* AnalysisSession = nullptr;
	double CurrentTime = 0.0;
	float DeltaTime = 0.0f;
};

struct FOnSnapshotTreeRebuiltParams
{
	uint32 SnapshotId = 0;
	double RebuildDurationSeconds = 0.0;
};

class IObjectProfilerExtender : public IModularFeature
{
public:
	virtual ~IObjectProfilerExtender() = default;

	virtual void Tick(const FObjectProfilerExtenderTickParams& Params) {};

	/** Called after SObjectTableTreeView finishes a RebuildTree pass. */
	virtual void OnSnapshotTreeRebuilt(const FOnSnapshotTreeRebuiltParams& Params) {};
};

} // namespace UE::Insights::ObjectProfiler