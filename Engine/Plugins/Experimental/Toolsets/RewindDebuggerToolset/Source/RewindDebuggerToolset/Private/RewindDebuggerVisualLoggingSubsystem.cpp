// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RewindDebuggerVisualLoggingSubsystem.h"

#include "Common/ProviderLock.h"
#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "IGameplayProvider.h"
#include "IRewindDebugger.h"
#include "IVisualLoggerProvider.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Math/NumericLimits.h"
#include "Subsystems/SubsystemCollection.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "VisualLogger/VisualLoggerTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RewindDebuggerVisualLoggingSubsystem)

namespace UE::RewindDebuggerVisualLogging::Private
{
	constexpr int32 MaxEntriesPerResult = 10000;

	// copy of FVisualLoggerProvider::ProviderName (RewindDebuggerVLog/Private/VisualLoggerProvider.cpp), which RewindDebuggerVLog keeps private
	const FName VisualLoggerProviderName(TEXT("VisualLoggerProvider"));

	// the session ListSessions last named and its id; game thread only
	TWeakPtr<const TraceServices::IAnalysisSession> NamedSession;
	FGuid NamedSessionId;

	bool bEnableToolset = true;

	void OnEnableToolsetChanged(IConsoleVariable* Variable)
	{
		if (!GEditor)
		{
			return;
		}

		if (URewindDebuggerVisualLoggingSubsystem* Subsystem = GEditor->GetEditorSubsystem<URewindDebuggerVisualLoggingSubsystem>())
		{
			Subsystem->SetToolsetEnabled(Variable->GetBool());
		}
	}

	FAutoConsoleVariableRef CVarEnableToolset(
		TEXT("RewindDebuggerToolset.VisualLogging.Enable"),
		bEnableToolset,
		TEXT("Enable or disable the RewindDebugger visual logging toolset registration. "
			"When disabled, its tools will not appear in the MCP tool list."),
		FConsoleVariableDelegate::CreateStatic(&OnEnableToolsetChanged),
		ECVF_Default);

	TSharedPtr<const TraceServices::IAnalysisSession> GetCurrentSession()
	{
		const IRewindDebugger* Debugger = IRewindDebugger::Instance();
		return Debugger ? Debugger->GetAnalysisSessionAsShared() : nullptr;
	}

	/** The current session when SessionId names it; raises and returns null otherwise. */
	TSharedPtr<const TraceServices::IAnalysisSession> ResolveSession(const TCHAR* FunctionName, const FGuid& SessionId)
	{
		TSharedPtr<const TraceServices::IAnalysisSession> Session = GetCurrentSession();
		if (!Session)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s: the Rewind Debugger has no analysis session; start a recording or open a trace with RewindDebuggerToolset, then call ListSessions."), FunctionName));
			return nullptr;
		}

		if (!SessionId.IsValid() || SessionId != NamedSessionId || NamedSession.Pin() != Session)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s: session %s is not the Rewind Debugger's analysis session; call ListSessions for the current one."), FunctionName, *SessionId.ToString()));
			return nullptr;
		}

		return Session;
	}
}

void URewindDebuggerVisualLoggingSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UToolsetRegistrySubsystem>();
	SetToolsetEnabled(UE::RewindDebuggerVisualLogging::Private::bEnableToolset);
}

void URewindDebuggerVisualLoggingSubsystem::Deinitialize()
{
	SetToolsetEnabled(false);
	Super::Deinitialize();
}

void URewindDebuggerVisualLoggingSubsystem::SetToolsetEnabled(bool bEnabled)
{
	// RegisterToolsetClass returns void and can bail without registering, so the flag is read back rather than assumed
	if (bEnabled && !bToolsetRegistered)
	{
		UToolsetRegistry::RegisterToolsetClass(URewindDebuggerVisualLoggingSubsystem::StaticClass());
		bToolsetRegistered = UToolsetRegistry::IsToolsetClassRegistered(URewindDebuggerVisualLoggingSubsystem::StaticClass());
	}
	else if (!bEnabled && bToolsetRegistered)
	{
		UToolsetRegistry::UnregisterToolsetClass(URewindDebuggerVisualLoggingSubsystem::StaticClass());
		bToolsetRegistered = UToolsetRegistry::IsToolsetClassRegistered(URewindDebuggerVisualLoggingSubsystem::StaticClass());
	}
}

bool URewindDebuggerVisualLoggingSubsystem::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}

TArray<FRewindDebuggerVisualLogSession> URewindDebuggerVisualLoggingSubsystem::ListSessions()
{
	using namespace UE::RewindDebuggerVisualLogging::Private;

	TArray<FRewindDebuggerVisualLogSession> Sessions;
	const IRewindDebugger* Debugger = IRewindDebugger::Instance();
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = GetCurrentSession();
	if (!Session)
	{
		return Sessions;
	}

	if (NamedSession.Pin() != Session)
	{
		NamedSession = Session;
		NamedSessionId = FGuid::NewGuid();
	}

	FRewindDebuggerVisualLogSession& Info = Sessions.AddDefaulted_GetRef();
	Info.SessionId = NamedSessionId;
	Info.Name = Session->GetName();
	Info.bIsTraceFile = Debugger->IsAnalyzingTraceFile();
	Info.bIsRecording = Debugger->IsRecording();
	Info.bIsAnalysisComplete = Session->IsAnalysisComplete();
	return Sessions;
}

TArray<FRewindDebuggerVisualLogObject> URewindDebuggerVisualLoggingSubsystem::GetVisualLogObjects(const FGuid& SessionId)
{
	using namespace UE::RewindDebuggerVisualLogging::Private;

	TArray<FRewindDebuggerVisualLogObject> Objects;
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = ResolveSession(TEXT("GetVisualLogObjects"), SessionId);
	if (!Session)
	{
		return Objects;
	}

	const IGameplayProvider* GameplayProvider = Session->ReadProvider<IGameplayProvider>("GameplayProvider");
	const IVisualLoggerProvider* VisualLoggerProvider = Session->ReadProvider<IVisualLoggerProvider>(VisualLoggerProviderName);
	if (!GameplayProvider || !VisualLoggerProvider)
	{
		return Objects;
	}

	TraceServices::FProviderReadScopeLock GameplayReadScope(*GameplayProvider);
	TraceServices::FProviderReadScopeLock VisualLoggerReadScope(*VisualLoggerProvider);

	// the provider keys timelines by owner id but does not enumerate the ids, so every traced object is probed
	GameplayProvider->EnumerateObjects([GameplayProvider, VisualLoggerProvider, &Objects](const FObjectInfo& ObjectInfo)
	{
		const uint64 ObjectId = ObjectInfo.GetUObjectId();
		VisualLoggerProvider->ReadVisualLogEntryTimeline(ObjectId, [GameplayProvider, &ObjectInfo, ObjectId, &Objects](const IVisualLoggerProvider::VisualLogEntryTimeline& Timeline)
		{
			const uint64 NumEvents = Timeline.GetEventCount();
			if (NumEvents == 0)
			{
				return;
			}

			FRewindDebuggerVisualLogObject& Object = Objects.AddDefaulted_GetRef();
			Object.ObjectId = static_cast<int64>(ObjectId);
			Object.Name = ObjectInfo.Name ? ObjectInfo.Name : TEXT("");
			const FClassInfo* ClassInfo = GameplayProvider->FindClassInfo(ObjectInfo.ClassId);
			Object.ClassName = ClassInfo && ClassInfo->Name ? ClassInfo->Name : TEXT("");
			Object.NumEntries = static_cast<int32>(FMath::Min<uint64>(NumEvents, TNumericLimits<int32>::Max()));
			Object.FirstTime = Timeline.GetEvent(0).TimeStamp;
			Object.LastTime = Timeline.GetEvent(NumEvents - 1).TimeStamp;
		});
	});

	return Objects;
}

FRewindDebuggerVisualLogEntriesResult URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(
	const FGuid& SessionId, const int64 ObjectId, const double StartTime, const double EndTime, const int32 SkipCount)
{
	using namespace UE::RewindDebuggerVisualLogging::Private;

	FRewindDebuggerVisualLogEntriesResult Result;
	if (!FMath::IsFinite(StartTime) || !FMath::IsFinite(EndTime) || StartTime > EndTime)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetVisualLogEntries: StartTime (%f) must not be greater than EndTime (%f), and both must be finite."), StartTime, EndTime));
		return Result;
	}

	if (SkipCount < 0)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("GetVisualLogEntries: SkipCount (%d) must not be negative."), SkipCount));
		return Result;
	}

	const TSharedPtr<const TraceServices::IAnalysisSession> Session = ResolveSession(TEXT("GetVisualLogEntries"), SessionId);
	if (!Session)
	{
		return Result;
	}

	const IGameplayProvider* GameplayProvider = Session->ReadProvider<IGameplayProvider>("GameplayProvider");
	if (!GameplayProvider)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetVisualLogEntries: object %lld is not in the session, which recorded no objects."), ObjectId));
		return Result;
	}

	const uint64 TraceObjectId = static_cast<uint64>(ObjectId);
	bool bObjectKnown = false;
	{
		TraceServices::FProviderReadScopeLock GameplayReadScope(*GameplayProvider);
		bObjectKnown = GameplayProvider->FindObjectInfo(TraceObjectId) != nullptr;
	}
	if (!bObjectKnown)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetVisualLogEntries: object %lld is not in the session; GetVisualLogObjects lists the objects with entries."), ObjectId));
		return Result;
	}

	const IVisualLoggerProvider* VisualLoggerProvider = Session->ReadProvider<IVisualLoggerProvider>(VisualLoggerProviderName);
	if (!VisualLoggerProvider)
	{
		return Result;
	}

	int32 NumToSkip = SkipCount;
	TraceServices::FProviderReadScopeLock VisualLoggerReadScope(*VisualLoggerProvider);
	VisualLoggerProvider->ReadVisualLogEntryTimeline(TraceObjectId,
		[StartTime, EndTime, &NumToSkip, &Result](const IVisualLoggerProvider::VisualLogEntryTimeline& Timeline)
	{
		// the timeline is keyed by trace time, the arguments are recording time, so the whole timeline is filtered on the entries' stamps
		Timeline.EnumerateEvents(TNumericLimits<double>::Lowest(), TNumericLimits<double>::Max(),
			[StartTime, EndTime, &NumToSkip, &Result](const double EventTime, double, uint32, const FVisualLogEntry& Entry)
			{
				if (Entry.TimeStamp < StartTime || Entry.TimeStamp > EndTime)
				{
					return TraceServices::EEventEnumerate::Continue;
				}

				if (NumToSkip > 0)
				{
					--NumToSkip;
					return TraceServices::EEventEnumerate::Continue;
				}

				if (Result.Entries.Num() >= MaxEntriesPerResult)
				{
					Result.bTruncated = true;
					return TraceServices::EEventEnumerate::Stop;
				}

				FRewindDebuggerVisualLogEntry& Converted = Result.Entries.AddDefaulted_GetRef();
				Converted.TraceTime = EventTime;
				Converted.Entry = FVisualLoggerEntryInfo::FromEntry(Entry);
				return TraceServices::EEventEnumerate::Continue;
			});
	});

	return Result;
}
