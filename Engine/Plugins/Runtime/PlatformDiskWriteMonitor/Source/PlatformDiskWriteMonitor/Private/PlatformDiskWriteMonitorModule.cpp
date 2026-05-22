// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlatformDiskWriteMonitorModule.h"
#include "PlatformDiskWriteMonitorProvider.h"
#include "Features/IModularFeatures.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/ThreadSafeBool.h"
#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Stats/Stats.h"
#include "ProfilingDebugging/CsvProfiler.h"

DECLARE_STATS_GROUP(TEXT("PlatformDiskWriteMonitor"), STATGROUP_PlatformDiskWriteMonitor, STATCAT_Advanced);
DECLARE_DWORD_COUNTER_STAT(TEXT("Bytes Written (MiB)"),          STAT_DiskWriteBytesWrittenMiB,    STATGROUP_PlatformDiskWriteMonitor);
DECLARE_DWORD_COUNTER_STAT(TEXT("Budget Remaining (MiB)"),       STAT_DiskWriteBudgetRemainingMiB, STATGROUP_PlatformDiskWriteMonitor);
DECLARE_DWORD_COUNTER_STAT(TEXT("Ops Count"),                    STAT_DiskWriteOpsCount,           STATGROUP_PlatformDiskWriteMonitor);
DECLARE_DWORD_COUNTER_STAT(TEXT("Ops Remaining"),                STAT_DiskWriteOpsRemaining,       STATGROUP_PlatformDiskWriteMonitor);

CSV_DEFINE_CATEGORY(PlatformDiskWriteMonitor, true);
CSV_DEFINE_STAT(PlatformDiskWriteMonitor, BytesWrittenMiB);
CSV_DEFINE_STAT(PlatformDiskWriteMonitor, BudgetRemainingMiB);
CSV_DEFINE_STAT(PlatformDiskWriteMonitor, OpsCount);
CSV_DEFINE_STAT(PlatformDiskWriteMonitor, OpsRemaining);

bool GPlatformDiskWriteMonitorCollectStats = true;
static FAutoConsoleVariableRef CVarPlatformDiskWriteMonitorCollectStats(
	TEXT("PlatformDiskWrite.CollectStats"),
	GPlatformDiskWriteMonitorCollectStats,
	TEXT("Enables automatic collection of CSV and performance stats for disk write monitoring."));


class FPlatformDiskWriteMonitorModule : public IPlatformDiskWriteMonitorModule
{
public:
	virtual void StartupModule() override
	{
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FPlatformDiskWriteMonitorModule::OnEndFrame);
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);


#if !UE_BUILD_SHIPPING
		if (DebugDrawHandle.IsValid())
		{
			UDebugDrawService::Unregister(DebugDrawHandle);
			DebugDrawHandle.Reset();
		}
#endif // UE_BUILD_SHIPPING
	}

	virtual IDiskWriteMonitorProvider* GetProvider() const override
	{
		if (IModularFeatures::Get().IsModularFeatureAvailable(IDiskWriteMonitorProvider::GetModularFeatureName()))
		{
			return &IModularFeatures::Get().GetModularFeature<IDiskWriteMonitorProvider>(IDiskWriteMonitorProvider::GetModularFeatureName());
		}
		return nullptr;
	}

	virtual const FDiskWriteStats& GetLatestWriteStats() const override
	{
		return CachedStats;
	}

private:
	void OnEndFrame()
	{
		if (IDiskWriteMonitorProvider* Provider = GetProvider())
		{
			CachedStats = Provider->GetLatestWriteStats();
		}

		if (GPlatformDiskWriteMonitorCollectStats)
		{
			if (CachedStats.ByteLimit > 0)
			{
				const uint32 BudgetRemainingMiB = (uint32)(CachedStats.BytesRemaining / (1024 * 1024));
				const uint32 BytesWrittenMiB    = (uint32)(FMath::Max<int64>(0, (int64)CachedStats.ByteLimit - (int64)CachedStats.BytesRemaining) / (1024 * 1024));

				SET_DWORD_STAT(STAT_DiskWriteBytesWrittenMiB,    BytesWrittenMiB);
				SET_DWORD_STAT(STAT_DiskWriteBudgetRemainingMiB, BudgetRemainingMiB);

				CSV_CUSTOM_STAT_DEFINED(BytesWrittenMiB,    (int32)BytesWrittenMiB,    ECsvCustomStatOp::Set);
				CSV_CUSTOM_STAT_DEFINED(BudgetRemainingMiB, (int32)BudgetRemainingMiB, ECsvCustomStatOp::Set);
			}

			if (CachedStats.OpsLimit > 0)
			{
				const uint32 OpsCount = CachedStats.OpsLimit - FMath::Min(CachedStats.OpsRemaining, CachedStats.OpsLimit);

				SET_DWORD_STAT(STAT_DiskWriteOpsCount,     OpsCount);
				SET_DWORD_STAT(STAT_DiskWriteOpsRemaining, CachedStats.OpsRemaining);

				CSV_CUSTOM_STAT_DEFINED(OpsCount,     (int32)OpsCount,                  ECsvCustomStatOp::Set);
				CSV_CUSTOM_STAT_DEFINED(OpsRemaining, (int32)CachedStats.OpsRemaining,  ECsvCustomStatOp::Set);
			}
		}
	}


	FDelegateHandle EndFrameHandle;
	FDiskWriteStats CachedStats;

#if !UE_BUILD_SHIPPING
public:
	void SetDebugShow();
	void StartDebugTest(int32 NumWrites, float MiBPerWrite, float SecondsPerWrite);

private:
	void OnDebugDraw(UCanvas* Canvas, APlayerController*);

	FDelegateHandle DebugDrawHandle;
	FThreadSafeBool bTestRunning{false};
#endif // UE_BUILD_SHIPPING
};










#if !UE_BUILD_SHIPPING

static FAutoConsoleCommand CmdDebugShow(
	TEXT("PlatformDiskWrite.DebugShow"),
	TEXT("Toggle on-screen disk write stats."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformDiskWriteMonitorModule* Module = FModuleManager::LoadModulePtr<FPlatformDiskWriteMonitorModule>("PlatformDiskWriteMonitor");
		if (Module)
		{
			Module->SetDebugShow();
		}
	})
);

static FAutoConsoleCommand CmdDebugTest(
	TEXT("PlatformDiskWrite.DebugTest"),
	TEXT("[NumWrites=10] [MiBPerWrite=0.5] [SecondsPerWrite=2.0] Write test data to exercise disk write stats."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformDiskWriteMonitorModule* Module = FModuleManager::LoadModulePtr<FPlatformDiskWriteMonitorModule>("PlatformDiskWriteMonitor");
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
	TEXT("PlatformDiskWrite.DebugExhaustTest"),
	TEXT("[WindowSeconds=<platform window>] Run a write test to exhaust the platform's byte limit."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformDiskWriteMonitorModule* Module = FModuleManager::LoadModulePtr<FPlatformDiskWriteMonitorModule>("PlatformDiskWriteMonitor");
		if (Module)
		{
			const FDiskWriteStats& Stats = Module->GetLatestWriteStats();
			if (Stats.ByteLimit > 0)
			{
				const float PlatformWindowS = Stats.WindowMS / 1000.0f;
				const float TestWindowS     = Args.Num() > 0 ? FMath::Max(1.0f, FCString::Atof(*Args[0])) : PlatformWindowS;
				const float WindowScale     = TestWindowS / PlatformWindowS;
				const float ByteLimitMiB = Stats.ByteLimit / (1024.0f * 1024.0f);
				const float RemainingMiB = Stats.BytesRemaining / (1024.0f * 1024.0f);

				if (Stats.OpsLimit > 0)
				{
					// ops-constrained: compress ops into the test window but write only the remaining budget
					const int32 NumWrites       = FMath::Max(1, (int32)(Stats.OpsLimit * WindowScale));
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
	TEXT("PlatformDiskWrite.DebugAdvisedTest"),
	TEXT("[Seconds=30] Write at the current advised rate for the given duration."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformDiskWriteMonitorModule* Module = FModuleManager::LoadModulePtr<FPlatformDiskWriteMonitorModule>("PlatformDiskWriteMonitor");
		if (Module)
		{
			const FDiskWriteStats& Stats = Module->GetLatestWriteStats();
			if (Stats.ByteLimit > 0 && Stats.AdvisedWriteRate > 0 && Stats.AdvisedWriteRate != MAX_uint64)
			{
				const float DurationS      = Args.Num() > 0 ? FMath::Max(1.0f, FCString::Atof(*Args[0])) : 30.0f;
				const float AdvisedMiBPerS = Stats.AdvisedWriteRate / (1024.0f * 1024.0f);

				if (Stats.AdvisedOpsRate > 0 && Stats.AdvisedOpsRate != MAX_uint32)
				{
					// ops-constrained: space writes at the advised op rate
					const int32 NumWrites       = FMath::Max(1, (int32)(DurationS * Stats.AdvisedOpsRate / 60.0f));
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

void FPlatformDiskWriteMonitorModule::SetDebugShow()
{
	if (DebugDrawHandle.IsValid())
	{
		UDebugDrawService::Unregister(DebugDrawHandle);
		DebugDrawHandle.Reset();
	}
	else
	{
		DebugDrawHandle = UDebugDrawService::Register(TEXT("Game"), FDebugDrawDelegate::CreateRaw(this, &FPlatformDiskWriteMonitorModule::OnDebugDraw));
	}
}


void FPlatformDiskWriteMonitorModule::StartDebugTest(int32 NumWrites, float MiBPerWrite, float SecondsPerWrite)
{
	if (bTestRunning)
	{
		UE_LOG(LogTemp, Warning, TEXT("DiskWriteTest: a test is already running"));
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
	const FString SaveDir = FPaths::HasProjectPersistentDownloadDir() ? FPaths::ProjectPersistentDownloadDir() : FPaths::ProjectSavedDir();
	State->Path = SaveDir / TEXT("DiskMonTest.tmp");
	State->Handle = TUniquePtr<IFileHandle>(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*State->Path));
	if (!State->Handle)
	{
		UE_LOG(LogTemp, Warning, TEXT("DiskWriteTest: failed to open %s"), *State->Path);
		return;
	}

	bTestRunning = true;
	UE_LOG(LogTemp, Log, TEXT("Starting DiskWriteTest: %d x %.2f MiB every %.1fs -> %s"), NumWrites, MiBPerWrite, SecondsPerWrite, *State->Path);
	auto DiskWriteMonitorTest = [this, State](float DeltaTime)
	{
		if (State->WritesRemaining <= 0 && !State->bWriteInProgress)
		{
			UE_LOG(LogTemp, Log, TEXT("Finished DiskWriteTest for %s"), *State->Path);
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
				UE_LOG(LogTemp, Log, TEXT("DiskWriteTest : writing %lld bytes (%d writes remaining)"), State->BytesPerWrite, State->WritesRemaining);
				State->Handle->Write(State->Buffer.GetData(), State->BytesPerWrite);
				State->bWriteInProgress = false;
			});
		}

		return true;
	};
	FTSTicker::GetCoreTicker().AddTicker(TEXT("DiskWriteMonitorTest"), 0.0f, DiskWriteMonitorTest);
}

void FPlatformDiskWriteMonitorModule::OnDebugDraw(UCanvas* Canvas, APlayerController*)
{
	UFont* Font = GEngine->GetSmallFont();
	const float X = Canvas->ClipX * 0.6f;
	float Y = 50.0f;

	auto DrawText = [&](const FString& Text, const FColor& Color)
	{
		float TextWidth, TextHeight;
		Canvas->TextSize(Font, Text, TextWidth, TextHeight);
		FCanvasTextItem Item(FVector2D(X, Y), FText::FromString(Text), Font, FLinearColor(Color));
		Item.EnableShadow(FLinearColor::Black);
		Canvas->DrawItem(Item);
		Y += TextHeight + 2.0f;
	};

	auto GetPercentColor = [](float Percent)
	{
		if (Percent > 75.0f)
		{
			return FColor::Red;
		}
		else if (Percent > 50.0f)
		{
			return FColor::Yellow;
		}
		else
		{
			return FColor::Green;
		}
	};

	DrawText(TEXT("[PlatformDiskWriteMonitor]"), FColor::White);

	IDiskWriteMonitorProvider* Provider = GetProvider();
	if (Provider == nullptr)
	{
		DrawText(TEXT("no registered platform provider"), FColor::White);
		return;
	}

	if (CachedStats.ByteLimit > 0)
	{
		const float ByteLimitMiB    = CachedStats.ByteLimit / (1024.0f * 1024.0f);
		const float BytesWrittenMiB = ByteLimitMiB - CachedStats.BytesRemaining / (1024.0f * 1024.0f);
		const float BytePercent     = BytesWrittenMiB / ByteLimitMiB * 100.0f;
		const FString AdvisedStr    = CachedStats.AdvisedWriteRate == MAX_uint64 ? TEXT("unlimited") : FString::Printf(TEXT("%.3f MiB/s"), CachedStats.AdvisedWriteRate / (1024.0f * 1024.0f));
		const FString MaxStr        = CachedStats.MaxWriteRate     == MAX_uint64 ? TEXT("unlimited") : FString::Printf(TEXT("%.3f MiB/s"), CachedStats.MaxWriteRate     / (1024.0f * 1024.0f));
		DrawText(FString::Printf(TEXT("%.1f / %.1f MiB (%.1f%%)  Window: %llumin  Advised: %s  Max: %s"), BytesWrittenMiB, ByteLimitMiB, BytePercent, CachedStats.WindowMS / 60000, *AdvisedStr, *MaxStr), GetPercentColor(BytePercent));
	}

	if (CachedStats.OpsLimit > 0)
	{
		const uint32 OpsCount  = CachedStats.OpsLimit - FMath::Min(CachedStats.OpsRemaining, CachedStats.OpsLimit);
		const float OpsPercent = (float)OpsCount / CachedStats.OpsLimit * 100.0f;
		DrawText(FString::Printf(TEXT("%u / %u ops (%.1f%%)  Advised: %u ops/min"), OpsCount, CachedStats.OpsLimit, OpsPercent, CachedStats.AdvisedOpsRate), GetPercentColor(OpsPercent));
	}

	TArray<FString> ExtraLines;
	Provider->GetDebugLines(ExtraLines);
	for (const FString& Line : ExtraLines)
	{
		DrawText(Line, FColor::White);
	}

	if (bTestRunning)
	{
		DrawText(TEXT("[test running]"), FColor::Yellow);
	}
}

#endif // !UE_BUILD_SHIPPING


IMPLEMENT_MODULE(FPlatformDiskWriteMonitorModule, PlatformDiskWriteMonitor);
