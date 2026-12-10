// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TraceBasedDebuggerRuntime.h"

#include "Misc/AutomationTest.h"
#include "Trace/Trace.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_TRACE_BASED_DEBUGGERS && UE_TRACE_ENABLED

#include "Async/Async.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Misc/App.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CString.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "RelayTraceDataWriter.h"
#include "RemoteSessionsManager.h"
#include "Serialization/BufferArchive.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/Trace.inl"
#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogTraceBasedDebuggerRuntimeTests, Log, All);

UE_TRACE_CHANNEL(TraceBasedDebuggerTestPayloadChannel, "Payload written by the trace based debugger runtime automation tests.")
UE_TRACE_CHANNEL(TraceBasedDebuggerTestBaselineChannel, "Channel state checked by the trace based debugger runtime automation tests. Carries no events.")

UE_TRACE_EVENT_BEGIN(TraceBasedDebuggerTests, Payload)
	UE_TRACE_EVENT_FIELD(uint8[], Data)
UE_TRACE_EVENT_END()

namespace UE::TraceBasedDebuggers::Tests
{
	/** Required by the test runtime; disabled before each case */
	const TCHAR* const PayloadChannelName = TEXT("TraceBasedDebuggerTestPayload");
	/** Enabled before each case, so a missing restore shows up as a disabled channel */
	const TCHAR* const BaselineChannelName = TEXT("TraceBasedDebuggerTestBaseline");

	const TCHAR* const UnexpectedStopWarning = TEXT("Trace Recording has been stopped unexpectedly");

	/** Regex for the error TraceLog logs when a relay writer refuses a write; the code and text are the last OS error, so they vary */
	const TCHAR* const RefusedTraceWriteError = TEXT("^\\(error code -?[0-9]+\\): '[\\s\\S]*'$");

	constexpr double DefaultTimeoutSeconds = 5.;

	bool IsChannelEnabled(const TCHAR* ChannelName)
	{
		const UE::Trace::FChannel* const Channel = UE::Trace::FindChannel(ChannelName);
		return Channel && Channel->IsEnabled();
	}

	TMap<FString, bool> SnapshotChannels()
	{
		TMap<FString, bool> Channels;
		UE::Trace::EnumerateChannels([](const ANSICHAR* ChannelName, bool bEnabled, void* User)
			{
				static_cast<TMap<FString, bool>*>(User)->Add(FString(ChannelName), bEnabled);
			}, &Channels);

		return Channels;
	}

	bool IsTraceClosed()
	{
		return !UE::Trace::IsTracing() && FTraceAuxiliary::GetConnectionType() == FTraceAuxiliary::EConnectionType::None;
	}

	bool IsTraceOpen()
	{
		return UE::Trace::IsTracing();
	}

	/** Polls without ticking the core ticker, so deferred game thread work stays queued */
	bool WaitUntil(TFunctionRef<bool()> Condition, const double TimeoutSeconds = DefaultTimeoutSeconds)
	{
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!Condition())
		{
			if (FPlatformTime::Seconds() >= Deadline)
			{
				return Condition();
			}

			UE::Trace::Update();
			FPlatformProcess::SleepNoStats(0.005f);
		}

		return true;
	}

	/** Polls and ticks the core ticker, which runs the work deferred to the game thread */
	bool TickUntil(TFunctionRef<bool()> Condition, const double TimeoutSeconds = DefaultTimeoutSeconds, const float DeltaTime = 0.f)
	{
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!Condition())
		{
			if (FPlatformTime::Seconds() >= Deadline)
			{
				return Condition();
			}

			FTSTicker::GetCoreTicker().Tick(DeltaTime);
			UE::Trace::Update();
			FPlatformProcess::SleepNoStats(0.005f);
		}

		return true;
	}

	/** Stops the trace as another tool would; Stop is refused while the connection is still pending */
	bool StopTraceExternally()
	{
		bool bStopAccepted = false;
		WaitUntil([&bStopAccepted]()
			{
				bStopAccepted = FTraceAuxiliary::Stop();
				return bStopAccepted;
			});

		return bStopAccepted;
	}

	void TracePayload(const int32 NumBytes)
	{
		// Random bytes keep the trace packet compression from shrinking the payload below the relay limits
		static uint32 RandomState = 0x9E3779B9u;
		constexpr int32 ChunkSize = 1024;
		uint8 Chunk[ChunkSize];
		for (int32 Written = 0; Written < NumBytes; Written += ChunkSize)
		{
			for (uint8& Byte : Chunk)
			{
				RandomState ^= RandomState << 13;
				RandomState ^= RandomState >> 17;
				RandomState ^= RandomState << 5;
				Byte = static_cast<uint8>(RandomState);
			}

			UE_TRACE_LOG(TraceBasedDebuggerTests, Payload, TraceBasedDebuggerTestPayloadChannel)
				<< Payload.Data(Chunk, ChunkSize);
		}
	}

	/** Sets a console variable for one test and restores the original value */
	class FScopedConsoleVariable
	{
	public:
		FScopedConsoleVariable(const TCHAR* Name, const TCHAR* Value)
			: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
		{
			if (Variable)
			{
				OriginalValue = Variable->GetString();
				Set(Value);
			}
		}

		~FScopedConsoleVariable()
		{
			if (Variable)
			{
				Set(*OriginalValue);
			}
		}

		bool IsValid() const
		{
			return Variable != nullptr;
		}

	private:
		void Set(const TCHAR* Value)
		{
			// Setting at the current priority keeps a lower-priority restore from being refused
			const EConsoleVariableFlags Priority = static_cast<EConsoleVariableFlags>(Variable->GetFlags() & ECVF_SetByMask);
			Variable->SetWithCurrentPriority(Value, NAME_None, Priority, Priority);
		}

		IConsoleVariable* Variable = nullptr;
		FString OriginalValue;
	};

	enum class ERelayExecutorMode : uint8
	{
		/** Dequeues every bunch, as a connected transport does */
		Drain,
		/** Leaves the bunches queued, as a stalled transport does */
		Hold
	};

	class FTestRuntime final : public FRuntimeModule
	{
	public:
		FTestRuntime()
			: FRuntimeModule(LogTraceBasedDebuggerRuntimeTests, FGuid::NewGuid())
		{
			DebuggerName = TEXT("TraceBasedDebuggerRuntimeTests");
		}

		virtual ~FTestRuntime() override
		{
			// The base destructor leaves the trace delegates, the clock ticker and the relay pump bound to this instance
			OnStoppedHook = {};
			if (IsRecording())
			{
				StopRecording();
			}

			UnregisterCurrentExternalRelayExecutor();
		}

		void RegisterTestRelayExecutor()
		{
			RegisterExternalRelayExecutor(FRelayTraceDataDelegate::CreateRaw(this, &FTestRuntime::HandleRelayData));
		}

		/** Called once, on the game thread, inside the next OnRecordingStoppedInternal */
		TFunction<void()> OnStoppedHook;

		std::atomic<int32> StartingCount{0};
		std::atomic<int32> StartedCount{0};
		std::atomic<int32> StoppedCount{0};
		std::atomic<int32> StartFailedCount{0};

		/** Hook call order; each hook stores the next sequence number */
		std::atomic<int32> Sequence{0};
		std::atomic<int32> LastStartingSequence{0};
		std::atomic<int32> LastStartedSequence{0};
		std::atomic<int32> LastStoppedSequence{0};

		std::atomic<ERelayExecutorMode> RelayMode{ERelayExecutorMode::Drain};
		std::atomic<int32> RelayExecutions{0};
		std::atomic<const FRelayTraceDataWriter*> LastRelayWriter{nullptr};
		std::atomic<int64> RelayedBytes{0};
		std::atomic<int32> LastRelayedBunchSize{0};

		/** Set by the test right after the executor is unregistered; any later call is late */
		std::atomic<bool> bExecutorUnregistered{false};
		std::atomic<int32> LateRelayExecutions{0};

	protected:
		virtual void OnRecordingStartingInternal() override
		{
			LastStartingSequence.store(++Sequence);
			++StartingCount;
		}

		virtual void OnRecordingStartedInternal() override
		{
			LastStartedSequence.store(++Sequence);
			++StartedCount;
		}

		virtual void OnRecordingStartFailedInternal(const FText& FailureReason) override
		{
			++StartFailedCount;
		}

		virtual void OnRecordingStoppedInternal() override
		{
			LastStoppedSequence.store(++Sequence);
			++StoppedCount;

			// Moved out first, so a hook that starts and stops a recording cannot run itself again
			const TFunction<void()> Hook = MoveTemp(OnStoppedHook);
			OnStoppedHook = {};
			if (Hook)
			{
				Hook();
			}
		}

		virtual void OnEnableRequiredTraceChannelsInternal() override
		{
			UE::Trace::ToggleChannel(PayloadChannelName, true);
		}

	private:
		void HandleRelayData(FRelayTraceDataWriter& Writer)
		{
			if (bExecutorUnregistered.load())
			{
				++LateRelayExecutions;
			}

			++RelayExecutions;
			LastRelayWriter.store(&Writer);
			if (RelayMode.load() == ERelayExecutorMode::Drain)
			{
				for (TOptional<TUniquePtr<FBufferArchive>> Bunch = Writer.DequeuePendingBunch(); Bunch.IsSet(); Bunch = Writer.DequeuePendingBunch())
				{
					const int32 BunchSize = Bunch.GetValue() ? Bunch.GetValue()->Num() : 0;
					RelayedBytes += BunchSize;
					LastRelayedBunchSize.store(BunchSize);
				}
			}
		}
	};

	/** Owns the per-case state: baseline channels, temp trace files and the dialog guard */
	class FTestContext
	{
	public:
		explicit FTestContext(FAutomationTestBase& InTest)
			: Test(InTest)
			, UnattendedGuard(MakeShared<UE::FUnattendedScriptScope>())
			, Directory(FPaths::ProjectSavedDir() / TEXT("Automation/TraceBasedDebuggerRuntimeTests"))
			, bOriginalPayloadChannel(IsChannelEnabled(PayloadChannelName))
			, bOriginalBaselineChannel(IsChannelEnabled(BaselineChannelName))
		{
			IFileManager::Get().MakeDirectory(*Directory, true);
			UE::Trace::ToggleChannel(PayloadChannelName, false);
			UE::Trace::ToggleChannel(BaselineChannelName, true);
			BaselineChannels = SnapshotChannels();
		}

		~FTestContext()
		{
			Test.TestTrue(TEXT("The case leaves no trace session open"), WaitUntil(&IsTraceClosed));
			for (const FString& File : TraceFiles)
			{
				IFileManager::Get().Delete(*File, false, false, true);
				IFileManager::Get().Delete(*(File + TEXT(".utrace")), false, false, true);
			}

			UE::Trace::ToggleChannel(PayloadChannelName, bOriginalPayloadChannel);
			UE::Trace::ToggleChannel(BaselineChannelName, bOriginalBaselineChannel);

			// The start failure and unexpected stop dialogs open from the core ticker, so the guard is released by a ticker queued after them
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([UnattendedGuard = UnattendedGuard](float)
				{
					return false;
				}));
		}

		FString MakeTraceFile()
		{
			FString File = Directory / FGuid::NewGuid().ToString();
			TraceFiles.Add(File);
			return File;
		}

		bool StartFile(FTestRuntime& Runtime)
		{
			const TArray<FString> Arguments{TEXT("-tracefile=") + MakeTraceFile()};
			Runtime.StartRecording(Arguments);
			return Runtime.IsRecording() && WaitUntil(&IsTraceOpen);
		}

		bool StartRelay(FTestRuntime& Runtime)
		{
			FStartRecordingCommandMessage Command;
			Command.InstanceId = FApp::GetInstanceId();
			Command.RecordingMode = ERecordingMode::Live;
			Command.TransportMode = ETraceTransportMode::Relay;
			Runtime.StartRecording(Command);
			return Runtime.IsRecording() && WaitUntil(&IsTraceOpen);
		}

		bool WaitForStarted(const FTestRuntime& Runtime, const int32 ExpectedStarts)
		{
			return WaitUntil([&Runtime, ExpectedStarts]()
				{
					return Runtime.StartedCount.load() >= ExpectedStarts;
				});
		}

		/** Compares only the channels that existed before the case, since channels can register during it */
		bool TestChannelsMatchBaseline(const TCHAR* What)
		{
			const TMap<FString, bool> Current = SnapshotChannels();
			TArray<FString> Mismatches;
			for (const TPair<FString, bool>& Baseline : BaselineChannels)
			{
				const bool* const CurrentState = Current.Find(Baseline.Key);
				if (!CurrentState || *CurrentState != Baseline.Value)
				{
					Mismatches.Add(FString::Printf(TEXT("%s expected %d"), *Baseline.Key, Baseline.Value ? 1 : 0));
				}
			}

			return Test.TestTrue(FString::Printf(TEXT("%s (mismatches: %s)"), What, *FString::Join(Mismatches, TEXT(", "))), Mismatches.IsEmpty());
		}

		FAutomationTestBase& Test;

	private:
		TSharedRef<UE::FUnattendedScriptScope> UnattendedGuard;
		FString Directory;
		TArray<FString> TraceFiles;
		TMap<FString, bool> BaselineChannels;
		bool bOriginalPayloadChannel = false;
		bool bOriginalBaselineChannel = false;
	};

	void TestStartStop(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		FTestRuntime Runtime;
		if (!Test.TestTrue(TEXT("The recording starts"), Context.StartFile(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The connection hook runs"), Context.WaitForStarted(Runtime, 1));
		Test.TestTrue(TEXT("The required channel is enabled once connected"), IsChannelEnabled(PayloadChannelName));
		Test.TestFalse(TEXT("Other channels stay disabled during the recording"), IsChannelEnabled(BaselineChannelName));
		Test.TestTrue(TEXT("IsRecording is true while recording"), Runtime.IsRecording());

		Runtime.StopRecording();
		Test.TestFalse(TEXT("IsRecording is false after the stop"), Runtime.IsRecording());
		Test.TestTrue(TEXT("The stop returns with the trace closed"), IsTraceClosed());
		Test.TestEqual(TEXT("The starting hook runs once"), Runtime.StartingCount.load(), 1);
		Test.TestEqual(TEXT("The started hook runs once"), Runtime.StartedCount.load(), 1);
		Test.TestEqual(TEXT("The stopped hook runs once"), Runtime.StoppedCount.load(), 1);
		Test.TestTrue(TEXT("The hooks run in order"), Runtime.LastStartingSequence.load() < Runtime.LastStartedSequence.load()
			&& Runtime.LastStartedSequence.load() < Runtime.LastStoppedSequence.load());
		Context.TestChannelsMatchBaseline(TEXT("The stop restores the channels"));
	}

	void TestStopBeforeConnection(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		IConsoleVariable* const DisconnectTimeout = IConsoleManager::Get().FindConsoleVariable(TEXT("tracebaseddebuggers.MaxTimeToWaitForDisconnectSeconds"));
		const double StopDeadline = DisconnectTimeout ? DisconnectTimeout->GetFloat() : DefaultTimeoutSeconds;
		FTestRuntime Runtime;

		// The trace worker promotes the connection on its own cadence, so the first stop most likely runs while it is still pending
		const TArray<FString> Arguments{TEXT("-tracefile=") + Context.MakeTraceFile()};
		Runtime.StartRecording(Arguments);
		const bool bConnectedBeforeImmediateStop = Runtime.StartedCount.load() > 0;
		double StopStartTime = FPlatformTime::Seconds();
		Runtime.StopRecording();
		double StopDuration = FPlatformTime::Seconds() - StopStartTime;
		Test.AddInfo(FString::Printf(TEXT("Immediate stop: connection established before the stop = %d, stop took %.3f s"), bConnectedBeforeImmediateStop ? 1 : 0, StopDuration));
		Test.TestTrue(TEXT("An immediate stop returns before the stop deadline"), StopDuration < StopDeadline);
		Test.TestTrue(TEXT("An immediate stop returns with the trace closed"), IsTraceClosed());
		Test.TestFalse(TEXT("An immediate stop ends the recording"), Runtime.IsRecording());
		Test.TestEqual(TEXT("An immediate stop runs the stopped hook once"), Runtime.StoppedCount.load(), 1);

		const int32 StartedAfterImmediateStop = Runtime.StartedCount.load();
		Test.TestTrue(TEXT("The started hook runs at most once"), StartedAfterImmediateStop <= 1);
		TickUntil([]()
			{
				return false;
			}, 0.1);
		Test.TestEqual(TEXT("No connection hook runs after the stop returns"), Runtime.StartedCount.load(), StartedAfterImmediateStop);

		if (!Test.TestTrue(TEXT("The second recording starts"), Context.StartFile(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The second recording connects before its stop"), Context.WaitForStarted(Runtime, StartedAfterImmediateStop + 1));
		StopStartTime = FPlatformTime::Seconds();
		Runtime.StopRecording();
		StopDuration = FPlatformTime::Seconds() - StopStartTime;
		Test.AddInfo(FString::Printf(TEXT("Stop after the connection took %.3f s"), StopDuration));
		Test.TestTrue(TEXT("A stop after the connection returns before the stop deadline"), StopDuration < StopDeadline);
		Test.TestTrue(TEXT("A stop after the connection returns with the trace closed"), IsTraceClosed());
		Test.TestEqual(TEXT("Each stop runs the stopped hook once"), Runtime.StoppedCount.load(), 2);
		Context.TestChannelsMatchBaseline(TEXT("Both stops restore the channels"));
	}

	void TestStartStopCycles(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		constexpr int32 NumCycles = 200;
		constexpr double MaxCycleSeconds = 0.5;
		FTestRuntime Runtime;
		const TSharedRef<const FRecordingTimeSource, ESPMode::ThreadSafe> Clock = Runtime.GetRecordingTimeSource();

		std::atomic<bool> bStopReader{false};
		std::atomic<int64> NumReads{0};
		std::atomic<int64> NumRecordingReads{0};
		std::atomic<int32> NumNegativeClockReads{0};
		TFuture<void> Reader = Async(EAsyncExecution::Thread, [&Runtime, Clock, &bStopReader, &NumReads, &NumRecordingReads, &NumNegativeClockReads]()
			{
				while (!bStopReader.load())
				{
					if (Runtime.IsRecording())
					{
						++NumRecordingReads;
					}

					const TOptional<float> Time = Clock->ReadTime();
					if (Time.IsSet() && Time.GetValue() < 0.f)
					{
						++NumNegativeClockReads;
					}

					++NumReads;
				}
			});
		ON_SCOPE_EXIT
		{
			bStopReader.store(true);
			Reader.Wait();
		};

		int32 NumFailedStarts = 0;
		int32 NumSlowCycles = 0;
		double SlowestCycle = 0.;
		for (int32 Cycle = 0; Cycle < NumCycles; ++Cycle)
		{
			const double CycleStartTime = FPlatformTime::Seconds();
			const TArray<FString> Arguments{TEXT("-tracefile=") + Context.MakeTraceFile()};
			Runtime.StartRecording(Arguments);
			if (!Runtime.IsRecording())
			{
				++NumFailedStarts;
			}

			Runtime.StopRecording();
			const double CycleDuration = FPlatformTime::Seconds() - CycleStartTime;
			SlowestCycle = FMath::Max(SlowestCycle, CycleDuration);
			if (CycleDuration > MaxCycleSeconds || !IsTraceClosed())
			{
				++NumSlowCycles;
			}
		}

		bStopReader.store(true);
		Reader.Wait();

		Test.AddInfo(FString::Printf(TEXT("Slowest cycle took %.3f s; %d connection hooks ran; the reader made %lld reads, %lld while recording"),
			SlowestCycle, Runtime.StartedCount.load(), NumReads.load(), NumRecordingReads.load()));
		Test.TestEqual(TEXT("Every start is accepted"), NumFailedStarts, 0);
		Test.TestEqual(TEXT("Every cycle ends with the trace closed within its bound"), NumSlowCycles, 0);
		Test.TestEqual(TEXT("Every start runs the starting hook"), Runtime.StartingCount.load(), NumCycles);
		Test.TestEqual(TEXT("Every stop runs the stopped hook"), Runtime.StoppedCount.load(), NumCycles);
		Test.TestTrue(TEXT("The reader thread ran during the cycles"), NumReads.load() > 0);
		Test.TestEqual(TEXT("The reader never sees a negative clock"), NumNegativeClockReads.load(), 0);
		Test.TestFalse(TEXT("IsRecording ends false"), Runtime.IsRecording());
		Test.TestTrue(TEXT("The trace ends closed"), IsTraceClosed());
		Context.TestChannelsMatchBaseline(TEXT("The cycles restore the channels"));
	}

	void TestRelayRestart(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		const FScopedConsoleVariable BunchSize(TEXT("tracebaseddebuggers.MaxBytesPerRelayChunk"), TEXT("4096"));
		FTestRuntime Runtime;
		Runtime.RegisterTestRelayExecutor();
		if (!Test.TestTrue(TEXT("The relay recording starts"), Context.StartRelay(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The relay recording connects"), Context.WaitForStarted(Runtime, 1));
		TracePayload(64 * 1024);
		Test.TestTrue(TEXT("The first writer relays data"), WaitUntil([&Runtime]()
			{
				return Runtime.RelayExecutions.load() > 0;
			}));

		// The trace closes on its worker, so the first IO handle can still reference the first writer here,
		// and a final flush into the closed writer is refused. TraceLog closes the handle on the first refusal,
		// so the error appears at most once, but whether it appears depends on the worker timing
		Test.AddExpectedError(RefusedTraceWriteError, EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedMessagePlain(UnexpectedStopWarning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		Test.TestTrue(TEXT("Another tool stops the trace"), StopTraceExternally());
		Test.TestFalse(TEXT("The external stop ends the recording"), Runtime.IsRecording());
		const FRelayTraceDataWriter* const FirstWriter = Runtime.GetRelayTraceWriterInstance();
		Test.TestTrue(TEXT("The external stop closes the first writer"), FirstWriter && FirstWriter->IsClosed());

		if (!UE::Trace::IsTracing())
		{
			Test.AddWarning(TEXT("Skipped the overlap: the first trace closed before the restart, so the restart did not wait for the first IO handle"));
		}

		Runtime.LastRelayWriter.store(nullptr);
		if (!Test.TestTrue(TEXT("The relay recording restarts"), Context.StartRelay(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The restarted relay recording connects"), Context.WaitForStarted(Runtime, 2));
		const FRelayTraceDataWriter* const SecondWriter = Runtime.GetRelayTraceWriterInstance();
		Test.TestTrue(TEXT("The restart creates an open writer"), SecondWriter && !SecondWriter->IsClosed());
		TracePayload(64 * 1024);
		Test.TestTrue(TEXT("The second writer relays data"), WaitUntil([&Runtime, SecondWriter]()
			{
				return SecondWriter && Runtime.LastRelayWriter.load() == SecondWriter;
			}));

		Runtime.StopRecording();
		Test.TestTrue(TEXT("The stop closes the second writer"), Runtime.GetRelayTraceWriterInstance() && Runtime.GetRelayTraceWriterInstance()->IsClosed());
		Context.TestChannelsMatchBaseline(TEXT("The relay recordings restore the channels"));
	}

	void TestUnregisterRelayExecutor(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		const FScopedConsoleVariable BunchSize(TEXT("tracebaseddebuggers.MaxBytesPerRelayChunk"), TEXT("4096"));
		FTestRuntime Runtime;
		Runtime.RegisterTestRelayExecutor();
		if (!Test.TestTrue(TEXT("The relay recording starts"), Context.StartRelay(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The relay recording connects"), Context.WaitForStarted(Runtime, 1));
		TracePayload(64 * 1024);
		Test.TestTrue(TEXT("The executor relays data"), WaitUntil([&Runtime]()
			{
				return Runtime.RelayExecutions.load() > 0;
			}));

		// Queued payload keeps the trace worker writing while the executor is unregistered
		TracePayload(256 * 1024);
		Runtime.UnregisterCurrentExternalRelayExecutor();
		Runtime.bExecutorUnregistered.store(true);
		const int32 ExecutionsAtUnregister = Runtime.RelayExecutions.load();

		TracePayload(64 * 1024);
		WaitUntil([]()
			{
				return false;
			}, 0.2);
		Test.AddInfo(FString::Printf(TEXT("%d relay calls ran before the unregister"), ExecutionsAtUnregister));
		Test.TestEqual(TEXT("No relay call starts after the unregister returns"), Runtime.LateRelayExecutions.load(), 0);

		Runtime.StopRecording();
		Test.TestEqual(TEXT("The final flush on stop does not call the unregistered executor"), Runtime.LateRelayExecutions.load(), 0);
		Context.TestChannelsMatchBaseline(TEXT("The relay recording restores the channels"));
	}

	/** Relay transports close their connection from the stopped hook, so the final partial bunch has to reach the executor before it */
	void TestRelayFinalBunchBeforeStoppedHook(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		constexpr int32 MaxBytesPerBunch = 4096;
		const FScopedConsoleVariable BunchSize(TEXT("tracebaseddebuggers.MaxBytesPerRelayChunk"), *FString::FromInt(MaxBytesPerBunch));
		FTestRuntime Runtime;
		Runtime.RegisterTestRelayExecutor();
		if (!Test.TestTrue(TEXT("The relay recording starts"), Context.StartRelay(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The relay recording connects"), Context.WaitForStarted(Runtime, 1));
		TracePayload(64 * 1024);
		Test.TestTrue(TEXT("The executor relays data"), WaitUntil([&Runtime]()
			{
				return Runtime.RelayExecutions.load() > 0;
			}));

		bool bStoppedHookRan = false;
		bool bWriterClosedAtStoppedHook = false;
		bool bBunchesPendingAtStoppedHook = true;
		int64 RelayedBytesAtStoppedHook = 0;
		int32 RelayExecutionsAtStoppedHook = 0;
		int32 LastBunchSizeAtStoppedHook = 0;
		Runtime.OnStoppedHook = [&Runtime, &bStoppedHookRan, &bWriterClosedAtStoppedHook, &bBunchesPendingAtStoppedHook, &RelayedBytesAtStoppedHook, &RelayExecutionsAtStoppedHook, &LastBunchSizeAtStoppedHook]()
			{
				const FRelayTraceDataWriter* const Writer = Runtime.GetRelayTraceWriterInstance();
				bStoppedHookRan = true;
				bWriterClosedAtStoppedHook = Writer && Writer->IsClosed();
				bBunchesPendingAtStoppedHook = !Writer || Writer->HasPendingBunches();
				RelayedBytesAtStoppedHook = Runtime.RelayedBytes.load();
				RelayExecutionsAtStoppedHook = Runtime.RelayExecutions.load();
				LastBunchSizeAtStoppedHook = Runtime.LastRelayedBunchSize.load();
			};

		// Traced right before the stop, so the trace worker is still filling the writer's current bunch when the stop starts
		const int64 RelayedBytesBeforeFinalPayload = Runtime.RelayedBytes.load();
		constexpr int32 FinalPayloadBytes = 10 * 1024 + 123;
		TracePayload(FinalPayloadBytes);
		Runtime.StopRecording();

		Test.AddInfo(FString::Printf(TEXT("%lld bytes relayed before the stopped hook; the last bunch held %d bytes"), RelayedBytesAtStoppedHook, LastBunchSizeAtStoppedHook));
		if (!Test.TestTrue(TEXT("The stop runs the stopped hook"), bStoppedHookRan))
		{
			return;
		}

		Test.TestTrue(TEXT("The writer is closed before the stopped hook, so its incomplete bunch is flushed"), bWriterClosedAtStoppedHook);
		Test.TestFalse(TEXT("The executor has taken every bunch, the flushed one included, before the stopped hook"), bBunchesPendingAtStoppedHook);
		Test.TestTrue(TEXT("The payload traced right before the stop reaches the executor before the stopped hook"), RelayedBytesAtStoppedHook - RelayedBytesBeforeFinalPayload >= FinalPayloadBytes);
		Test.TestTrue(TEXT("Every relayed bunch fits the bunch limit"), LastBunchSizeAtStoppedHook > 0 && LastBunchSizeAtStoppedHook <= MaxBytesPerBunch);
		Test.TestEqual(TEXT("No relay call runs after the stopped hook"), Runtime.RelayExecutions.load(), RelayExecutionsAtStoppedHook);
		Test.TestEqual(TEXT("No bytes are relayed after the stopped hook"), Runtime.RelayedBytes.load(), RelayedBytesAtStoppedHook);
		Context.TestChannelsMatchBaseline(TEXT("The relay recording restores the channels"));
	}

	/** Writes payload into a stalled relay until its writer overflows, which closes the trace */
	bool OverflowRelay()
	{
		constexpr int32 MaxWrites = 256;
		int32 NumWrites = 0;
		return WaitUntil([&NumWrites]()
			{
				if (NumWrites < MaxWrites)
				{
					++NumWrites;
					TracePayload(256 * 1024);
				}

				return !UE::Trace::IsTracing();
			}, 10.);
	}

	void TestRelayOverflow(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		const FScopedConsoleVariable BunchSize(TEXT("tracebaseddebuggers.MaxBytesPerRelayChunk"), TEXT("4096"));
		const FScopedConsoleVariable PendingLimit(TEXT("tracebaseddebuggers.MaxPendingBytesInRelayWriter"), TEXT("2097152"));
		FTestRuntime Runtime;
		Runtime.RelayMode.store(ERelayExecutorMode::Hold);
		Runtime.RegisterTestRelayExecutor();
		if (!Test.TestTrue(TEXT("The relay recording starts"), Context.StartRelay(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The relay recording connects"), Context.WaitForStarted(Runtime, 1));
		Test.AddExpectedErrorPlain(TEXT("Relay writer has overflowed"), EAutomationExpectedErrorFlags::Contains, 1);
		Test.AddExpectedError(RefusedTraceWriteError, EAutomationExpectedErrorFlags::Contains, 0);
		if (!Test.TestTrue(TEXT("The stalled relay overflows and the trace closes"), OverflowRelay()))
		{
			return;
		}

		Test.TestTrue(TEXT("The recording stays active until the game thread handles the overflow"), Runtime.IsRecording());
		Test.TestTrue(TEXT("The game thread stops the recording"), TickUntil([&Runtime]()
			{
				return !Runtime.IsRecording();
			}));
		Test.TestEqual(TEXT("The overflow runs the stopped hook once"), Runtime.StoppedCount.load(), 1);
		Test.TestTrue(TEXT("The trace is closed after the overflow"), IsTraceClosed());
		Context.TestChannelsMatchBaseline(TEXT("The overflow stop restores the channels"));
	}

	void TestRelayOverflowThenRestart(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		const FScopedConsoleVariable BunchSize(TEXT("tracebaseddebuggers.MaxBytesPerRelayChunk"), TEXT("4096"));
		const FScopedConsoleVariable PendingLimit(TEXT("tracebaseddebuggers.MaxPendingBytesInRelayWriter"), TEXT("2097152"));
		FTestRuntime Runtime;
		Runtime.RelayMode.store(ERelayExecutorMode::Hold);
		Runtime.RegisterTestRelayExecutor();
		if (!Test.TestTrue(TEXT("The relay recording starts"), Context.StartRelay(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The relay recording connects"), Context.WaitForStarted(Runtime, 1));
		Test.AddExpectedError(RefusedTraceWriteError, EAutomationExpectedErrorFlags::Contains, 0);
		if (!Test.TestTrue(TEXT("The stalled relay overflows and the trace closes"), OverflowRelay()))
		{
			return;
		}

		// The overflow handling waits on the core ticker, and the stop and restart run before the next tick
		Runtime.StopRecording();
		Runtime.RelayMode.store(ERelayExecutorMode::Drain);
		if (!Test.TestTrue(TEXT("The relay recording restarts in the same frame"), Context.StartRelay(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The restarted recording connects"), TickUntil([&Runtime]()
			{
				return Runtime.StartedCount.load() >= 2;
			}));
		TickUntil([]()
			{
				return false;
			}, 0.1);
		Test.TestTrue(TEXT("The queued overflow of the first writer leaves the new recording running"), Runtime.IsRecording());
		Test.TestEqual(TEXT("Only the explicit stop ran the stopped hook"), Runtime.StoppedCount.load(), 1);

		Runtime.StopRecording();
		Context.TestChannelsMatchBaseline(TEXT("The relay recordings restore the channels"));
	}

	void TestExternalStop(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		FTestRuntime Runtime;
		if (!Test.TestTrue(TEXT("The recording starts"), Context.StartFile(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The recording connects"), Context.WaitForStarted(Runtime, 1));
		Test.AddExpectedMessagePlain(UnexpectedStopWarning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		Test.TestTrue(TEXT("Another tool stops the trace"), StopTraceExternally());
		Test.TestFalse(TEXT("The external stop ends the recording"), Runtime.IsRecording());
		Test.TestEqual(TEXT("The external stop runs the stopped hook once"), Runtime.StoppedCount.load(), 1);
		Test.TestTrue(TEXT("The trace closes after the external stop"), WaitUntil(&IsTraceClosed));
		Context.TestChannelsMatchBaseline(TEXT("The external stop restores the channels"));
	}

	void TestExternalStopAfterOwnStop(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		FTestRuntime Runtime;
		if (!Test.TestTrue(TEXT("The first recording starts"), Context.StartFile(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The first recording connects"), Context.WaitForStarted(Runtime, 1));
		Runtime.StopRecording();
		if (!Test.TestTrue(TEXT("The second recording starts"), Context.StartFile(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The second recording connects"), Context.WaitForStarted(Runtime, 2));
		Test.AddExpectedMessagePlain(UnexpectedStopWarning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		Test.TestTrue(TEXT("Another tool stops the second trace"), StopTraceExternally());
		Test.TestFalse(TEXT("The external stop ends the second recording"), Runtime.IsRecording());
		Test.TestEqual(TEXT("Each recording runs the stopped hook once"), Runtime.StoppedCount.load(), 2);
		Test.TestTrue(TEXT("The trace closes after the external stop"), WaitUntil(&IsTraceClosed));
		Context.TestChannelsMatchBaseline(TEXT("The stops restore the channels"));
	}

	void TestWorkerExternalStop(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		FTestRuntime Runtime;
		if (!Test.TestTrue(TEXT("The recording starts"), Context.StartFile(Runtime))
			|| !Test.TestTrue(TEXT("The recording connects"), Context.WaitForStarted(Runtime, 1)))
		{
			return;
		}

		bool bStoppedOnGameThread = false;
		Runtime.OnStoppedHook = [&bStoppedOnGameThread]()
		{
			bStoppedOnGameThread = IsInGameThread();
		};
		Test.AddExpectedMessagePlain(UnexpectedStopWarning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		TFuture<bool> WorkerStop = Async(EAsyncExecution::Thread, &StopTraceExternally);
		Test.TestTrue(TEXT("A worker stops the trace"), WorkerStop.Get());
		Test.TestEqual(TEXT("The worker has not run the stop hook"), Runtime.StoppedCount.load(), 0);
		Test.TestTrue(TEXT("The game thread completes the stop"), TickUntil([&Runtime]()
		{
			return !Runtime.IsRecording();
		}));
		Test.TestTrue(TEXT("The stop hook runs on the game thread"), bStoppedOnGameThread);
		Test.TestEqual(TEXT("The stop hook runs once"), Runtime.StoppedCount.load(), 1);
		Test.TestTrue(TEXT("The worker's trace closes"), WaitUntil(&IsTraceClosed));
		Context.TestChannelsMatchBaseline(TEXT("The worker's stop restores the channels"));
	}

	void TestWorkerExternalStopThenTakeover(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		FTestRuntime First;
		FTestRuntime Second;
		if (!Test.TestTrue(TEXT("The first recording starts"), Context.StartFile(First))
			|| !Test.TestTrue(TEXT("The first recording connects"), Context.WaitForStarted(First, 1)))
		{
			return;
		}

		Test.AddExpectedMessagePlain(UnexpectedStopWarning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		TFuture<bool> WorkerStop = Async(EAsyncExecution::Thread, &StopTraceExternally);
		Test.TestTrue(TEXT("A worker stops the first trace"), WorkerStop.Get());
		Test.TestTrue(TEXT("The first trace closes before the ticker runs"), WaitUntil(&IsTraceClosed));
		Test.TestEqual(TEXT("The first stop hook is still queued"), First.StoppedCount.load(), 0);
		if (!Test.TestTrue(TEXT("A second runtime takes over before the ticker runs"), Context.StartFile(Second))
			|| !Test.TestTrue(TEXT("The second recording connects"), Context.WaitForStarted(Second, 1)))
		{
			return;
		}

		Test.TestEqual(TEXT("Takeover finishes the first stop"), First.StoppedCount.load(), 1);
		FTSTicker::GetCoreTicker().Tick(0.f);
		Test.TestTrue(TEXT("The queued stop leaves the second recording active"), Second.IsRecording());
		Test.TestEqual(TEXT("The queued stop leaves the first hook count unchanged"), First.StoppedCount.load(), 1);
		Second.StopRecording();
		Context.TestChannelsMatchBaseline(TEXT("Takeover preserves the first recording's channel baseline"));
	}

	void TestTakeover(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		FTestRuntime First;
		FTestRuntime Second;
		if (!Test.TestTrue(TEXT("The first runtime starts"), Context.StartFile(First)))
		{
			return;
		}

		Test.TestTrue(TEXT("The first runtime connects"), Context.WaitForStarted(First, 1));
		Test.AddExpectedMessagePlain(UnexpectedStopWarning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const double TakeoverStartTime = FPlatformTime::Seconds();
		const bool bSecondStarted = Context.StartFile(Second);
		Test.AddInfo(FString::Printf(TEXT("The takeover took %.3f s"), FPlatformTime::Seconds() - TakeoverStartTime));
		if (!Test.TestTrue(TEXT("The second runtime takes over the trace"), bSecondStarted))
		{
			return;
		}

		Test.TestFalse(TEXT("The takeover ends the first recording"), First.IsRecording());
		Test.TestEqual(TEXT("The takeover runs the first stopped hook once"), First.StoppedCount.load(), 1);
		Test.TestTrue(TEXT("The second runtime connects"), Context.WaitForStarted(Second, 1));
		Test.TestTrue(TEXT("The second recording has its required channel"), IsChannelEnabled(PayloadChannelName));

		Second.StopRecording();
		Test.TestEqual(TEXT("The second stop runs the second stopped hook once"), Second.StoppedCount.load(), 1);
		Test.TestEqual(TEXT("The second stop does not run the first stopped hook again"), First.StoppedCount.load(), 1);
		Context.TestChannelsMatchBaseline(TEXT("Both recordings restore the channels"));

		FTestRuntime Replacement;
		if (!Test.TestTrue(TEXT("The first runtime starts again"), Context.StartFile(First))
			|| !Test.TestTrue(TEXT("The new recording connects"), Context.WaitForStarted(First, 2)))
		{
			return;
		}

		First.OnStoppedHook = [&Context, &Replacement]()
		{
			if (WaitUntil(&IsTraceClosed))
			{
				Context.StartFile(Replacement);
			}
		};

		Test.AddExpectedMessagePlain(UnexpectedStopWarning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		Test.AddExpectedErrorPlain(TEXT("Another recording started while stopping the active trace session"),
			EAutomationExpectedErrorFlags::Contains, 1);
		Test.TestFalse(TEXT("The new takeover yields to the stop hook's recording"), Context.StartFile(Second));
		Test.TestTrue(TEXT("The stop hook's recording remains active"), Replacement.IsRecording());
		Test.TestEqual(TEXT("The takeover leaves the replacement stop hook alone"), Replacement.StoppedCount.load(), 0);
		if (Replacement.IsRecording())
		{
			Test.TestTrue(TEXT("The replacement recording connects"), Context.WaitForStarted(Replacement, 1));
			Replacement.StopRecording();
		}
		Context.TestChannelsMatchBaseline(TEXT("Stopping the replacement restores the original channels"));
	}

	void TestStartFailsWhenTraceCannotDisconnect(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;

		// With no wait, the disconnect check follows the stop request immediately, while the other trace still needs a worker pass to close
		const FScopedConsoleVariable DisconnectTimeout(TEXT("tracebaseddebuggers.MaxTimeToWaitForDisconnectSeconds"), TEXT("0"));
		if (!Test.TestTrue(TEXT("The disconnect timeout console variable exists"), DisconnectTimeout.IsValid()))
		{
			return;
		}

		const FString OtherToolFile = Context.MakeTraceFile();
		if (!Test.TestTrue(TEXT("Another tool starts a trace"), FTraceAuxiliary::Start(FTraceAuxiliary::EConnectionType::File, *OtherToolFile, nullptr)))
		{
			return;
		}

		ON_SCOPE_EXIT
		{
			WaitUntil([]()
				{
					return IsTraceClosed() || FTraceAuxiliary::Stop();
				});
			WaitUntil(&IsTraceClosed);
		};

		FTestRuntime Runtime;
		const TSharedRef<const FRecordingTimeSource, ESPMode::ThreadSafe> Clock = Runtime.GetRecordingTimeSource();
		Test.AddExpectedErrorPlain(TEXT("Failed to Stop active Trace Session"), EAutomationExpectedErrorFlags::Contains, 1);
		const TArray<FString> Arguments{TEXT("-tracefile=") + Context.MakeTraceFile()};
		Runtime.StartRecording(Arguments);

		Test.TestFalse(TEXT("The start fails"), Runtime.IsRecording());
		Test.TestEqual(TEXT("The failed start does not run the starting hook"), Runtime.StartingCount.load(), 0);
		Test.TestEqual(TEXT("The failed start runs the failure hook once"), Runtime.StartFailedCount.load(), 1);
		Test.TestFalse(TEXT("The failed start leaves the clock unset"), Clock->ReadTime().IsSet());
		Context.TestChannelsMatchBaseline(TEXT("The failed start leaves the channels unchanged"));
	}

	void TestStopHookRestart(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		FTestRuntime Runtime;
		if (!Test.TestTrue(TEXT("The first recording starts"), Context.StartFile(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The first recording connects"), Context.WaitForStarted(Runtime, 1));
		bool bRestartedFromHook = false;
		Runtime.OnStoppedHook = [&Context, &Runtime, &bRestartedFromHook]()
			{
				bRestartedFromHook = Context.StartFile(Runtime) && Context.WaitForStarted(Runtime, 2);
			};

		Runtime.StopRecording();
		Test.TestTrue(TEXT("The stop hook starts and connects a new recording"), bRestartedFromHook);
		Test.TestTrue(TEXT("The new recording outlives the stop that started it"), Runtime.IsRecording());
		Test.TestTrue(TEXT("The new recording keeps its required channel"), IsChannelEnabled(PayloadChannelName));
		Test.TestFalse(TEXT("The new recording keeps the other channels disabled"), IsChannelEnabled(BaselineChannelName));

		Runtime.StopRecording();
		Context.TestChannelsMatchBaseline(TEXT("The final stop restores the channels from before the first recording"));
	}

	void TestStopHookStartsOtherRuntime(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		FTestRuntime First;
		FTestRuntime Second;
		if (!Test.TestTrue(TEXT("The first runtime starts"), Context.StartFile(First)))
		{
			return;
		}

		Test.TestTrue(TEXT("The first runtime connects"), Context.WaitForStarted(First, 1));
		bool bSecondStartedFromHook = false;
		First.OnStoppedHook = [&Context, &Second, &bSecondStartedFromHook]()
			{
				bSecondStartedFromHook = Context.StartFile(Second) && Context.WaitForStarted(Second, 1);
			};

		First.StopRecording();
		Test.TestTrue(TEXT("The first stop hook starts and connects the second runtime"), bSecondStartedFromHook);
		Test.TestFalse(TEXT("The first runtime stops"), First.IsRecording());
		Test.TestTrue(TEXT("The second recording outlives the first stop"), Second.IsRecording());
		Test.TestTrue(TEXT("The second recording keeps its required channel"), IsChannelEnabled(PayloadChannelName));
		Test.TestFalse(TEXT("The second recording keeps the other channels disabled"), IsChannelEnabled(BaselineChannelName));

		Second.StopRecording();
		Test.TestEqual(TEXT("The second stop does not run the first stopped hook again"), First.StoppedCount.load(), 1);
		Context.TestChannelsMatchBaseline(TEXT("The second stop restores the channels from before the first recording"));
	}

	void TestExtensionChannelRestoration(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		FTestRuntime Runtime;
		if (!Test.TestTrue(TEXT("The recording starts"), Context.StartFile(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The recording connects"), Context.WaitForStarted(Runtime, 1));
		Test.TestTrue(TEXT("The required channel is enabled"), IsChannelEnabled(PayloadChannelName));

		// An extension restores the channel snapshot it took after the connection
		Runtime.OnStoppedHook = [&Test]()
			{
				Test.TestFalse(TEXT("The recording channel is disabled before stop hooks"), IsChannelEnabled(PayloadChannelName));
				Test.TestTrue(TEXT("The baseline channel is enabled before stop hooks"), IsChannelEnabled(BaselineChannelName));
				UE::Trace::ToggleChannel(PayloadChannelName, true);
				UE::Trace::ToggleChannel(BaselineChannelName, false);
			};

		Runtime.StopRecording();
		Context.TestChannelsMatchBaseline(TEXT("The runtime restore runs after the extension restore"));
	}

	void TestRecordingClock(FTestContext& Context)
	{
		FAutomationTestBase& Test = Context.Test;
		FTestRuntime Runtime;
		const TSharedRef<const FRecordingTimeSource, ESPMode::ThreadSafe> Clock = Runtime.GetRecordingTimeSource();
		Test.TestFalse(TEXT("The clock is unset before the first start"), Clock->ReadTime().IsSet());
		if (!Test.TestTrue(TEXT("The recording starts"), Context.StartFile(Runtime)))
		{
			return;
		}

		Test.TestTrue(TEXT("The clock reads zero or more once the start is accepted"), Clock->ReadTime().Get(-1.f) >= 0.f);
		Test.TestTrue(TEXT("The recording connects"), Context.WaitForStarted(Runtime, 1));

		// The trace worker adds the clock ticker after the connection hook
		Test.TestTrue(TEXT("The clock ticker runs"), TickUntil([&Clock]()
			{
				return Clock->ReadTime().Get(0.f) > 0.f;
			}, DefaultTimeoutSeconds, 0.01f));

		std::atomic<bool> bStopReader{false};
		std::atomic<int64> NumReads{0};
		std::atomic<int32> NumInvalidReads{0};
		TFuture<void> Reader = Async(EAsyncExecution::Thread, [Clock, &bStopReader, &NumReads, &NumInvalidReads]()
			{
				float PreviousTime = -1.f;
				while (!bStopReader.load())
				{
					const TOptional<float> Time = Clock->ReadTime();
					if (!Time.IsSet() || Time.GetValue() < PreviousTime)
					{
						++NumInvalidReads;
					}

					PreviousTime = Time.Get(PreviousTime);
					++NumReads;
				}
			});
		ON_SCOPE_EXIT
		{
			bStopReader.store(true);
			Reader.Wait();
		};

		const float TimeBeforeTicks = Clock->ReadTime().Get(-1.f);
		constexpr int32 NumTicks = 5;
		constexpr float TickDelta = 0.1f;
		for (int32 TickIndex = 0; TickIndex < NumTicks; ++TickIndex)
		{
			FTSTicker::GetCoreTicker().Tick(TickDelta);
			FPlatformProcess::SleepNoStats(0.005f);
		}

		const float TimeAfterTicks = Clock->ReadTime().Get(-1.f);
		bStopReader.store(true);
		Reader.Wait();

		Test.TestEqual(TEXT("Each tick adds its delta to the clock"), TimeAfterTicks - TimeBeforeTicks, static_cast<float>(NumTicks) * TickDelta, 1.e-3f);
		Test.TestEqual(TEXT("The module reads the same clock"), Runtime.GetAccumulatedRecordingTime(), TimeAfterTicks);
		Test.TestTrue(TEXT("The reader thread ran during the recording"), NumReads.load() > 0);
		Test.TestEqual(TEXT("Another thread reads a set, non-decreasing clock during the recording"), NumInvalidReads.load(), 0);

		Runtime.StopRecording();
		Test.TestFalse(TEXT("The stop unsets the clock"), Clock->ReadTime().IsSet());
		Test.TestEqual(TEXT("The module reads zero after the stop"), Runtime.GetAccumulatedRecordingTime(), 0.f);
		FTSTicker::GetCoreTicker().Tick(TickDelta);
		Test.TestFalse(TEXT("A tick after the stop leaves the clock unset"), Clock->ReadTime().IsSet());

		FStartRecordingCommandMessage Command;
		Command.InstanceId = FApp::GetInstanceId();
		Command.RecordingMode = static_cast<ERecordingMode>(MAX_uint8);
		Command.TransportMode = ETraceTransportMode::FileSystem;
#if DO_ENSURE
		// An ensure fires once per process, so it is re-armed and the expected one is counted
		ResetEnsureState();
		int32 NumExpectedEnsures = 0;
		TFunction<bool(const FEnsureHandlerArgs&)> PreviousEnsureHandler = GetEnsureHandler();
		SetEnsureHandler([&NumExpectedEnsures, PreviousEnsureHandler](const FEnsureHandlerArgs& Args)
			{
				if (FCStringAnsi::Strcmp(Args.Expression, "bIsRecording") == 0
					&& FCString::Strstr(Args.Message, TEXT("The start recording command was called with invalid arguments")))
				{
					++NumExpectedEnsures;
					return true;
				}

				return PreviousEnsureHandler ? PreviousEnsureHandler(Args) : false;
			});
		ON_SCOPE_EXIT
		{
			SetEnsureHandler(MoveTemp(PreviousEnsureHandler));
		};
#endif

		Test.AddExpectedErrorPlain(TEXT("ReportRecordingStartFailure"), EAutomationExpectedErrorFlags::Contains, 1);
		Runtime.StartRecording(Command);
#if DO_ENSURE
		Test.TestEqual(TEXT("The invalid start fires its expected ensure once"), NumExpectedEnsures, 1);
#endif
		Test.TestFalse(TEXT("The invalid start fails"), Runtime.IsRecording());
		Test.TestEqual(TEXT("The invalid start runs the failure hook once"), Runtime.StartFailedCount.load(), 1);
		Test.TestFalse(TEXT("The failed start unsets the clock"), Clock->ReadTime().IsSet());
		Test.TestEqual(TEXT("The module reads zero after the failed start"), Runtime.GetAccumulatedRecordingTime(), 0.f);
		Context.TestChannelsMatchBaseline(TEXT("The stop and the failed start restore the channels"));
	}

	struct FRuntimeTestCase
	{
		const TCHAR* Name;
		void (*Run)(FTestContext&);
	};

	const FRuntimeTestCase RuntimeTestCases[] =
	{
		{TEXT("StartStop"), &TestStartStop},
		{TEXT("StopBeforeConnection"), &TestStopBeforeConnection},
		{TEXT("StartStopCycles"), &TestStartStopCycles},
		{TEXT("RelayRestart"), &TestRelayRestart},
		{TEXT("UnregisterRelayExecutor"), &TestUnregisterRelayExecutor},
		{TEXT("RelayFinalBunchBeforeStoppedHook"), &TestRelayFinalBunchBeforeStoppedHook},
		{TEXT("RelayOverflow"), &TestRelayOverflow},
		{TEXT("RelayOverflowThenRestart"), &TestRelayOverflowThenRestart},
		{TEXT("ExternalStop"), &TestExternalStop},
		{TEXT("ExternalStopAfterOwnStop"), &TestExternalStopAfterOwnStop},
		{TEXT("WorkerExternalStop"), &TestWorkerExternalStop},
		{TEXT("WorkerExternalStopThenTakeover"), &TestWorkerExternalStopThenTakeover},
		{TEXT("Takeover"), &TestTakeover},
		{TEXT("StartFailsWhenTraceCannotDisconnect"), &TestStartFailsWhenTraceCannotDisconnect},
		{TEXT("StopHookRestart"), &TestStopHookRestart},
		{TEXT("StopHookStartsOtherRuntime"), &TestStopHookStartsOtherRuntime},
		{TEXT("ExtensionChannelRestoration"), &TestExtensionChannelRestoration},
		{TEXT("RecordingClock"), &TestRecordingClock},
	};
} // UE::TraceBasedDebuggers::Tests

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FTraceBasedDebuggerRuntimeTest, "System.TraceBasedDebugger.Runtime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FTraceBasedDebuggerRuntimeTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const UE::TraceBasedDebuggers::Tests::FRuntimeTestCase& TestCase : UE::TraceBasedDebuggers::Tests::RuntimeTestCases)
	{
		OutBeautifiedNames.Add(TestCase.Name);
		OutTestCommands.Add(TestCase.Name);
	}
}

bool FTraceBasedDebuggerRuntimeTest::RunTest(const FString& Parameters)
{
	using namespace UE::TraceBasedDebuggers::Tests;

	const FRuntimeTestCase* SelectedCase = nullptr;
	for (const FRuntimeTestCase& TestCase : RuntimeTestCases)
	{
		if (Parameters == TestCase.Name)
		{
			SelectedCase = &TestCase;
			break;
		}
	}

	if (!SelectedCase)
	{
		AddError(FString::Printf(TEXT("Unknown test case %s"), *Parameters));
		return false;
	}

	// A case takes over the trace and cannot restore a session another tool started
	if (!IsTraceClosed())
	{
		AddWarning(TEXT("Skipped: another trace session is active."));
		return true;
	}

	{
		FTestContext Context(*this);
		SelectedCase->Run(Context);
	}

	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_TRACE_BASED_DEBUGGERS && UE_TRACE_ENABLED
