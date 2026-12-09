// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Trace/Analyzer.h"

namespace UE::VersePerception::Editor
{
	class FPerceptionTraceProvider;

	/** Routes the VersePerception logger's events into FPerceptionTraceProvider. */
	class FPerceptionTraceAnalyzer : public UE::Trace::IAnalyzer
	{
	public:
		/** Analyzes into InProvider. */
		explicit FPerceptionTraceAnalyzer(FPerceptionTraceProvider& InProvider);

		//~ Begin UE::Trace::IAnalyzer Interface
		virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
		virtual void OnAnalysisEnd() override {}
		virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override;
		//~ End UE::Trace::IAnalyzer Interface

	private:
		/** One route per VersePerception event. */
		enum : uint16
		{
			RouteId_Transition,
			RouteId_DetectionsReset,
			RouteId_Delivery,
			RouteId_Pose,
			RouteId_SightCone,
			RouteId_SpatialVolume,
			RouteId_ShapeCleared,
			RouteId_ParticipantLabel,
			RouteId_Awareness,
			RouteId_EngineNoise,
		};

		/** Provider the events are appended to. */
		FPerceptionTraceProvider& Provider;
	};
}
