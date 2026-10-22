// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetricsModule.h"

#include "Analyzers/MetricsTraceAnalysis.h"
#include "Model/MetricsProvider.h"

namespace TraceServices
{

void FMetricsModule::GetModuleInfo(FModuleInfo& OutModuleInfo)
{
	static const FName MetricsModuleName("TraceModule_Metrics");

	OutModuleInfo.Name = MetricsModuleName;
	OutModuleInfo.DisplayName = TEXT("Metrics");
}

void FMetricsModule::OnAnalysisBegin(IAnalysisSession& Session)
{
	TSharedPtr<FMetricsProvider> MetricsProvider = MakeShared<FMetricsProvider>();
	Session.AddProvider(GetMetricsProviderName(), MetricsProvider, MetricsProvider);
	Session.AddAnalyzer(new FMetricsAnalyzer(Session, *MetricsProvider));
}

} // namespace TraceServices
