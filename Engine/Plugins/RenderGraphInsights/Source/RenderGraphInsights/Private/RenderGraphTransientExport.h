// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Insights/IUnrealInsightsModule.h"

namespace UE
{
namespace RenderGraphInsights
{

/**
 * Console command 'RDGInsights.ExportTransientAllocations <CsvPath>': writes one CSV row per transient allocation of every graph
 * in the analysis session, with its memory range, offsets, cache hit, and acquire / discard passes.
 * Runs headless with -NoUI -ExecOnAnalysisCompleteCmd.
 */
class FRenderGraphTransientExport : public IInsightsComponent
{
public:
	//~ Begin IInsightsComponent interface
	virtual void Initialize(IUnrealInsightsModule& Module) override {}
	virtual void Shutdown() override {}
	virtual void RegisterMajorTabs(IUnrealInsightsModule& InsightsModule) override {}
	virtual void UnregisterMajorTabs() override {}
	virtual bool Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;
	//~ End IInsightsComponent interface
};

} //namespace RenderGraphInsights
} //namespace UE
