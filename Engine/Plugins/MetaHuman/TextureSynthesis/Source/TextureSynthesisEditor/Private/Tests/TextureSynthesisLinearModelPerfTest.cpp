// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Sort.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "LinearModel.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ResourceSource.h"
#include "Sha256.h"
#include "TextureSynthesisTestModel.h"
#include "LinearModelTests/LinearModelTestUtils.h"

namespace UE::TextureSynthesis::LinearModelPerfTests
{
	/** A loose bound of the median SynthesizeAlbedo time on the calling thread (about 1 ms measured on Linux); -TSPerfBudgetMs=<n> overrides it. */
	static constexpr double DefaultSynthesisBudgetMs = 50.0;

	struct FPerfStats
	{
		double Median = 0.0;
		double P90 = 0.0;
		double Min = 0.0;
		double Max = 0.0;
	};

	/** Nearest-rank percentiles of the samples. */
	static FPerfStats ComputeStats(TArray<double> Samples)
	{
		FPerfStats Stats;
		if (Samples.IsEmpty())
		{
			return Stats;
		}
		Algo::Sort(Samples);
		const auto Rank = [&Samples](double Fraction)
		{
			const int32 Index = FMath::Clamp(FMath::CeilToInt32(Fraction * Samples.Num()) - 1, 0, Samples.Num() - 1);
			return Samples[Index];
		};
		Stats.Median = Samples.Num() % 2 == 1 ? Samples[Samples.Num() / 2] : 0.5 * (Samples[Samples.Num() / 2 - 1] + Samples[Samples.Num() / 2]);
		Stats.P90 = Rank(0.9);
		Stats.Min = Samples[0];
		Stats.Max = Samples.Last();
		return Stats;
	}

	/** The CSV lines of one run, logged with the prefix TSPERF and written to -TSBaselineDir. */
	class FPerfLog
	{
	public:
		explicit FPerfLog(FAutomationTestBase& InTest)
			: Test(InTest)
		{
			Add(TEXT("TSPERF,measurement,case,threads,samples,median,p90,min,max,unit"));
		}

		void AddTimes(const FString& Measurement, const FString& Case, int32 NumThreads, const TArray<double>& Samples, const TCHAR* Unit)
		{
			const FPerfStats Stats = ComputeStats(Samples);
			Add(FString::Printf(TEXT("TSPERF,%s,%s,%d,%d,%.3f,%.3f,%.3f,%.3f,%s"),
				*Measurement, *Case, NumThreads, Samples.Num(), Stats.Median, Stats.P90, Stats.Min, Stats.Max, Unit));
		}

		void AddValue(const FString& Measurement, const FString& Case, int32 NumThreads, double Value, const TCHAR* Unit)
		{
			Add(FString::Printf(TEXT("TSPERF,%s,%s,%d,1,%.3f,%.3f,%.3f,%.3f,%s"), *Measurement, *Case, NumThreads, Value, Value, Value, Value, Unit));
		}

		void Add(const FString& Line)
		{
			Test.AddInfo(Line);
			Lines.Add(Line);
		}

		bool Save(const FString& Path) const
		{
			return FFileHelper::SaveStringArrayToFile(Lines, *Path);
		}

	private:
		FAutomationTestBase& Test;
		TArray<FString> Lines;
	};

	struct FPerfCase
	{
		int32 HFIndex;
		FVector2f VUi;
	};

	static FString CaseName(const FPerfCase& Case)
	{
		return FString::Printf(TEXT("chr%03d_vui%.2f_%.2f"), Case.HFIndex, Case.VUi.X, Case.VUi.Y);
	}

	static double ToMilliseconds(double Seconds)
	{
		return Seconds * 1000.0;
	}

	static double ToMegabytes(uint64 Bytes)
	{
		return static_cast<double>(Bytes) / (1024.0 * 1024.0);
	}
}

/**
 * CPU timings of the linear model on this machine: Init (the first in the process and a second one), SynthesizeAlbedo
 * on the calling thread and with the thread pool, GetSkinTone, PickerToVUi, and the memory that Init adds. A
 * measurement with one loose check: the median SynthesizeAlbedo time on the calling thread must stay within
 * DefaultSynthesisBudgetMs (or -TSPerfBudgetMs=<n>). It runs only when IsPerfRequested (LinearModelTestUtils.h), so
 * that it never slows the TextureSynthesis suite. Needs no RHI.
 * -TSPerfReps=<n> sets the repetitions (default 20), -TSPerfThreads=<n> the thread pool size (default 8, the value
 * DESIGN.md measures; the product's model.titan_threads default is 0). Writes linear_model_perf.csv to -TSBaselineDir.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLinearModelPerfTest,
	"TextureSynthesis.LinearModel.Perf", EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)

bool FTextureSynthesisLinearModelPerfTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModelPerfTests;

	if (!LinearModel::Tests::IsPerfRequested())
	{
		AddInfo(LinearModel::Tests::PerfSkippedMessage);
		return true;
	}
	const TSharedPtr<const IResourceSource> Source = Tests::GetDefaultModelSourceOrSkip(*this);
	if (!Source.IsValid())
	{
		return true;
	}
	const FString Exported = Tests::ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	const FString ExportedFolder = FPaths::Combine(Exported, Tests::BundledLinearModelFolder);

	FString OutputDir = FPaths::ProjectSavedDir() / TEXT("TextureSynthesisBaseline");
	FParse::Value(FCommandLine::Get(), TEXT("TSBaselineDir="), OutputDir);
	IFileManager::Get().MakeDirectory(*OutputDir, true);
	int32 NumReps = 20;
	FParse::Value(FCommandLine::Get(), TEXT("TSPerfReps="), NumReps);
	NumReps = FMath::Clamp(NumReps, 1, 1000);
	int32 PoolThreads = 8;
	FParse::Value(FCommandLine::Get(), TEXT("TSPerfThreads="), PoolThreads);
	PoolThreads = FMath::Clamp(PoolThreads, 1, 64);
	double SynthesisBudgetMs = DefaultSynthesisBudgetMs;
	FParse::Value(FCommandLine::Get(), TEXT("TSPerfBudgetMs="), SynthesisBudgetMs);

	FPerfLog Log(*this);
	Log.Add(FString::Printf(TEXT("TSPERF_ENV,cpu=%s,cores=%d,logical_cores=%d,reps=%d,pool_threads=%d"),
		*FPlatformMisc::GetCPUBrand().TrimStartAndEnd(), FPlatformMisc::NumberOfCores(), FPlatformMisc::NumberOfCoresIncludingHyperthreads(),
		NumReps, PoolThreads));

	// Init: the first in the process reads the files and parses ts_params.json for the first time; the memory delta is
	// of this call. The models stay alive so that the second Init does not reuse the freed allocations.
	FString Error;
	FLinearModel ColdModel;
	const FPlatformMemoryStats MemoryBefore = FPlatformMemory::GetStats();
	double Start = FPlatformTime::Seconds();
	const bool bColdInit = ColdModel.Init(*Source, Tests::BundledLinearModelFolder, Error);
	const double ColdInitSeconds = FPlatformTime::Seconds() - Start;
	const FPlatformMemoryStats MemoryAfter = FPlatformMemory::GetStats();
	if (!TestTrue(FString::Printf(TEXT("The first Init loads %s: %s"), *Source->GetDescription(), *Error), bColdInit))
	{
		return false;
	}
	Log.AddValue(TEXT("init_cold"), TEXT("all"), 0, ToMilliseconds(ColdInitSeconds), TEXT("ms"));
	const int64 UsedDelta = static_cast<int64>(MemoryAfter.UsedPhysical) - static_cast<int64>(MemoryBefore.UsedPhysical);
	const int64 PeakDelta = static_cast<int64>(MemoryAfter.PeakUsedPhysical) - static_cast<int64>(MemoryBefore.UsedPhysical);
	Log.AddValue(TEXT("init_used_physical_delta"), TEXT("all"), 0, static_cast<double>(UsedDelta) / (1024.0 * 1024.0), TEXT("MiB"));
	Log.AddValue(TEXT("init_peak_minus_used_before"), TEXT("all"), 0, static_cast<double>(PeakDelta) / (1024.0 * 1024.0), TEXT("MiB"));
	Log.AddValue(TEXT("init_peak_used_physical_increase"), TEXT("all"), 0,
		ToMegabytes(MemoryAfter.PeakUsedPhysical > MemoryBefore.PeakUsedPhysical ? MemoryAfter.PeakUsedPhysical - MemoryBefore.PeakUsedPhysical : 0), TEXT("MiB"));
	Log.AddValue(TEXT("model_allocated_size"), TEXT("all"), 0, ToMegabytes(static_cast<uint64>(ColdModel.GetAllocatedSize())), TEXT("MiB"));

	TArray<double> WarmInitMs;
	for (int32 Rep = 0; Rep < 3; ++Rep)
	{
		FLinearModel WarmModel;
		Start = FPlatformTime::Seconds();
		const bool bWarmInit = WarmModel.Init(*Source, Tests::BundledLinearModelFolder, Error);
		WarmInitMs.Add(ToMilliseconds(FPlatformTime::Seconds() - Start));
		if (!TestTrue(FString::Printf(TEXT("A later Init loads: %s"), *Error), bWarmInit))
		{
			return false;
		}
	}
	Log.AddValue(TEXT("init_warm_second"), TEXT("all"), 0, WarmInitMs[0], TEXT("ms"));
	Log.AddTimes(TEXT("init_warm"), TEXT("all"), 0, WarmInitMs, TEXT("ms"));

	// The same files from the exported folder on disk, for the cost of the asset's decompression.
	TArray<double> FolderInitMs;
	for (int32 Rep = 0; Rep < 3; ++Rep)
	{
		FLinearModel FolderModel;
		Start = FPlatformTime::Seconds();
		const bool bFolderInit = FolderModel.Init(ExportedFolder, Error);
		FolderInitMs.Add(ToMilliseconds(FPlatformTime::Seconds() - Start));
		if (!TestTrue(FString::Printf(TEXT("Init of the exported folder %s loads: %s"), *ExportedFolder, *Error), bFolderInit))
		{
			return false;
		}
	}
	Log.AddTimes(TEXT("init_warm_exported_folder"), TEXT("all"), 0, FolderInitMs, TEXT("ms"));

	FLinearModel PoolModel;
	Start = FPlatformTime::Seconds();
	const bool bPoolInit = PoolModel.Init(*Source, Tests::BundledLinearModelFolder, Error, PoolThreads);
	Log.AddValue(TEXT("init_warm_pool"), TEXT("all"), PoolThreads, ToMilliseconds(FPlatformTime::Seconds() - Start), TEXT("ms"));
	if (!TestTrue(FString::Printf(TEXT("Init with a thread pool loads: %s"), *Error), bPoolInit))
	{
		return false;
	}

	const int32 Last = ColdModel.GetNumCharacters() - 1;
	const FPerfCase Cases[] = {
		{0, FVector2f(0.5f, 0.5f)},
		{FMath::Min(76, Last), FVector2f(0.1f, 0.9f)},
		{Last, FVector2f(0.9f, 0.2f)},
	};
	const int32 Size = ColdModel.GetTextureSize();
	TArray<FColor> Pixels;
	Pixels.SetNumZeroed(Size * Size);
	TArray<double> SerialSamples;
	for (const FPerfCase& Case : Cases)
	{
		FString SerialDigest;
		for (const FLinearModel* Model : {&ColdModel, &PoolModel})
		{
			const int32 NumThreads = Model == &ColdModel ? 0 : PoolThreads;
			Start = FPlatformTime::Seconds();
			const bool bFirst = Model->SynthesizeAlbedo(Case.HFIndex, Case.VUi, Pixels, Error);
			Log.AddValue(TEXT("synthesize_first"), CaseName(Case), NumThreads, ToMilliseconds(FPlatformTime::Seconds() - Start), TEXT("ms"));
			if (!TestTrue(FString::Printf(TEXT("SynthesizeAlbedo %s: %s"), *CaseName(Case), *Error), bFirst))
			{
				return false;
			}
			const FString Digest = Sha256Hex(reinterpret_cast<const uint8*>(Pixels.GetData()), Pixels.Num() * sizeof(FColor));
			if (Model == &ColdModel)
			{
				SerialDigest = Digest;
			}
			else
			{
				TestEqual(FString::Printf(TEXT("%s: the thread pool gives the bytes of the calling thread"), *CaseName(Case)), Digest, SerialDigest);
			}

			TArray<double> Samples;
			for (int32 Rep = 0; Rep < NumReps; ++Rep)
			{
				Start = FPlatformTime::Seconds();
				Model->SynthesizeAlbedo(Case.HFIndex, Case.VUi, Pixels, Error);
				Samples.Add(ToMilliseconds(FPlatformTime::Seconds() - Start));
			}
			Log.AddTimes(TEXT("synthesize"), CaseName(Case), NumThreads, Samples, TEXT("ms"));
			if (NumThreads == 0)
			{
				SerialSamples.Append(Samples);
			}
		}
	}
	const double SerialMedianMs = ComputeStats(SerialSamples).Median;
	TestTrue(FString::Printf(TEXT("The median SynthesizeAlbedo time on the calling thread, %.3f ms, is within the budget of %.1f ms"), SerialMedianMs, SynthesisBudgetMs),
		SerialMedianMs <= SynthesisBudgetMs);

	// The cheap calls are timed in batches; each sample is the time of one call in a batch, in nanoseconds.
	constexpr int32 CallsPerBatch = 100000;
	double Sink = 0.0;
	for (const FPerfCase& Case : Cases)
	{
		TArray<double> Samples;
		for (int32 Rep = 0; Rep < NumReps; ++Rep)
		{
			FLinearColor SkinTone;
			Start = FPlatformTime::Seconds();
			for (int32 Call = 0; Call < CallsPerBatch; ++Call)
			{
				ColdModel.GetSkinTone(Case.VUi, SkinTone);
				Sink += SkinTone.R;
			}
			Samples.Add((FPlatformTime::Seconds() - Start) * 1.0e9 / CallsPerBatch);
		}
		Log.AddTimes(TEXT("get_skin_tone"), CaseName(Case), 0, Samples, TEXT("ns"));

		Samples.Reset();
		const double PickerY = 1.0 - static_cast<double>(Case.VUi.Y);
		for (int32 Rep = 0; Rep < NumReps; ++Rep)
		{
			FVector2f VUi;
			Start = FPlatformTime::Seconds();
			for (int32 Call = 0; Call < CallsPerBatch; ++Call)
			{
				// The input varies per call so that the compiler cannot hoist the call out of the loop.
				FLinearModel::PickerToVUi(static_cast<double>(Case.VUi.X), PickerY * (1.0 - Call * 1.0e-12), VUi);
				Sink += VUi.Y;
			}
			Samples.Add((FPlatformTime::Seconds() - Start) * 1.0e9 / CallsPerBatch);
		}
		Log.AddTimes(TEXT("picker_to_vui"), CaseName(Case), 0, Samples, TEXT("ns"));
	}
	TestTrue(TEXT("The timed calls returned finite values"), FMath::IsFinite(Sink));

	const FString CsvPath = OutputDir / TEXT("linear_model_perf.csv");
	TestTrue(FString::Printf(TEXT("The CSV is written to %s"), *CsvPath), Log.Save(CsvPath));
	return true;
}

#endif
