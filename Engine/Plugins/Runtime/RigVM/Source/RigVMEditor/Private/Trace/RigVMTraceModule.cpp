// Copyright Epic Games, Inc. All Rights Reserved.

#include "Trace/RigVMTraceModule.h"
#include "RigVMTraceProvider.h"
#include "RigVMTraceAnalyzer.h"
#include "TraceServices/Model/Frames.h"

#if RIGVM_TRACE_ENABLED

#define LOCTEXT_NAMESPACE "RigVMTraceModule"

FName FRigVMTraceModule::ModuleName("RigVM");

void FRigVMTraceModule::GetModuleInfo(TraceServices::FModuleInfo& OutModuleInfo)
{
	OutModuleInfo.Name = ModuleName;
	OutModuleInfo.DisplayName = TEXT("RigVM");
}

void FRigVMTraceModule::OnAnalysisBegin(TraceServices::IAnalysisSession& InSession)
{
	TSharedPtr<FRigVMTraceProvider> RigVMTraceProvider = MakeShared<FRigVMTraceProvider>(InSession);
	InSession.AddProvider(FRigVMTraceProvider::ProviderName, RigVMTraceProvider);
	InSession.AddAnalyzer(new FRigVMTraceAnalyzer(InSession, *RigVMTraceProvider));
}

void FRigVMTraceModule::GetLoggers(TArray<const TCHAR *>& OutLoggers)
{
	OutLoggers.Add(TEXT("RigVM"));
}

void FRigVMTraceModule::GenerateReports(const TraceServices::IAnalysisSession& Session, const TCHAR* CmdLine, const TCHAR* OutputDirectory)
{
}

void FRewindDebuggerForRigVM::Update(float DeltaTime, IRewindDebugger* RewindDebugger)
{
	if (RewindDebugger->IsPIESimulating() || RewindDebugger->GetRecordingDuration() == 0.0)
	{
		return;
	}
	
	if (const TraceServices::IAnalysisSession* Session = RewindDebugger->GetAnalysisSession())
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
		double CurrentTraceTime = RewindDebugger->CurrentTraceTime();
		
		if (CurrentTraceTime != LastTraceTime)
		{
			bool bRigVMTraceFound = false;

			const TraceServices::IFrameProvider& FrameProvider = TraceServices::ReadFrameProvider(*Session);
			TraceServices::FFrame Frame;

			if(FrameProvider.GetFrameFromTime(ETraceFrameType::TraceFrameType_Game, CurrentTraceTime, Frame))
			{
				if (const FRigVMTraceProvider* Provider = Session->ReadProvider<FRigVMTraceProvider>(FRigVMTraceProvider::ProviderName))
				{
					Provider->EnumerateExecuteTimelines([&bRigVMTraceFound, Frame](uint64 HostId, const FRigVMTraceProvider::ExecuteTimeline& TimelineData)
						{
							TimelineData.EnumerateEvents(Frame.StartTime, Frame.EndTime,
								[&bRigVMTraceFound, HostId](double InStartTime, double InEndTime, uint32 InDepth, const FRigVMTraceExecuteData& ExecuteData)
								{
									if (ExecuteData.HostId == HostId)
									{
										// todo: we want to make sure to update the host at this time.
										bRigVMTraceFound = true;
										return TraceServices::EEventEnumerate::Stop;
									}
									return TraceServices::EEventEnumerate::Continue;
								}
							);
						}
					);
				};
			}
			
			if (bRigVMTraceFound)
			{
				LastTraceTime = CurrentTraceTime;
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE

#endif