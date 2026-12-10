// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Trace/Analyzer.h"

class FAnimParityProvider;

namespace TraceServices
{
	class IAnalysisSession;
}

/** Reads the AnimParity frame markers, and the animation trace's mesh hierarchies, into the AnimParity provider. */
class FAnimParityAnalyzer : public UE::Trace::IAnalyzer
{
public:
	FAnimParityAnalyzer(TraceServices::IAnalysisSession& InSession, FAnimParityProvider& InProvider);

	//~ Begin IAnalyzer interface
	virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
	virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override;
	//~ End IAnalyzer interface

private:
	enum class ERouteId : uint16
	{
		FrameMarker,
		SkeletalMesh2,
		SkeletalMesh3,
	};

	TraceServices::IAnalysisSession& Session;
	FAnimParityProvider& Provider;
};
