// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityTraceModule.h"

#include "AnimParityAnalyzer.h"
#include "AnimParityProvider.h"
#include "TraceServices/Model/AnalysisSession.h"

void FAnimParityTraceModule::GetModuleInfo(TraceServices::FModuleInfo& OutModuleInfo)
{
	static const FName ModuleName("AnimParity");
	OutModuleInfo.Name = ModuleName;
	OutModuleInfo.DisplayName = TEXT("AnimParity");
}

void FAnimParityTraceModule::OnAnalysisBegin(TraceServices::IAnalysisSession& InSession)
{
	const TSharedRef<FAnimParityProvider> Provider = MakeShared<FAnimParityProvider>(InSession);
	InSession.AddProvider(FAnimParityProvider::ProviderName, Provider);
	InSession.AddAnalyzer(new FAnimParityAnalyzer(InSession, *Provider));
}

void FAnimParityTraceModule::GetLoggers(TArray<const TCHAR*>& OutLoggers)
{
	OutLoggers.Add(TEXT("AnimParity"));
}
