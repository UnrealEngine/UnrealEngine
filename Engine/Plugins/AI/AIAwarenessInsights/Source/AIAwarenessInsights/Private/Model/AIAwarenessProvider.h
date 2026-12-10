// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Model/AIAwarenessTimeline.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "UObject/NameTypes.h"

/**
 * Owns the AIAwareness timeline for an analysis session.
 * Callers must hold a TraceServices::FAnalysisSessionReadScope (or EditScope when writing) on the owning session.
 */
class FAIAwarenessProvider : public TraceServices::IProvider
{
public:
	explicit FAIAwarenessProvider(TraceServices::IAnalysisSession& InSession);

	FAIAwarenessTimeline& EditTimeline();
	const FAIAwarenessTimeline& GetTimeline() const;

private:
	TraceServices::IAnalysisSession& Session;
	FAIAwarenessTimeline Timeline;
};

FName GetAIAwarenessProviderName();
const FAIAwarenessProvider* ReadAIAwarenessProvider(const TraceServices::IAnalysisSession& InSession);
