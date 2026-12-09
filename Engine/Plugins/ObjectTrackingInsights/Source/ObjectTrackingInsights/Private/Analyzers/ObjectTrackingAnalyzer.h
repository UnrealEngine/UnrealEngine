// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Trace/Analyzer.h"

namespace TraceServices
{
	class IAnalysisSession;
}

class FObjectTrackingProvider;

class FObjectTrackingAnalyzer : public UE::Trace::IAnalyzer
{
public:
	FObjectTrackingAnalyzer(TraceServices::IAnalysisSession& InSession, FObjectTrackingProvider& InProvider);

	virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
	virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override;

private:
	enum : uint16
	{
		RouteId_WorldInfo,
		RouteId_WorldEnd,
		RouteId_ObjectDescription,
		RouteId_ObjectUpdate,
		RouteId_ObjectEvent,
		RouteId_ObjectDeactivation,
		RouteId_ObjectProperty
	};

	TraceServices::IAnalysisSession& Session;
	FObjectTrackingProvider& Provider;
};
