// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionTraceModule.h"

#include "PerceptionTraceAnalyzer.h"
#include "PerceptionTraceProvider.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::VersePerception::Editor
{

const FName FPerceptionTraceModule::ModuleName("VersePerception");

void FPerceptionTraceModule::GetModuleInfo(TraceServices::FModuleInfo& OutModuleInfo)
{
	OutModuleInfo.Name = ModuleName;
	OutModuleInfo.DisplayName = TEXT("Verse Perception");
}

void FPerceptionTraceModule::OnAnalysisBegin(TraceServices::IAnalysisSession& Session)
{
	TSharedRef<FPerceptionTraceProvider> Provider = MakeShared<FPerceptionTraceProvider>();
	Session.AddProvider(FPerceptionTraceProvider::ProviderName, Provider, Provider);
	Session.AddAnalyzer(new FPerceptionTraceAnalyzer(*Provider));
}

void FPerceptionTraceModule::GetLoggers(TArray<const TCHAR*>& OutLoggers)
{
	OutLoggers.Add(UE::VersePerception::Trace::ChannelName);
}

} // namespace UE::VersePerception::Editor
