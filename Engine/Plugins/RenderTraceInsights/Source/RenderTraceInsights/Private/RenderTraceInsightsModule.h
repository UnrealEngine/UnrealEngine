// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Modules/ModuleInterface.h"

#include "RenderTraceModule.h"
#include "RenderTraceTimingViewExtender.h"

class FSpawnTabArgs;
class FTabManager;
class SDockTab;
struct FInsightsMajorTabExtender;

namespace UE
{
namespace RenderTraceInsights
{

class FRenderTraceExportCommand;
class SRenderTraceMaterialProxyView;
class SRenderTraceMaterialUpdateView;
class SRenderTraceUniformBufferView;
struct FRenderTraceLink;

class FRenderTraceInsightsModule : public IModuleInterface
{
public:
	static FRenderTraceInsightsModule& Get();

	//~ Begin IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface interface

private:
	void RegisterTimingProfilerTabs(FInsightsMajorTabExtender& Extender);
	TSharedRef<SDockTab> SpawnUniformBufferTab(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnMaterialProxyTab(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnMaterialUpdateTab(const FSpawnTabArgs& Args);
	void Navigate(const FRenderTraceLink& Link);

	FRenderTraceModule TraceModule;
	FRenderTraceTimingViewExtender TimingViewExtender;
	TSharedPtr<FRenderTraceExportCommand> ExportCommand;

	TWeakPtr<FTabManager> TimingProfilerTabManager;
	TWeakPtr<SRenderTraceUniformBufferView> UniformBufferView;
	TWeakPtr<SRenderTraceMaterialProxyView> MaterialProxyView;
	TWeakPtr<SRenderTraceMaterialUpdateView> MaterialUpdateView;
};

} //namespace RenderTraceInsights
} //namespace UE
