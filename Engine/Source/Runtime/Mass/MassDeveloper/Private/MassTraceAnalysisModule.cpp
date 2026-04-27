// Copyright Epic Games, Inc. All Rights Reserved.

#if UE_MASS_TRACE_ANALYSIS_ENABLED
#include "MassTraceAnalysisModule.h"
#include "Trace/MassTraceTypes.h"

namespace UE::Mass::Trace
{

void FAnalysisModule::OnAnalysisBegin(TraceServices::IAnalysisSession& InSession)
{
	SetupMassTraceAnalysis(InSession);
}

void FAnalysisModule::GetModuleInfo(TraceServices::FModuleInfo& OutModuleInfo)
{
	OutModuleInfo.Name = TEXT("MassProvider");
	OutModuleInfo.DisplayName = TEXT("Mass");
}

void FAnalysisModule::GetLoggers(TArray<const TCHAR*>& OutLoggers)
{
	OutLoggers.Add(TEXT("MassTrace"));
}

} // namespace UE::Mass::Trace

#endif //UE_MASS_TRACE_ANALYSIS_ENABLED
