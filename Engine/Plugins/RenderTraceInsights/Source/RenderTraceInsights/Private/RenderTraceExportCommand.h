// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Insights/IUnrealInsightsModule.h"

namespace UE
{
namespace RenderTraceInsights
{

// Handles the RenderTrace console commands, which can also be run headless, e.g.:
//     UnrealInsights.exe -OpenTraceFile=<trace> -NoUI -ExecOnAnalysisCompleteCmd="@=<file>.rsp"
// with "RenderTrace.ExportMaterialCacheTrace <db> -Quit" in the response file. -ExecOnAnalysisCompleteCmd strips quotes, so passing the
// command inline breaks paths with spaces. Don't combine the export with -AutoQuit: the application would exit when analysis completes,
// before the symbols are resolved.
class FRenderTraceExportCommand : public IInsightsComponent, public TSharedFromThis<FRenderTraceExportCommand>
{
public:
	virtual ~FRenderTraceExportCommand();

	//~ Begin IInsightsComponent interface
	virtual void Initialize(IUnrealInsightsModule& Module) override {}
	virtual void Shutdown() override;
	virtual void RegisterMajorTabs(IUnrealInsightsModule& InsightsModule) override {}
	virtual void UnregisterMajorTabs() override {}
	virtual bool Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;
	//~ End IInsightsComponent interface

private:
	struct FPendingExport
	{
		FString Filename;
		double StartTime = 0.0;
		double Timeout = 0.0;
		double NextProgressTime = 0.0;
		bool bQuitWhenDone = false;
	};

	bool Tick(float DeltaTime);
	void FinishExport(bool bSymbolsResolved);

	TOptional<FPendingExport> PendingExport;
	FTSTicker::FDelegateHandle TickerHandle;
};

} //namespace RenderTraceInsights
} //namespace UE
