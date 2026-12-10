// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlatformWriteMonitorModule.h"
#include "PlatformWriteMonitorProvider.h"
#include "PlatformWriteMonitorHud.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/ThreadSafeBool.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Templates/UniquePtr.h"


#if !UE_BUILD_SHIPPING


class FPlatformWriteDebugModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		OnScreenMessagesHandle = FCoreDelegates::OnGetOnScreenMessages.AddRaw(this, &FPlatformWriteDebugModule::OnGetOnScreenMessages);
		HudPanel = MakeUnique<FPlatformWriteMonitorHud>();
	}

	virtual void ShutdownModule() override
	{
		HudPanel.Reset();
		FCoreDelegates::OnGetOnScreenMessages.Remove(OnScreenMessagesHandle);
	}

	void ToggleInfoDisplay();
	void ToggleSubscriberDisplay();
	void StartDebugTest(int32 NumWrites, float MiBPerWrite, float SecondsPerWrite);

private:
	void OnGetOnScreenMessages(FCoreDelegates::FSeverityMessageMap& OutMessages);
	static FString FormatBytesPerMinRate(double BytesPerSec);

	TUniquePtr<FPlatformWriteMonitorHud> HudPanel;
	FDelegateHandle OnScreenMessagesHandle;
	FThreadSafeBool bTestRunning{false};
	bool            bShowInfoLines{false};
	bool            bShowSubscriberLines{false};
};



static FAutoConsoleCommand CmdDebugShow(
	TEXT("PlatformWrite.DebugShow"),
	TEXT("Toggle on-screen disk write stats."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformWriteDebugModule* Module = FModuleManager::LoadModulePtr<FPlatformWriteDebugModule>("PlatformWriteDebug");
		if (Module)
		{
			Module->ToggleInfoDisplay();
		}
	})
);

static FAutoConsoleCommand CmdDebugShowSubscribers(
	TEXT("PlatformWrite.DebugShowSubscribers"),
	TEXT("Toggle on-screen per-subscriber write budget stats."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformWriteDebugModule* Module = FModuleManager::LoadModulePtr<FPlatformWriteDebugModule>("PlatformWriteDebug");
		if (Module)
		{
			Module->ToggleSubscriberDisplay();
		}
	})
);

static FAutoConsoleCommand CmdDebugTest(
	TEXT("PlatformWrite.DebugTest"),
	TEXT("[NumWrites=10] [MiBPerWrite=0.5] [SecondsPerWrite=2.0] Write test data to exercise disk write stats."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformWriteDebugModule* Module = FModuleManager::LoadModulePtr<FPlatformWriteDebugModule>("PlatformWriteDebug");
		if (Module)
		{
			const int32 NumWrites       = Args.Num() > 0 ? FMath::Max(1, FCString::Atoi(*Args[0])) : 10;
			const float MiBPerWrite     = Args.Num() > 1 ? FCString::Atof(*Args[1]) : 0.5f;
			const float SecondsPerWrite = Args.Num() > 2 ? FMath::Max(0.0f, FCString::Atof(*Args[2])) : 2.0f;
			Module->StartDebugTest(NumWrites, MiBPerWrite, SecondsPerWrite);
		}
	})
);

static FAutoConsoleCommand CmdDebugExhaustTest(
	TEXT("PlatformWrite.DebugExhaustTest"),
	TEXT("[WindowSeconds=<platform window>] Run a write test to exhaust the platform's byte limit."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformWriteDebugModule* Module = FModuleManager::LoadModulePtr<FPlatformWriteDebugModule>("PlatformWriteDebug");
		if (Module)
		{
			const FPlatformWriteInfo Info = IPlatformWriteMonitorModule::Get().GetLatestWriteInfo();
			if (Info.ByteLimit > 0)
			{
				const float PlatformWindowS = Info.WindowMS / 1000.0f;
				const float TestWindowS     = Args.Num() > 0 ? FMath::Max(1.0f, FCString::Atof(*Args[0])) : PlatformWindowS;
				const float WindowScale     = TestWindowS / PlatformWindowS;
				const float RemainingMiB    = Info.BytesRemaining / (1024.0f * 1024.0f);

				if (Info.OpsLimit > 0)
				{
					// ops-constrained: compress ops into the test window but write only the remaining budget
					const int32 NumWrites       = FMath::Max(1, (int32)(Info.OpsLimit * WindowScale));
					const float SecondsPerWrite = TestWindowS / NumWrites;
					const float MiBPerWrite     = RemainingMiB / NumWrites;
					Module->StartDebugTest(NumWrites, MiBPerWrite, SecondsPerWrite);
				}
				else
				{
					// bytes-only: spread the remaining budget across the test window; StartDebugTest caps individual writes and scales NumWrites accordingly
					const float SecondsPerWrite = 2.0f;
					const int32 NumWrites       = FMath::Max(1, (int32)(TestWindowS / SecondsPerWrite));
					const float MiBPerWrite     = RemainingMiB / NumWrites;
					Module->StartDebugTest(NumWrites, MiBPerWrite, SecondsPerWrite);
				}
			}
		}
	})
);

// this can be used to confirm the advised rate is correct. As long as nothing else is writing, the advised rate should remain unchanged while the test is running.
static FAutoConsoleCommand CmdDebugAdvisedTest(
	TEXT("PlatformWrite.DebugAdvisedTest"),
	TEXT("[Seconds=30] Write at the current advised rate for the given duration."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformWriteDebugModule* Module = FModuleManager::LoadModulePtr<FPlatformWriteDebugModule>("PlatformWriteDebug");
		if (Module)
		{
			const FPlatformWriteInfo Info = IPlatformWriteMonitorModule::Get().GetLatestWriteInfo();
			if (Info.ByteLimit > 0 && Info.AdvisedBytesPerSec > 0 && Info.AdvisedBytesPerSec != MAX_uint64)
			{
				const float DurationS      = Args.Num() > 0 ? FMath::Max(1.0f, FCString::Atof(*Args[0])) : 30.0f;
				const float AdvisedMiBPerS = Info.AdvisedBytesPerSec / (1024.0f * 1024.0f);

				if (Info.AdvisedOpsPerMin > 0 && Info.AdvisedOpsPerMin != MAX_uint32)
				{
					// ops-constrained: space writes at the advised op rate
					const int32 NumWrites       = FMath::Max(1, (int32)(DurationS * Info.AdvisedOpsPerMin / 60.0f));
					const float SecondsPerWrite = DurationS / NumWrites;
					const float MiBPerWrite     = AdvisedMiBPerS * SecondsPerWrite;
					Module->StartDebugTest(NumWrites, MiBPerWrite, SecondsPerWrite);
				}
				else
				{
					// bytes-only: write at the advised rate once per interval
					const float SecondsPerWrite = 2.0f;
					const int32 NumWrites       = FMath::Max(1, (int32)(DurationS / SecondsPerWrite));
					const float MiBPerWrite     = AdvisedMiBPerS * SecondsPerWrite;
					Module->StartDebugTest(NumWrites, MiBPerWrite, SecondsPerWrite);
				}
			}
		}
	})
);

void FPlatformWriteDebugModule::ToggleInfoDisplay()
{
	bShowInfoLines = !bShowInfoLines;
}

void FPlatformWriteDebugModule::ToggleSubscriberDisplay()
{
	bShowSubscriberLines = !bShowSubscriberLines;
}


void FPlatformWriteDebugModule::StartDebugTest(int32 NumWrites, float MiBPerWrite, float SecondsPerWrite)
{
	if (bTestRunning)
	{
		UE_LOGF(LogTemp, Warning, "DiskWriteTest: a test is already running");
		return;
	}

	struct FTestState
	{
		int32         WritesRemaining;
		float         TimeSinceLastWrite;
		float         SecondsPerWrite;
		int64                        BytesPerWrite;
		TArray<uint8> Buffer;
		FString       Path;
		TUniquePtr<IFileHandle>      Handle;
		FThreadSafeBool              bWriteInProgress{false};
	};

	// sanitize the parameters so the write size doesn't go over our reasonable buffer size
	constexpr float MaxMiBPerWrite = 128.0f;
	const float ActualMiBPerWrite  = FMath::Min(FMath::Max(0.0f, MiBPerWrite), MaxMiBPerWrite);
	const float WriteScale         = ActualMiBPerWrite > 0.0f ? FMath::Max(1.0f, MiBPerWrite / ActualMiBPerWrite) : 1.0f;
	const int64 BytesPerWrite      = FMath::Max(1LL, (int64)(ActualMiBPerWrite * 1024 * 1024));


	TSharedPtr<FTestState> State = MakeShared<FTestState>();
	State->WritesRemaining    = FMath::Max(1, (int32)(NumWrites * WriteScale));
	State->SecondsPerWrite    = SecondsPerWrite / WriteScale;
	State->TimeSinceLastWrite = State->SecondsPerWrite; // this ensures first write fires immediately
	State->BytesPerWrite      = BytesPerWrite;
	State->Buffer.SetNumZeroed(BytesPerWrite);
	if (FPaths::HasProjectPersistentDownloadDir())
	{
		// put the test into a realistic subfolder so any persistent storage quotas can be honored
		const FString SaveDir = FPaths::ProjectPersistentDownloadDir() / TEXT("IAS"); // @todo: could data-drive this path, but seems excessive?
		FPlatformFileManager::Get().GetPlatformFile().CreateDirectoryTree(*SaveDir);
		State->Path = SaveDir / TEXT("DiskMonTest.tmp");
	}
	else
	{
		State->Path = FPaths::ProjectSavedDir() / TEXT("DiskMonTest.tmp");
	}
	State->Handle = TUniquePtr<IFileHandle>(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*State->Path));
	if (!State->Handle)
	{
		UE_LOGF(LogTemp, Warning, "DiskWriteTest: failed to open %ls", *State->Path);
		return;
	}

	bTestRunning = true;
	UE_LOGF(LogTemp, Log, "Starting DiskWriteTest: %d x %.2f MiB every %.1fs -> %ls", NumWrites, MiBPerWrite, SecondsPerWrite, *State->Path);
	auto WriteMonitorTest = [this, State](float DeltaTime)
	{
		if (State->WritesRemaining <= 0 && !State->bWriteInProgress)
		{
			UE_LOGF(LogTemp, Log, "Finished DiskWriteTest for %ls", *State->Path);
			State->Handle.Reset(); // closes the file before we delete
			IFileManager::Get().Delete(*State->Path);
			bTestRunning = false;
			return false;
		}

		State->TimeSinceLastWrite += DeltaTime;
		if (State->TimeSinceLastWrite >= State->SecondsPerWrite && !State->bWriteInProgress)
		{
			State->bWriteInProgress = true;
			State->TimeSinceLastWrite -= State->SecondsPerWrite;
			State->WritesRemaining--;
			Async(EAsyncExecution::ThreadPool, [State]()
			{
				UE_LOGF(LogTemp, Log, "DiskWriteTest: writing %lld bytes (%d writes remaining)", State->BytesPerWrite, State->WritesRemaining);
				State->Handle->Write(State->Buffer.GetData(), State->BytesPerWrite);
				State->bWriteInProgress = false;
			});
		}

		return true;
	};
	FTSTicker::GetCoreTicker().AddTicker(TEXT("WriteMonitorTest"), 0.0f, WriteMonitorTest);
}


FString FPlatformWriteDebugModule::FormatBytesPerMinRate(double BytesPerSec)
{
	// Format a bytes/sec rate as a MiB/min or GiB/min string, whichever keeps the number readable.
	const double BytesPerMin = BytesPerSec * 60.0;
	if (BytesPerMin >= 1024.0 * 1024.0 * 1024.0)
	{
		return FString::Printf(TEXT("%.2f GiB/min"), BytesPerMin / (1024.0 * 1024.0 * 1024.0));
	}
	return FString::Printf(TEXT("%.2f MiB/min"), BytesPerMin / (1024.0 * 1024.0));
}


void FPlatformWriteDebugModule::OnGetOnScreenMessages(FCoreDelegates::FSeverityMessageMap& OutMessages)
{
	using ESeverity = FCoreDelegates::EOnScreenMessageSeverity;

	auto GetQuotaSeverity = [](EPlatformWriteQuota Quota)
	{
		switch (Quota)
		{
			case EPlatformWriteQuota::Exceeded: return ESeverity::Error;
			case EPlatformWriteQuota::Caution:  return ESeverity::Warning;
			default:                            return ESeverity::Info;
		}
	};

	auto AppendQuotaText = [](FStringBuilderBase& Message, float CautionSeconds, float ExceededSeconds, EPlatformWriteQuota CurrentQuota)
	{
		if (CautionSeconds <= 0.0f && ExceededSeconds <= 0.0f) // don't show quota state unless we've got anything useful
		{
			return;
		}

		Message.Appendf(TEXT("  [Quota %s:"), LexToString(CurrentQuota));
		if (CautionSeconds > 0.0f)
		{
			Message.Appendf(TEXT("  %.*fs cautioned"), (CautionSeconds < 1.0f ? 1 : 0), CautionSeconds);
		}
		if (ExceededSeconds > 0.0f)
		{
			Message.Appendf(TEXT("  %.*fs exceeded"), (ExceededSeconds < 1.0f ? 1 : 0), ExceededSeconds);
		}
		Message.Append(TEXT("]"));
	};

	IPlatformWriteMonitorModule& Module     = IPlatformWriteMonitorModule::Get();
	IPlatformWriteMonitorProvider* Provider = Module.GetProvider();
	const FPlatformWriteInfo Info           = Module.GetLatestWriteInfo();

	IPlatformWriteMonitorModule::FDebugInfo DebugInfo;
	Module.GetDebugInfo(DebugInfo);

	if (Provider && Info.ByteLimit > 0)
	{
		const float ByteLimitMiB    = Info.ByteLimit / (1024.0f * 1024.0f);
		const float BytesWrittenMiB = ByteLimitMiB - Info.BytesRemaining / (1024.0f * 1024.0f);
		const float BytePercent     = BytesWrittenMiB / ByteLimitMiB * 100.0f;
		const ESeverity Severity    = GetQuotaSeverity(Info.ByteQuota);
		if (bShowInfoLines || Severity != ESeverity::Info)
		{
			TStringBuilder<256> Message;
			Message.Appendf(TEXT("Platform write: %.1f / %.1f MiB (%.1f%%)  Window: %llumin  Advised: "), BytesWrittenMiB, ByteLimitMiB, BytePercent, Info.WindowMS / 60000);

			if (Info.AdvisedBytesPerSec == MAX_uint64)
			{
				Message.Append(TEXT("unlimited"));
			}
			else
			{
				Message.Append(FormatBytesPerMinRate(double(Info.AdvisedBytesPerSec)));
			}

			if (Info.MaxBytesPerSec != Info.AdvisedBytesPerSec) // don't show Max if it's not relevant
			{
				Message.Append(TEXT("  Max: "));
				if (Info.MaxBytesPerSec == MAX_uint64)
				{
					Message.Append(TEXT("unlimited"));
				}
				else
				{
					Message.Append(FormatBytesPerMinRate(double(Info.MaxBytesPerSec)));
				}
			}

			AppendQuotaText(Message, DebugInfo.ByteQuotaCautionSeconds, DebugInfo.ByteQuotaExceededSeconds, Info.ByteQuota);

			OutMessages.Add(Severity, FText::FromString(Message.ToString()));
		}
	}

	if (Provider && Info.OpsLimit > 0)
	{
		const uint32 OpsCount    = Info.OpsLimit - FMath::Min(Info.OpsRemaining, Info.OpsLimit);
		const float OpsPercent   = (float)OpsCount / Info.OpsLimit * 100.0f;
		const ESeverity Severity = GetQuotaSeverity(Info.OpsQuota);
		if (bShowInfoLines || Severity != ESeverity::Info)
		{
			TStringBuilder<256> Message;
			Message.Appendf(TEXT("Platform write: %u / %u ops (%.1f%%)  Advised: %u ops/min"), OpsCount, Info.OpsLimit, OpsPercent, Info.AdvisedOpsPerMin);

			AppendQuotaText(Message, DebugInfo.OpsQuotaCautionSeconds, DebugInfo.OpsQuotaExceededSeconds, Info.OpsQuota);

			OutMessages.Add(Severity, FText::FromString(Message.ToString()));
		}
	}

	if (bShowInfoLines)
	{
		if (Provider == nullptr)
		{
			OutMessages.Add(ESeverity::Info, FText::FromString(TEXT("Platform write: no registered platform provider")));
			return;
		}

		TArray<FString> ExtraLines;
		Provider->GetDebugLines(ExtraLines);
		for (const FString& Line : ExtraLines)
		{
			OutMessages.Add(ESeverity::Info, FText::FromString(Line));
		}

		if (bTestRunning)
		{
			OutMessages.Add(ESeverity::Warning, FText::FromString(TEXT("Platform write: debug test running...")));
		}
	}

	if (bShowSubscriberLines)
	{
		static const double MiB = 1024.0 * 1024.0;
		const int64 NowCycles   = FPlatformTime::Cycles64();

		for (const IPlatformWriteMonitorModule::FSubscriberDebugInfo& Subscriber : DebugInfo.Subscribers)
		{
			const float LastMiB               = Subscriber.LastWrittenBytes / float(MiB);
			const float SecondsSinceLastWrite = Subscriber.LastWriteSeconds > 0.0f ? (float)FPlatformTime::Seconds() - Subscriber.LastWriteSeconds : -1.0f;
			const double NextAllowedSeconds   = (Subscriber.NextAllowedCycles > NowCycles) ? double(Subscriber.NextAllowedCycles - NowCycles) * FPlatformTime::GetSecondsPerCycle64() : 0.0;

			FString RateStr;
			if (Subscriber.LastBytesPerSec >= double(MAX_int32))
			{
				RateStr = TEXT("unlimited");
			}
			else
			{
				RateStr = FormatBytesPerMinRate(Subscriber.LastBytesPerSec);
			}

			FString OpsStr;
			if (Subscriber.LastOpsPerMin > 0.0)
			{
				OpsStr = FString::Printf(TEXT("  ops=%.0f/min"), Subscriber.LastOpsPerMin);
			}

			FString WaitStr;
			if (NextAllowedSeconds > 0.0)
			{
				if (Subscriber.DelayReasonMsg != nullptr)
				{
					WaitStr = FString::Printf(TEXT("  waiting %.3fs (%s)"), NextAllowedSeconds, Subscriber.DelayReasonMsg);
				}
				else
				{
					WaitStr = FString::Printf(TEXT("  waiting %.3fs"), NextAllowedSeconds);
				}
			}
			else if (Subscriber.DelayReasonMsg != nullptr)
			{
				WaitStr = FString::Printf(TEXT("  deferred (%s)"), Subscriber.DelayReasonMsg);
			}
			else if (!Subscriber.bIsRegistered)
			{
				WaitStr = TEXT("  (inactive)");
			}
			else
			{
				WaitStr = TEXT("  ready");
			}


			const FString LastWriteStr = (SecondsSinceLastWrite >= 0.0f) ? FString::Printf(TEXT("  %.0fs ago"), SecondsSinceLastWrite) : FString(TEXT(""));
			OutMessages.Add(ESeverity::Info, FText::FromString(FString::Printf(TEXT("%s write throttler: %s%s  lastwrite=[%.2f MiB%s  %s  %s%s]"), *Subscriber.Name, LexToString(Subscriber.Urgency), *WaitStr, LastMiB, *LastWriteStr, LexToString(Subscriber.LastUrgency), *RateStr, *OpsStr)));
		}
	}
}



IMPLEMENT_MODULE(FPlatformWriteDebugModule, PlatformWriteDebug);

#else // !UE_BUILD_SHIPPING

// just a stub in shipping
IMPLEMENT_MODULE(FDefaultModuleImpl, PlatformWriteDebug);

#endif // !UE_BUILD_SHIPPING
