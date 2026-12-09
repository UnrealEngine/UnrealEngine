// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ObjectTrackingInsightsTraceModule.h"

#include "Analyzers/ObjectTrackingAnalyzer.h"
#include "Model/ObjectTrackingProvider.h"
#include "TraceServices/Model/AnalysisSession.h"

FName FObjectTrackingInsightsTraceModule::ModuleName(TEXT("TraceModule_ObjectTracking"));

void FObjectTrackingInsightsTraceModule::GetModuleInfo(TraceServices::FModuleInfo& OutModuleInfo)
{
	OutModuleInfo.Name = ModuleName;
	OutModuleInfo.DisplayName = TEXT("ObjectTracking");
}

void FObjectTrackingInsightsTraceModule::OnAnalysisBegin(TraceServices::IAnalysisSession& InSession)
{
	TSharedPtr<FObjectTrackingProvider> Provider = MakeShared<FObjectTrackingProvider>(InSession);
	InSession.AddProvider(GetObjectTrackingProviderName(), Provider);
	InSession.AddAnalyzer(new FObjectTrackingAnalyzer(InSession, *Provider));
}

void FObjectTrackingInsightsTraceModule::GetLoggers(TArray<const TCHAR*>& OutLoggers)
{
	OutLoggers.Add(TEXT("ObjectTracking"));
}

void FObjectTrackingInsightsTraceModule::GenerateReports(const TraceServices::IAnalysisSession& Session, const TCHAR* CmdLine, const TCHAR* OutputDirectory)
{
}
