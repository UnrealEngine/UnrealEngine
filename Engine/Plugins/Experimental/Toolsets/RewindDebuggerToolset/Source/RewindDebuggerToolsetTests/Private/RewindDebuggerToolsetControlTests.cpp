// Copyright Epic Games, Inc. All Rights Reserved.

// CQTest
#include "CQTest.h"

// Core
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Templates/Function.h"
#include "Trace/Trace.h"

// Engine
#include "Engine/EngineTypes.h"

// Json
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// RewindDebuggerInterface
#include "IRewindDebugger.h"
#include "IRewindDebuggerModule.h"

#include "Framework/Docking/TabManager.h"
#include "LevelEditor.h"
#include "Widgets/Docking/SDockTab.h"

// RewindDebuggerToolset
#include "RewindDebuggerToolset.h"

#include <limits>

namespace UE::RewindDebuggerToolset::Tests
{
	TSharedPtr<FJsonObject> ParseObject(const FString& Json)
	{
		TSharedPtr<FJsonObject> Object;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
		return Object;
	}

	FString GetError(const TSharedPtr<FJsonObject>& Object)
	{
		FString Error;
		if (Object)
		{
			Object->TryGetStringField(TEXT("Error"), Error);
		}
		return Error;
	}

	bool GetBool(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		bool bValue = false;
		return Object && Object->TryGetBoolField(Field, bValue) && bValue;
	}

	double GetNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		double Value = 0.;
		if (Object)
		{
			Object->TryGetNumberField(Field, Value);
		}
		return Value;
	}

	/** Every wait has a bound instead of hanging the run. */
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

	FString MakeTestFilePath(const TCHAR* FileName)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), FileName));
	}

	bool CanOpenFixture()
	{
		const IRewindDebugger* Debugger = IRewindDebugger::Instance();
		return !Debugger || (!Debugger->GetAnalysisSession() && Debugger->CanOpenTrace());
	}

	void ClearOpenedAnalysis(const TSharedPtr<const TraceServices::IAnalysisSession>& OpenedSession)
	{
		if (IRewindDebugger* Debugger = IRewindDebugger::Instance();
			OpenedSession && Debugger && Debugger->GetAnalysisSession() == OpenedSession.Get() && Debugger->CanClearAnalysis())
		{
			Debugger->ClearAnalysis();
		}
	}

#if UE_TRACE_MINIMAL_ENABLED
	UE_TRACE_MINIMAL_CHANNEL_DEFINE(RewindDebuggerTestChannel);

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

	void WriteGameplayFrames(uint64 WorldId, ENetMode NetMode, double Duration)
	{
		UE_TRACE_MINIMAL_LOG(Object, World, RewindDebuggerTestChannel)
			<< World.Id(WorldId)
			<< World.PIEInstanceId(1)
			<< World.Type(static_cast<uint8>(EWorldType::PIE))
			<< World.NetMode(static_cast<uint8>(NetMode))
			<< World.IsSimulating(false);

		for (uint32 FrameIndex = 0; FrameIndex < 2; ++FrameIndex)
		{
			UE_TRACE_MINIMAL_LOG(Object, RecordingInfo, RewindDebuggerTestChannel)
				<< RecordingInfo.WorldId(WorldId)
				<< RecordingInfo.Cycle(FPlatformTime::Cycles64())
				<< RecordingInfo.RecordingIndex(0)
				<< RecordingInfo.FrameIndex(FrameIndex)
				<< RecordingInfo.ElapsedTime(Duration * FrameIndex);
		}
	}

	bool WriteTraceFixture(const FString& FilePath, TFunctionRef<bool()> WriteEvents, bool& bOutWriterDisconnected)
	{
		bOutWriterDisconnected = IsTraceWriterDisconnected();
		if (!bOutWriterDisconnected)
		{
			return false;
		}

		const bool bWasEnabled = RewindDebuggerTestChannel.IsEnabled();
		UE::Trace::ToggleChannel(TEXT("RewindDebuggerTest"), true);
		ON_SCOPE_EXIT
		{
			UE::Trace::ToggleChannel(TEXT("RewindDebuggerTest"), bWasEnabled);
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

		// Start queues a writer handle. Wait for promotion before emitting events with the tail excluded.
		return WaitUntil([&bWriterConnected]()
		{
			UE::Trace::Update();
			return bWriterConnected.Load();
		}) && WriteEvents();
	}
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRewindDebuggerToolsetTransportErrorTest,
	"AIAssistant.Toolsets.RewindDebuggerToolset.Control.TransportRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRewindDebuggerToolsetTransportErrorTest::RunTest(const FString& Parameters)
{
	using namespace UE::RewindDebuggerToolset::Tests;

	int32 Attempts = 0;
	const auto AttemptStart = [&Attempts]() { ++Attempts; };
	const TOptional<FString> NoTransportError = URewindDebuggerToolset::ReportUnsupportedTransport(FText::GetEmpty(), AttemptStart);
	TestFalse(TEXT("An empty reason leaves the normal refusal handling in charge"), NoTransportError.IsSet());
	TestEqual(TEXT("An empty reason issues no diagnostic attempt"), Attempts, 0);

	const FText Refusal = INVTEXT("No live trace transport mode is supported by both this editor and the target.");
	const TOptional<FString> TransportError = URewindDebuggerToolset::ReportUnsupportedTransport(Refusal, AttemptStart);
	if (TestTrue(TEXT("A transport refusal returns a tool error"), TransportError.IsSet()))
	{
		TestEqual(TEXT("The JSON error names the transport refusal"), GetError(ParseObject(TransportError.GetValue())), Refusal.ToString());
	}
	TestEqual(TEXT("A transport refusal runs the recording diagnostics once"), Attempts, 1);
	return true;
}
#endif

TEST_CLASS(RewindDebuggerToolsetControlTest, "AIAssistant.Toolsets.RewindDebuggerToolset.Control")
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

	TEST_METHOD(GetSessionInfo_ContainsStatusFields)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		const TSharedPtr<FJsonObject> Info = ParseObject(URewindDebuggerToolset::GetSessionInfo());
		ASSERT_THAT(IsTrue(Info.IsValid()));
		ASSERT_THAT(IsTrue(GetError(Info).IsEmpty()));
		for (const TCHAR* Field : { TEXT("IsAvailable"), TEXT("IsAnalysisComplete"), TEXT("IsRecording"), TEXT("IsStartingRecording"),
			TEXT("CanStartRecording"), TEXT("CanStopRecording"), TEXT("CanOpenTrace") })
		{
			ASSERT_THAT(IsTrue(Info->HasTypedField<EJson::Boolean>(Field)));
		}
	}

	TEST_METHOD(OpenTrace_MissingFile_NamesFile)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		const FString Error = GetError(ParseObject(URewindDebuggerToolset::OpenTrace(TEXT("Z:/missing/none.utrace"))));
		ASSERT_THAT(IsTrue(Error.Contains(TEXT("none.utrace"))));
		ASSERT_THAT(IsTrue(Error.Contains(TEXT("does not exist"))));
	}

	TEST_METHOD(OpenTrace_EmptyPath_ReturnsError)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		ASSERT_THAT(IsTrue(GetError(ParseObject(URewindDebuggerToolset::OpenTrace(FString()))).Contains(TEXT("does not exist"))));
	}

	TEST_METHOD(OpenTrace_EmptyFile_ReturnsError)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		const FString FilePath = MakeTestFilePath(TEXT("RewindDebuggerToolsetEmpty.utrace"));
		ASSERT_THAT(IsTrue(FFileHelper::SaveStringToFile(FString(), *FilePath)));
		ON_SCOPE_EXIT
		{
			IFileManager::Get().Delete(*FilePath, false, true, true);
		};

		ASSERT_THAT(IsTrue(GetError(ParseObject(URewindDebuggerToolset::OpenTrace(FilePath))).Contains(TEXT("is empty"))));
	}

	TEST_METHOD(OpenRewindDebugger_CreatesDebugger)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		const TSharedPtr<FJsonObject> First = ParseObject(URewindDebuggerToolset::OpenRewindDebugger());
		ASSERT_THAT(IsTrue(GetError(First).IsEmpty()));
		ASSERT_THAT(IsTrue(GetBool(First, TEXT("IsAvailable"))));
		ASSERT_THAT(IsTrue(GetNumber(First, TEXT("ScrubTime")) >= 0.));

		const TSharedPtr<FJsonObject> Second = ParseObject(URewindDebuggerToolset::OpenRewindDebugger());
		ASSERT_THAT(IsTrue(GetError(Second).IsEmpty()));
		ASSERT_THAT(IsTrue(GetBool(Second, TEXT("IsAvailable"))));

		if (!GetBool(Second, TEXT("IsRecording")))
		{
			ASSERT_THAT(IsTrue(GetError(ParseObject(URewindDebuggerToolset::StopRecording())).Contains(TEXT("No local recording is running"))));
		}
	}

	TEST_METHOD(GetSessionInfo_MatchesDebugger)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		ASSERT_THAT(IsTrue(GetError(ParseObject(URewindDebuggerToolset::OpenRewindDebugger())).IsEmpty()));
		const IRewindDebugger* Debugger = IRewindDebugger::Instance();
		ASSERT_THAT(IsNotNull(Debugger));

		const TSharedPtr<FJsonObject> Info = ParseObject(URewindDebuggerToolset::GetSessionInfo());
		ASSERT_THAT(AreEqual(GetBool(Info, TEXT("IsRecording")), Debugger->IsRecording()));
		ASSERT_THAT(AreEqual(GetBool(Info, TEXT("IsStartingRecording")), Debugger->IsStartingRecording()));
		ASSERT_THAT(AreEqual(GetBool(Info, TEXT("CanStartRecording")), Debugger->CanStartRecording()));
		ASSERT_THAT(AreEqual(GetBool(Info, TEXT("CanStopRecording")), Debugger->CanStopRecording()));
		ASSERT_THAT(AreEqual(GetBool(Info, TEXT("CanOpenTrace")), Debugger->CanOpenTrace()));
		ASSERT_THAT(AreEqual(GetBool(Info, TEXT("IsActive")), Debugger->GetAnalysisSession() != nullptr));
	}

	TEST_METHOD(StartRecording_WhenRefused_ReturnsError)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		ASSERT_THAT(IsTrue(GetError(ParseObject(URewindDebuggerToolset::OpenRewindDebugger())).IsEmpty()));
		const IRewindDebugger* Debugger = IRewindDebugger::Instance();
		ASSERT_THAT(IsNotNull(Debugger));
		if (Debugger->CanStartRecording())
		{
			AddInfo(TEXT("Skipped: a recording can start here, and the test does not start one."));
			return;
		}

		const FText TransportRefusal = Debugger->GetUnsupportedRecordingTransportReason();
		if (!TransportRefusal.IsEmpty())
		{
			Assert.ExpectError(TEXT("does not support any usable trace transport mode"), 1);
			const FString Error = GetError(ParseObject(URewindDebuggerToolset::StartRecording()));
			ASSERT_THAT(AreEqual(Error, TransportRefusal.ToString()));
			return;
		}

		const FString Error = GetError(ParseObject(URewindDebuggerToolset::StartRecording()));
		ASSERT_THAT(IsTrue(Debugger->IsRecording() ? Error.Contains(TEXT("already running")) : Error.Contains(TEXT("cannot start now"))));
	}

	void ExpectTraceError(const FString& FilePath, const TCHAR* AnalysisError, const TCHAR* Summary, double ExpectedDuration)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		TSharedPtr<const TraceServices::IAnalysisSession> OpenedSession;
		ON_SCOPE_EXIT
		{
			ClearOpenedAnalysis(OpenedSession);
		};

		TestRunner->AddExpectedMessagePlain(FString::Printf(TEXT("%s': %s"), *FPaths::GetCleanFilename(FilePath), AnalysisError),
			ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const TSharedPtr<FJsonObject> Opened = ParseObject(URewindDebuggerToolset::OpenTrace(FilePath));
		const IRewindDebugger* Debugger = IRewindDebugger::Instance();
		ASSERT_THAT(IsNotNull(Debugger));
		OpenedSession = Debugger->GetAnalysisSessionAsShared();
		ASSERT_THAT(IsTrue(GetBool(Opened, TEXT("AnalysisStarted"))));
		ASSERT_THAT(IsTrue(GetError(Opened).IsEmpty()));

		TSharedPtr<FJsonObject> Info;
		ASSERT_THAT(IsTrue(WaitUntil([&Info]()
		{
			Info = ParseObject(URewindDebuggerToolset::GetSessionInfo());
			return GetBool(Info, TEXT("IsAnalysisComplete"));
		})));
		ASSERT_THAT(IsNear(GetNumber(Info, TEXT("RecordingDuration")), ExpectedDuration, UE_DOUBLE_KINDA_SMALL_NUMBER));
		const FString ExpectedError = FString::Printf(TEXT("%s %s"), Summary, AnalysisError);
		ASSERT_THAT(AreEqual(GetError(Info), ExpectedError));
		ASSERT_THAT(AreEqual(GetError(ParseObject(URewindDebuggerToolset::GetSessionInfo())), ExpectedError));
	}

	void ExpectUnreadableTrace(const TCHAR* FileName, TArrayView64<const uint8> TraceBytes, const TCHAR* AnalysisError)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		if (!CanOpenFixture())
		{
			AddInfo(TEXT("Skipped: opening a fixture would replace an existing session."));
			return;
		}

		const FString FilePath = MakeTestFilePath(FileName);
		ON_SCOPE_EXIT
		{
			WaitUntil([&FilePath]() { return IFileManager::Get().Delete(*FilePath, false, true, true); });
		};

		ASSERT_THAT(IsTrue(FFileHelper::SaveArrayToFile(TraceBytes, *FilePath)));
		ExpectTraceError(FilePath, AnalysisError, TEXT("The file contains no readable trace data."), 0.);
	}

	TEST_METHOD(OpenTrace_NonTraceFile_ReportsAnalysisError)
	{
		const uint8 InvalidTrace[] = {0, 0, 0, 0};
		ExpectUnreadableTrace(TEXT("RewindDebuggerToolsetInvalid.utrace"), InvalidTrace, TEXT("The file or stream was not recognized as trace stream."));
	}

	TEST_METHOD(OpenTrace_ValidPrologueWithInvalidTransport_ReportsAnalysisError)
	{
		// The parser accepts the legacy prologue before rejecting the transport version.
		const uint8 InvalidTransport[] = {'E', 'C', 'R', 'T', 0xff, 0};
		ExpectUnreadableTrace(TEXT("RewindDebuggerToolsetInvalidTransport.utrace"), InvalidTransport, TEXT("Unknown transport version: 255. You may need to recompile this application"));
	}

#if UE_TRACE_MINIMAL_ENABLED
	TEST_METHOD(OpenTrace_ValidFramesThenCorruptPacket_KeepsFirstError)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		if (!IsTraceWriterDisconnected() || !CanOpenFixture())
		{
			AddInfo(TEXT("Skipped: a trace is connected or opening a fixture would replace an existing session."));
			return;
		}

		const FString FilePath = MakeTestFilePath(TEXT("RewindDebuggerToolsetPartial.utrace"));
		ON_SCOPE_EXIT
		{
			WaitUntil([&FilePath]() { return IFileManager::Get().Delete(*FilePath, false, true, true); });
		};

		constexpr double Duration = 2.;
		bool bWriterDisconnected = false;
		ASSERT_THAT(IsTrue(WriteTraceFixture(FilePath, []()
		{
			WriteGameplayFrames(1, NM_Client, Duration);
			return true;
		}, bWriterDisconnected)));
		ASSERT_THAT(IsTrue(bWriterDisconnected));

		const uint8 CorruptTail[] = {
			4, 0, 0xff, 0x3f, // Sync packet lets analysis dispatch the gameplay frames before reading on.
			7, 0, 2, 0x80, 0, 0, 0x10 // Encoded thread packet with an invalid LZ4 payload.
		};
		ASSERT_THAT(IsTrue(FFileHelper::SaveArrayToFile(CorruptTail, *FilePath, &IFileManager::Get(), FILEWRITE_Append)));
		Assert.ExpectError(TEXT("Unable to decompress packet; tid=2"), 1);
		ExpectTraceError(FilePath, TEXT("An error was detected in the transport layer, most likely due to a corrupt trace file. See log for details."),
			TEXT("Trace analysis reported an error; the data may be incomplete."), Duration);
	}

	TEST_METHOD(TraceFixture_EarlyExitDisconnectsWriter)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		if (!IsTraceWriterDisconnected())
		{
			AddInfo(TEXT("Skipped: a trace is already connected."));
			return;
		}

		const FString TracePath = MakeTestFilePath(TEXT("RewindDebuggerToolsetEarlyExit.utrace"));
		ON_SCOPE_EXIT
		{
			WaitUntil([&TracePath]() { return IFileManager::Get().Delete(*TracePath, false, true, true); });
		};

		bool bWriterDisconnected = false;
		bool bWriterStarted = false;
		const bool bWroteTrace = WriteTraceFixture(TracePath, [&bWriterStarted]()
		{
			bWriterStarted = true;
			return false;
		}, bWriterDisconnected);
		ASSERT_THAT(IsTrue(bWriterStarted));
		ASSERT_THAT(IsFalse(bWroteTrace));
		ASSERT_THAT(IsTrue(bWriterDisconnected));
	}

	TEST_METHOD(OpenTraceAndScrub_ClampsToRecording)
	{
		using namespace UE::RewindDebuggerToolset::Tests;
		if (!IsTraceWriterDisconnected() || !CanOpenFixture())
		{
			AddInfo(TEXT("Skipped: a trace is connected or opening a fixture would replace an existing session."));
			return;
		}

		const FString TracePath = MakeTestFilePath(TEXT("RewindDebuggerToolsetTest.utrace"));
		TestCommandBuilder.OnTearDown([this, TracePath]()
		{
			ClearOpenedAnalysis(FixtureSession);
			FixtureSession.Reset();
			WaitUntil([&TracePath]() { return IFileManager::Get().Delete(*TracePath, false, true, true); });
		});

		constexpr double ServerDuration = 5.0;
		constexpr double ClientDuration = 1.0;
		bool bWriterDisconnected = false;
		ASSERT_THAT(IsTrue(WriteTraceFixture(TracePath, []()
		{
			WriteGameplayFrames(1, NM_DedicatedServer, ServerDuration);
			WriteGameplayFrames(2, NM_Client, ClientDuration);
			return true;
		}, bWriterDisconnected)));
		ASSERT_THAT(IsTrue(bWriterDisconnected));
		ASSERT_THAT(IsTrue(IFileManager::Get().FileSize(*TracePath) > 0));

		const TSharedPtr<FJsonObject> Opened = ParseObject(URewindDebuggerToolset::OpenTrace(TracePath));
		const IRewindDebugger* Debugger = IRewindDebugger::Instance();
		ASSERT_THAT(IsNotNull(Debugger));
		FixtureSession = Debugger->GetAnalysisSessionAsShared();
		ASSERT_THAT(IsTrue(GetError(Opened).IsEmpty()));
		ASSERT_THAT(IsTrue(GetBool(Opened, TEXT("AnalysisStarted"))));
		ASSERT_THAT(IsTrue(GetBool(Opened, TEXT("IsActive"))));

		// Python can poll synchronously while the game thread ticker is blocked.
		TSharedPtr<FJsonObject> Completed;
		ASSERT_THAT(IsTrue(WaitUntil([&Completed]()
		{
			Completed = ParseObject(URewindDebuggerToolset::GetSessionInfo());
			return GetBool(Completed, TEXT("IsAnalysisComplete"));
		})));
		ASSERT_THAT(IsTrue(GetError(Completed).IsEmpty()));
		ASSERT_THAT(IsNear(GetNumber(Completed, TEXT("RecordingDuration")), ClientDuration, UE_DOUBLE_KINDA_SMALL_NUMBER));

		// A second fixture must leave the clearable offline session selected.
		ASSERT_THAT(IsFalse(CanOpenFixture()));
		ClearOpenedAnalysis(nullptr);
		ASSERT_THAT(IsTrue(Debugger->GetAnalysisSession() == FixtureSession.Get()));

		TestCommandBuilder.StartWhen([]()
		{
			return GetBool(ParseObject(URewindDebuggerToolset::GetSessionInfo()), TEXT("IsAnalysisComplete"));
		}, FTimespan::FromSeconds(10)).Then([this]()
		{
			const double Duration = GetNumber(ParseObject(URewindDebuggerToolset::GetSessionInfo()), TEXT("RecordingDuration"));
			ASSERT_THAT(IsTrue(Duration > 0.0));
			ASSERT_THAT(IsTrue(GetError(ParseObject(URewindDebuggerToolset::SetScrubTime(Duration + 5.0))).IsEmpty()));
			ASSERT_THAT(IsNear(GetNumber(ParseObject(URewindDebuggerToolset::GetSessionInfo()), TEXT("ScrubTime")), Duration, UE_DOUBLE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsTrue(GetError(ParseObject(URewindDebuggerToolset::SetScrubTime(-5.0))).IsEmpty()));
			ASSERT_THAT(IsNear(GetNumber(ParseObject(URewindDebuggerToolset::GetSessionInfo()), TEXT("ScrubTime")), 0.0, UE_DOUBLE_KINDA_SMALL_NUMBER));
		});
	}

	TSharedPtr<const TraceServices::IAnalysisSession> FixtureSession;
#endif // UE_TRACE_MINIMAL_ENABLED
};
