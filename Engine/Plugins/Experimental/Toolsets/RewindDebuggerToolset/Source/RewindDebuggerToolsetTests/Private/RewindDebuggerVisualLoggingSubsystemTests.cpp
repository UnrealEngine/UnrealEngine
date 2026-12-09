// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// CQTest
#include "CQTest.h"

// Core
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/Function.h"
#include "Trace/Trace.h"
#include "UObject/UE5MainStreamObjectVersion.h"

// CoreUObject
#include "Blueprint/ScriptExceptionCapture.h"

// Engine
#include "Engine/EngineTypes.h"
#include "VisualLogger/VisualLoggerCustomVersion.h"
#include "VisualLogger/VisualLoggerTypes.h"

// RewindDebuggerInterface
#include "IRewindDebugger.h"
#include "IRewindDebuggerModule.h"

#include "Framework/Docking/TabManager.h"
#include "LevelEditor.h"
#include "Widgets/Docking/SDockTab.h"

// RewindDebuggerToolset
#include "RewindDebuggerToolset.h"
#include "RewindDebuggerVisualLoggingSubsystem.h"

#include <limits>

// The trace fixture helpers are copied from RewindDebuggerToolsetControlTests.cpp, which keeps them file-local.
namespace UE::RewindDebuggerVLog::Tests
{
	bool WaitUntil(TFunctionRef<bool()> Condition)
	{
		const double Deadline = FPlatformTime::Seconds() + 10.;
		bool bDone = Condition();
		while (!bDone && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::Sleep(0.01f);
			bDone = Condition();
		}
		return bDone;
	}

	bool CanOpenFixture()
	{
		const IRewindDebugger* Debugger = IRewindDebugger::Instance();
		return !Debugger || (!Debugger->GetAnalysisSession() && Debugger->CanOpenTrace());
	}

	FString CaptureRaise(TFunctionRef<void()> Func)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([&Func]() { Func(); });
		return Capture.GetCapturedMessage();
	}

#if UE_TRACE_MINIMAL_ENABLED
	UE_TRACE_MINIMAL_CHANNEL_DEFINE(RewindDebuggerVLogTestChannel);

	UE_TRACE_MINIMAL_EVENT_BEGIN(Object, World)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Id)
		UE_TRACE_MINIMAL_EVENT_FIELD(int32, PIEInstanceId)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint8, Type)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint8, NetMode)
		UE_TRACE_MINIMAL_EVENT_FIELD(bool, IsSimulating)
	UE_TRACE_MINIMAL_EVENT_END()

	UE_TRACE_MINIMAL_EVENT_BEGIN(Object, RecordingInfo)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint64, WorldId)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycle)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint32, RecordingIndex)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint32, FrameIndex)
		UE_TRACE_MINIMAL_EVENT_FIELD(double, ElapsedTime)
	UE_TRACE_MINIMAL_EVENT_END()

	// field layouts of ObjectTrace.cpp and VisualLoggerTraceDevice.cpp
	UE_TRACE_MINIMAL_EVENT_BEGIN(Object, Type)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Id)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint64, SuperId)
		UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Name)
		UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Path)
		UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, DisplayName)
	UE_TRACE_MINIMAL_EVENT_END()

	UE_TRACE_MINIMAL_EVENT_BEGIN(Object, Object)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Id)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ClassId)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint64, OuterId)
		UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Name)
		UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Path)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint8, Flags)
	UE_TRACE_MINIMAL_EVENT_END()

	UE_TRACE_MINIMAL_EVENT_BEGIN(VisualLogger, VisualLogEntrySmall)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycle)
		UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint64, OwnerID)
		UE_TRACE_MINIMAL_EVENT_FIELD(uint8[], Data)
	UE_TRACE_MINIMAL_EVENT_END()

	// FObjectTrace ids carry the instance id in the low half, which is never zero, so these cannot collide with objects the editor traces into the same file
	constexpr uint64 MakeFixtureId(const uint64 Index) { return Index << 32; }
	constexpr uint64 WorldId = MakeFixtureId(1);
	constexpr uint64 ClassId = MakeFixtureId(2);
	constexpr uint64 LoggingOwnerId = MakeFixtureId(3);
	constexpr uint64 SilentOwnerId = MakeFixtureId(4);
	constexpr uint64 UntracedOwnerId = MakeFixtureId(5);
	constexpr uint64 PagedOwnerId = MakeFixtureId(6);
	const TCHAR* const ClassName = TEXT("RewindDebuggerVLogTestOwner");
	const TCHAR* const LoggingOwnerName = TEXT("LoggingOwner");
	const TCHAR* const SilentOwnerName = TEXT("SilentOwner");
	const TCHAR* const PagedOwnerName = TEXT("PagedOwner");
	const FName Category(TEXT("LogRewindDebuggerVLogTest"));
	constexpr double EntryTimes[] = { 0.5, 1.0, 1.5 };
	// one more entry than GetVisualLogEntries returns per call, all at one recording time, so only the skip count reaches the last
	constexpr int32 NumPagedEntries = 10001;
	constexpr double PagedEntryTime = 2.0;

	bool IsTraceWriterDisconnected()
	{
		return !FTraceAuxiliary::IsConnected() && FTraceAuxiliary::GetConnectionType() == FTraceAuxiliary::EConnectionType::None;
	}

	bool StopTraceWriter()
	{
		bool bStopAccepted = false;
		return WaitUntil([&bStopAccepted]()
		{
			UE::Trace::Update();
			if (IsTraceWriterDisconnected())
			{
				return true;
			}
			if (!bStopAccepted)
			{
				bStopAccepted = FTraceAuxiliary::Stop();
			}
			return false;
		});
	}

	bool WriteTraceFixture(const FString& FilePath, TFunctionRef<bool()> WriteEvents, bool& bOutWriterDisconnected)
	{
		bOutWriterDisconnected = IsTraceWriterDisconnected();
		if (!bOutWriterDisconnected)
		{
			return false;
		}

		const bool bWasEnabled = RewindDebuggerVLogTestChannel.IsEnabled();
		UE::Trace::ToggleChannel(TEXT("RewindDebuggerVLogTest"), true);
		ON_SCOPE_EXIT
		{
			UE::Trace::ToggleChannel(TEXT("RewindDebuggerVLogTest"), bWasEnabled);
		};

		TAtomic<bool> bWriterConnected(false);
		const FDelegateHandle ConnectionHandle = FTraceAuxiliary::OnConnection.AddLambda([&bWriterConnected]()
		{
			bWriterConnected.Store(true);
		});
		ON_SCOPE_EXIT
		{
			FTraceAuxiliary::OnConnection.Remove(ConnectionHandle);
		};

		FTraceAuxiliary::FOptions Options;
		Options.bExcludeTail = true;
		Options.bTruncateFile = true;
		if (!FTraceAuxiliary::Start(FTraceAuxiliary::EConnectionType::File, *FilePath, nullptr, &Options))
		{
			return false;
		}

		ON_SCOPE_EXIT
		{
			bOutWriterDisconnected = StopTraceWriter();
		};

		return WaitUntil([&bWriterConnected]()
		{
			UE::Trace::Update();
			return bWriterConnected.Load();
		}) && WriteEvents();
	}

	// serialized as FVisualLoggerTraceDevice::Serialize does, so the analyzer reads it as a recorded entry
	TArray<uint8> SerializeEntry(const FString& Line)
	{
		FVisualLogEntry Entry;
		Entry.AddText(Line, Category, ELogVerbosity::Log);

		TArray<uint8> Buffer;
		FMemoryWriter Archive(Buffer, /*bIsPersistent*/ true);
		Archive.UsingCustomVersion(EVisualLoggerVersion::GUID);
		Archive.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);
		Archive.SetCustomVersion(FUE5MainStreamObjectVersion::GUID, FUE5MainStreamObjectVersion::LatestVersion, "UE5MainStreamObjectVersion");
		Archive << Entry;
		return Buffer;
	}

	void WriteObject(const uint64 Id, const TCHAR* Name)
	{
		const FString Path = FString::Printf(TEXT("/Temp/%s"), Name);
		UE_TRACE_MINIMAL_LOG(Object, Object, RewindDebuggerVLogTestChannel)
			<< Object.Id(Id)
			<< Object.ClassId(ClassId)
			<< Object.OuterId(0)
			<< Object.Name(Name, FCString::Strlen(Name))
			<< Object.Path(*Path, Path.Len())
			<< Object.Flags(0);
	}

	void WriteEntry(const uint64 OwnerId, const double RecordingTime, const FString& Line)
	{
		const TArray<uint8> Data = SerializeEntry(Line);
		UE_TRACE_MINIMAL_LOG(VisualLogger, VisualLogEntrySmall, RewindDebuggerVLogTestChannel)
			<< VisualLogEntrySmall.Cycle(FPlatformTime::Cycles64())
			<< VisualLogEntrySmall.RecordingTime(RecordingTime)
			<< VisualLogEntrySmall.OwnerID(OwnerId)
			<< VisualLogEntrySmall.Data(Data.GetData(), Data.Num());
	}

	bool WriteVisualLogFixture()
	{
		UE_TRACE_MINIMAL_LOG(Object, World, RewindDebuggerVLogTestChannel)
			<< World.Id(WorldId)
			<< World.PIEInstanceId(1)
			<< World.Type(static_cast<uint8>(EWorldType::PIE))
			<< World.NetMode(static_cast<uint8>(NM_Standalone))
			<< World.IsSimulating(false);

		const FString ClassPath = FString::Printf(TEXT("/Script/RewindDebuggerVLogTest.%s"), ClassName);
		UE_TRACE_MINIMAL_LOG(Object, Type, RewindDebuggerVLogTestChannel)
			<< Type.Id(ClassId)
			<< Type.SuperId(0)
			<< Type.Name(ClassName, FCString::Strlen(ClassName))
			<< Type.Path(*ClassPath, ClassPath.Len())
			<< Type.DisplayName(ClassName, FCString::Strlen(ClassName));

		WriteObject(LoggingOwnerId, LoggingOwnerName);
		WriteObject(SilentOwnerId, SilentOwnerName);
		WriteObject(PagedOwnerId, PagedOwnerName);

		for (int32 Index = 0; Index < UE_ARRAY_COUNT(EntryTimes); ++Index)
		{
			UE_TRACE_MINIMAL_LOG(Object, RecordingInfo, RewindDebuggerVLogTestChannel)
				<< RecordingInfo.WorldId(WorldId)
				<< RecordingInfo.Cycle(FPlatformTime::Cycles64())
				<< RecordingInfo.RecordingIndex(0)
				<< RecordingInfo.FrameIndex(Index)
				<< RecordingInfo.ElapsedTime(EntryTimes[Index]);

			WriteEntry(LoggingOwnerId, EntryTimes[Index], FString::Printf(TEXT("line %d"), Index));
		}

		// an owner the trace never recorded as an object is not listed
		WriteEntry(UntracedOwnerId, EntryTimes[0], TEXT("untraced"));

		for (int32 Index = 0; Index < NumPagedEntries; ++Index)
		{
			WriteEntry(PagedOwnerId, PagedEntryTime, FString::Printf(TEXT("paged %d"), Index));
			if (Index % 1000 == 0)
			{
				UE::Trace::Update();
			}
		}
		return true;
	}
#endif // UE_TRACE_MINIMAL_ENABLED
}

#if WITH_DEV_AUTOMATION_TESTS
TEST_CLASS(RewindDebuggerVisualLoggingSubsystemTest, "System.RewindDebugger.Scripting.VisualLogging")
{
	TWeakPtr<FTabManager> LevelEditorTabManager;
	TArray<FName> TabsToClose;

	BEFORE_EACH()
	{
		const FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
		const IRewindDebuggerModule* RewindDebugger = FModuleManager::GetModulePtr<IRewindDebuggerModule>("RewindDebugger");
		if (LevelEditor && RewindDebugger)
		{
			const TSharedPtr<FTabManager> TabManager = LevelEditor->GetLevelEditorTabManager();
			LevelEditorTabManager = TabManager;
			if (TabManager)
			{
				for (const FName TabName : {RewindDebugger->GetDetailsTabName(), RewindDebugger->GetMainTabName()})
				{
					if (!TabManager->FindExistingLiveTab(TabName))
					{
						TabsToClose.Add(TabName);
					}
				}
			}
		}
	}

	AFTER_EACH()
	{
		if (const TSharedPtr<FTabManager> TabManager = LevelEditorTabManager.Pin())
		{
			for (const FName TabName : TabsToClose)
			{
				if (const TSharedPtr<SDockTab> Tab = TabManager->FindExistingLiveTab(TabName))
				{
					Tab->RequestCloseTab();
				}
			}
		}
		TabsToClose.Reset();
	}

	TEST_METHOD(InvalidArguments_Raise)
	{
		using namespace UE::RewindDebuggerVLog::Tests;
		ASSERT_THAT(IsTrue(CaptureRaise([]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(FGuid::NewGuid(), 0, 2.0, 1.0); }).Contains(TEXT("must not be greater"))));
		ASSERT_THAT(IsTrue(CaptureRaise([]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(FGuid::NewGuid(), 0, 0.0, std::numeric_limits<double>::quiet_NaN()); }).Contains(TEXT("must be finite"))));
		ASSERT_THAT(IsTrue(CaptureRaise([]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(FGuid::NewGuid(), 0, 0.0, std::numeric_limits<double>::infinity()); }).Contains(TEXT("must be finite"))));
		ASSERT_THAT(IsFalse(CaptureRaise([]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogObjects(FGuid::NewGuid()); }).IsEmpty()));
		ASSERT_THAT(IsFalse(CaptureRaise([]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogObjects(FGuid()); }).IsEmpty()));
	}

#if UE_TRACE_MINIMAL_ENABLED
	TEST_METHOD(OpenedTrace_ReadsEntriesBySession)
	{
		using namespace UE::RewindDebuggerVLog::Tests;
		if (!IsTraceWriterDisconnected() || !CanOpenFixture())
		{
			AddInfo(TEXT("Skipped: a trace is connected or opening a fixture would replace an existing session."));
			return;
		}

		ASSERT_THAT(IsTrue(URewindDebuggerVisualLoggingSubsystem::ListSessions().IsEmpty()));
		ASSERT_THAT(IsTrue(CaptureRaise([]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogObjects(FGuid::NewGuid()); }).Contains(TEXT("no analysis session"))));

		const FString TracePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RewindDebuggerVisualLoggingTest.utrace")));
		TestCommandBuilder.OnTearDown([this, TracePath]()
		{
			if (IRewindDebugger* Debugger = IRewindDebugger::Instance();
				FixtureSession && Debugger && Debugger->GetAnalysisSession() == FixtureSession.Get() && Debugger->CanClearAnalysis())
			{
				Debugger->ClearAnalysis();
			}
			FixtureSession.Reset();
			WaitUntil([&TracePath]() { return IFileManager::Get().Delete(*TracePath, false, true, true); });
		});

		bool bWriterDisconnected = false;
		ASSERT_THAT(IsTrue(WriteTraceFixture(TracePath, []() { return WriteVisualLogFixture(); }, bWriterDisconnected)));
		ASSERT_THAT(IsTrue(bWriterDisconnected));

		const FString Opened = URewindDebuggerToolset::OpenTrace(TracePath);
		ASSERT_THAT(IsFalse(Opened.Contains(TEXT("\"Error\""))));
		IRewindDebugger* Debugger = IRewindDebugger::Instance();
		ASSERT_THAT(IsNotNull(Debugger));
		FixtureSession = Debugger->GetAnalysisSessionAsShared();
		ASSERT_THAT(IsTrue(FixtureSession.IsValid()));
		ASSERT_THAT(IsTrue(Debugger->IsAnalyzingTraceFile()));

		TArray<FRewindDebuggerVisualLogSession> Sessions;
		ASSERT_THAT(IsTrue(WaitUntil([&Sessions]()
		{
			Sessions = URewindDebuggerVisualLoggingSubsystem::ListSessions();
			return Sessions.Num() == 1 && Sessions[0].bIsAnalysisComplete;
		})));
		const FGuid SessionId = Sessions[0].SessionId;
		ASSERT_THAT(IsTrue(SessionId.IsValid()));
		ASSERT_THAT(IsTrue(Sessions[0].bIsTraceFile));
		ASSERT_THAT(IsFalse(Sessions[0].bIsRecording));
		ASSERT_THAT(AreEqual(URewindDebuggerVisualLoggingSubsystem::ListSessions()[0].SessionId, SessionId));

		// the writer records every enabled channel, so objects of the running editor can be listed too
		const TArray<FRewindDebuggerVisualLogObject> Objects = URewindDebuggerVisualLoggingSubsystem::GetVisualLogObjects(SessionId);
		const auto FindObject = [&Objects](const uint64 Id)
		{
			return Objects.FindByPredicate([Id](const FRewindDebuggerVisualLogObject& Object) { return Object.ObjectId == static_cast<int64>(Id); });
		};
		ASSERT_THAT(IsNull(FindObject(SilentOwnerId)));
		ASSERT_THAT(IsNull(FindObject(UntracedOwnerId)));
		const FRewindDebuggerVisualLogObject* LoggingOwner = FindObject(LoggingOwnerId);
		ASSERT_THAT(IsNotNull(LoggingOwner));
		ASSERT_THAT(AreEqual(LoggingOwner->Name, FString(LoggingOwnerName)));
		ASSERT_THAT(AreEqual(LoggingOwner->ClassName, FString(ClassName)));
		ASSERT_THAT(AreEqual(LoggingOwner->NumEntries, 3));
		ASSERT_THAT(IsNear(LoggingOwner->FirstTime, EntryTimes[0], UE_DOUBLE_KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(LoggingOwner->LastTime, EntryTimes[2], UE_DOUBLE_KINDA_SMALL_NUMBER));

		const FRewindDebuggerVisualLogEntriesResult All = URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(SessionId, LoggingOwnerId, 0.0, 10.0);
		ASSERT_THAT(IsFalse(All.bTruncated));
		ASSERT_THAT(AreEqual(All.Entries.Num(), 3));
		for (int32 Index = 0; Index < All.Entries.Num(); ++Index)
		{
			const FVisualLoggerEntryInfo& Entry = All.Entries[Index].Entry;
			ASSERT_THAT(IsNear(Entry.TimeStamp, EntryTimes[Index], UE_DOUBLE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(AreEqual(Entry.LogLines.Num(), 1));
			ASSERT_THAT(AreEqual(Entry.LogLines[0].Line, FString::Printf(TEXT("line %d"), Index)));
			ASSERT_THAT(AreEqual(Entry.LogLines[0].Category, Category));
		}
		ASSERT_THAT(IsTrue(All.Entries[0].TraceTime <= All.Entries[1].TraceTime && All.Entries[1].TraceTime <= All.Entries[2].TraceTime));

		const FRewindDebuggerVisualLogEntriesResult Middle = URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(SessionId, LoggingOwnerId, 0.75, 1.25);
		ASSERT_THAT(AreEqual(Middle.Entries.Num(), 1));
		ASSERT_THAT(IsNear(Middle.Entries[0].Entry.TimeStamp, EntryTimes[1], UE_DOUBLE_KINDA_SMALL_NUMBER));

		const FRewindDebuggerVisualLogEntriesResult Skipped =
			URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(SessionId, LoggingOwnerId, 0.0, 10.0, 1);
		ASSERT_THAT(AreEqual(Skipped.Entries.Num(), 2));
		ASSERT_THAT(AreEqual(Skipped.Entries[0].Entry.LogLines[0].Line, FString(TEXT("line 1"))));

		const FRewindDebuggerVisualLogEntriesResult FirstPage =
			URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(SessionId, PagedOwnerId, PagedEntryTime, PagedEntryTime);
		ASSERT_THAT(IsTrue(FirstPage.bTruncated));
		ASSERT_THAT(AreEqual(FirstPage.Entries.Num(), NumPagedEntries - 1));
		ASSERT_THAT(AreEqual(FirstPage.Entries.Last().Entry.LogLines[0].Line, FString::Printf(TEXT("paged %d"), NumPagedEntries - 2)));
		const FRewindDebuggerVisualLogEntriesResult SecondPage =
			URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(
				SessionId, PagedOwnerId, PagedEntryTime, PagedEntryTime, FirstPage.Entries.Num());
		ASSERT_THAT(IsFalse(SecondPage.bTruncated));
		ASSERT_THAT(AreEqual(SecondPage.Entries.Num(), 1));
		ASSERT_THAT(AreEqual(SecondPage.Entries[0].Entry.LogLines[0].Line, FString::Printf(TEXT("paged %d"), NumPagedEntries - 1)));

		ASSERT_THAT(IsTrue(URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(SessionId, LoggingOwnerId, 5.0, 6.0).Entries.IsEmpty()));
		ASSERT_THAT(IsTrue(URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(SessionId, SilentOwnerId, 0.0, 10.0).Entries.IsEmpty()));

		ASSERT_THAT(IsTrue(CaptureRaise([SessionId]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(SessionId, UntracedOwnerId, 0.0, 10.0); }).Contains(TEXT("is not in the session"))));
		ASSERT_THAT(IsTrue(CaptureRaise([SessionId]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(SessionId, LoggingOwnerId, 2.0, 1.0); }).Contains(TEXT("must not be greater"))));
		ASSERT_THAT(IsTrue(CaptureRaise([SessionId]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(SessionId, LoggingOwnerId, 0.0, 10.0, -1); })
			.Contains(TEXT("must not be negative"))));
		ASSERT_THAT(IsTrue(CaptureRaise([]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogObjects(FGuid::NewGuid()); }).Contains(TEXT("is not the Rewind Debugger's analysis session"))));
		ASSERT_THAT(IsTrue(CaptureRaise([]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(FGuid::NewGuid(), LoggingOwnerId, 0.0, 10.0); }).Contains(TEXT("is not the Rewind Debugger's analysis session"))));

		ASSERT_THAT(IsTrue(Debugger->CanClearAnalysis()));
		Debugger->ClearAnalysis();
		ASSERT_THAT(IsTrue(URewindDebuggerVisualLoggingSubsystem::ListSessions().IsEmpty()));
		ASSERT_THAT(IsTrue(CaptureRaise([SessionId]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogObjects(SessionId); }).Contains(TEXT("no analysis session"))));
		ASSERT_THAT(IsTrue(CaptureRaise([SessionId]() { URewindDebuggerVisualLoggingSubsystem::GetVisualLogEntries(SessionId, LoggingOwnerId, 0.0, 10.0); }).Contains(TEXT("no analysis session"))));
	}

	TSharedPtr<const TraceServices::IAnalysisSession> FixtureSession;
#endif // UE_TRACE_MINIMAL_ENABLED
};
#endif // WITH_DEV_AUTOMATION_TESTS
