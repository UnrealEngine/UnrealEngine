// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAwarenessInsightsTraceModule.h"

#include "Analyzers/AIAwarenessAnalyzer.h"
#include "Model/AIAwarenessProvider.h"
#include "TraceServices/Model/AnalysisSession.h"

FName FAIAwarenessInsightsTraceModule::ModuleName(TEXT("TraceModule_AIAwareness"));

void FAIAwarenessInsightsTraceModule::GetModuleInfo(TraceServices::FModuleInfo& OutModuleInfo)
{
	OutModuleInfo.Name = ModuleName;
	OutModuleInfo.DisplayName = TEXT("AIAwareness");
}

void FAIAwarenessInsightsTraceModule::OnAnalysisBegin(TraceServices::IAnalysisSession& InSession)
{
	TSharedPtr<FAIAwarenessProvider> Provider = MakeShared<FAIAwarenessProvider>(InSession);
	InSession.AddProvider(GetAIAwarenessProviderName(), Provider);
	InSession.AddAnalyzer(new FAIAwarenessAnalyzer(InSession, *Provider));
}

void FAIAwarenessInsightsTraceModule::GetLoggers(TArray<const TCHAR*>& OutLoggers)
{
	OutLoggers.Add(TEXT("AIAwareness"));
}
