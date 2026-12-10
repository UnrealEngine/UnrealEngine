// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
