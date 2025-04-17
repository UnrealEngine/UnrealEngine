// Copyright Epic Games, Inc. All Rights Reserved.

#include "Android/AndroidStats.h"
#include "Async/TaskGraphInterfaces.h"
#include "CoreMinimal.h"
#include "Android/AndroidPlatformMisc.h"
#include "Stats/Stats.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CsvProfiler.h"

DEFINE_LOG_CATEGORY_STATIC(LogAndroidStats, Log, Log);

#if !UE_BUILD_SHIPPING && PLATFORM_ANDROID_ARM64
#	define HWCPIPE_SUPPORTED 1
#else
#	define HWCPIPE_SUPPORTED 0
#endif

#if HWCPIPE_SUPPORTED
#	include "hwcpipe/counter_database.hpp"
#	include "hwcpipe/gpu.hpp"
#	include "hwcpipe/sampler.hpp"
#endif
#include "Android/AndroidPlatformThermal.h"
#include "Tasks/Task.h"

DECLARE_STATS_GROUP(TEXT("Android CPU stats"), STATGROUP_AndroidCPU, STATCAT_Advanced);
CSV_DEFINE_CATEGORY(AndroidCPU, true);
CSV_DEFINE_CATEGORY(AndroidMemory, true);

DECLARE_DWORD_COUNTER_STAT(TEXT("Num Frequency Groups"), STAT_NumFreqGroups, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 0 : Max frequency (MHz)"), STAT_FreqGroup0MaxFrequency, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 0 : Min frequency (MHz)"), STAT_FreqGroup0MinFrequency, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 0 : Current frequency (MHz)"), STAT_FreqGroup0CurrentFrequency, STATGROUP_AndroidCPU);
DECLARE_FLOAT_COUNTER_STAT(TEXT("Freq Group 0 : Current frequency (% from Max)"), STAT_FreqGroup0CurrentFrequencyPercentage, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 0 : Num Cores"), STAT_FreqGroup0NumCores, STATGROUP_AndroidCPU);
CSV_DEFINE_STAT(AndroidCPU, CPUFreqMHzGroup0);
CSV_DEFINE_STAT(AndroidCPU, CPUFreqPercentageGroup0);

DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 1 : Max frequency (MHz)"), STAT_FreqGroup1MaxFrequency, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 1 : Min frequency (MHz)"), STAT_FreqGroup1MinFrequency, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 1 : Current frequency (MHz)"), STAT_FreqGroup1CurrentFrequency, STATGROUP_AndroidCPU);
DECLARE_FLOAT_COUNTER_STAT(TEXT("Freq Group 1 : Current frequency (% from Max)"), STAT_FreqGroup1CurrentFrequencyPercentage, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 1 : Num Cores"), STAT_FreqGroup1NumCores, STATGROUP_AndroidCPU);
CSV_DEFINE_STAT(AndroidCPU, CPUFreqMHzGroup1);
CSV_DEFINE_STAT(AndroidCPU, CPUFreqPercentageGroup1);

DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 2 : Max frequency (MHz)"), STAT_FreqGroup2MaxFrequency, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 2 : Min frequency (MHz)"), STAT_FreqGroup2MinFrequency, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 2 : Current frequency (MHz)"), STAT_FreqGroup2CurrentFrequency, STATGROUP_AndroidCPU);
DECLARE_FLOAT_COUNTER_STAT(TEXT("Freq Group 2 : Current frequency (% from Max)"), STAT_FreqGroup2CurrentFrequencyPercentage, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 2 : Num Cores"), STAT_FreqGroup2NumCores, STATGROUP_AndroidCPU);
CSV_DEFINE_STAT(AndroidCPU, CPUFreqMHzGroup2);
CSV_DEFINE_STAT(AndroidCPU, CPUFreqPercentageGroup2);

DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 3 : Max frequency (MHz)"), STAT_FreqGroup3MaxFrequency, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 3 : Min frequency (MHz)"), STAT_FreqGroup3MinFrequency, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 3 : Current frequency (MHz)"), STAT_FreqGroup3CurrentFrequency, STATGROUP_AndroidCPU);
DECLARE_FLOAT_COUNTER_STAT(TEXT("Freq Group 3 : Current frequency (% from Max)"), STAT_FreqGroup3CurrentFrequencyPercentage, STATGROUP_AndroidCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Freq Group 3 : Num Cores"), STAT_FreqGroup3NumCores, STATGROUP_AndroidCPU);
CSV_DEFINE_STAT(AndroidCPU, CPUFreqMHzGroup3);
CSV_DEFINE_STAT(AndroidCPU, CPUFreqPercentageGroup3);

DECLARE_DWORD_COUNTER_STAT(TEXT("Num CPU Cores"), STAT_NumCPUCores, STATGROUP_AndroidCPU);

DECLARE_FLOAT_COUNTER_STAT(TEXT("Freq Group 0 : highest core utilization %"), STAT_FreqGroup0MaxUtilization, STATGROUP_AndroidCPU);
DECLARE_FLOAT_COUNTER_STAT(TEXT("Freq Group 1 : highest core utilization %"), STAT_FreqGroup1MaxUtilization, STATGROUP_AndroidCPU);
DECLARE_FLOAT_COUNTER_STAT(TEXT("Freq Group 2 : highest core utilization %"), STAT_FreqGroup2MaxUtilization, STATGROUP_AndroidCPU);
DECLARE_FLOAT_COUNTER_STAT(TEXT("Freq Group 3 : highest core utilization %"), STAT_FreqGroup3MaxUtilization, STATGROUP_AndroidCPU);

CSV_DEFINE_STAT(AndroidCPU, CPUTemp);
DECLARE_FLOAT_COUNTER_STAT(TEXT("CPU Temperature"), STAT_CPUTemp, STATGROUP_AndroidCPU);

CSV_DEFINE_STAT(AndroidCPU, ThermalStatus);
DECLARE_DWORD_COUNTER_STAT(TEXT("Thermal Status"), STAT_ThermalStatus, STATGROUP_AndroidCPU);

CSV_DEFINE_STAT(AndroidCPU, ThermalStress);
DECLARE_FLOAT_COUNTER_STAT(TEXT("Thermal Stress"), STAT_ThermalStress, STATGROUP_AndroidCPU);

#if CSV_PROFILER_STATS

#define CSV_STAT_PTR(StatName)									&_GCsvStat_##StatName
#define CSV_CUSTOM_STAT_DEFINED_BY_PTR(StatPtr,Value,Op)		FCsvProfiler::RecordCustomStat(StatPtr->Name, StatPtr->CategoryIndex, Value, Op);
FCsvDeclaredStat* GCPUFreqStats[] = {
	CSV_STAT_PTR(CPUFreqMHzGroup0),
	CSV_STAT_PTR(CPUFreqMHzGroup1),
	CSV_STAT_PTR(CPUFreqMHzGroup2),
	CSV_STAT_PTR(CPUFreqMHzGroup3)
};

FCsvDeclaredStat* GCPUFreqPercentageStats[] = {
	CSV_STAT_PTR(CPUFreqPercentageGroup0),
	CSV_STAT_PTR(CPUFreqPercentageGroup1),
	CSV_STAT_PTR(CPUFreqPercentageGroup2),
	CSV_STAT_PTR(CPUFreqPercentageGroup3)
};
#undef CSV_STAT_PTR

#else
#define CSV_CUSTOM_STAT_DEFINED_BY_PTR(StatPtr,Value,Op)
#endif

static void InitGPUStats();
static void UpdateGPUStats();
static void LogGPUStats();

static float GAndroidCPUStatsUpdateRate = 0.100f;
static FAutoConsoleVariableRef CVarAndroidCollectCPUStatsRate(
	TEXT("Android.CPUStatsUpdateRate"),
	GAndroidCPUStatsUpdateRate,
	TEXT("Update rate in seconds for collecting CPU Stats (Default: 0.1)\n")
	TEXT("0 to disable."),
	ECVF_Default);

static int GAndroidHWCPipeStatsEnabled = 1;
static FAutoConsoleVariableRef CVarAndroidHWCPipeStatsEnabled(
	TEXT("Android.HWCPipeStatsEnabled"),
	GAndroidHWCPipeStatsEnabled,
	TEXT("Log GPU statistics using HWCPipe/libGPUCounters (Default: 1)"),
	ECVF_Default);


static int GThermalStatus = 0;
static int GTrimMemoryBackgroundLevel = 0;
CSV_DEFINE_STAT(AndroidMemory, TrimMemoryBackgroundLevel);

CSV_DEFINE_STAT(AndroidMemory, Mem_RSS);
CSV_DEFINE_STAT(AndroidMemory, Mem_Swap);
CSV_DEFINE_STAT(AndroidMemory, Mem_TotalUsed);

static int GTrimMemoryForegroundLevel = 0;
CSV_DEFINE_STAT(AndroidMemory, TrimMemoryForegroundLevel);

void FAndroidStats::OnThermalStatusChanged(int Status)
{
	GThermalStatus = Status;
}

void FAndroidStats::OnTrimMemory(int TrimLevel)
{
	// https://developer.android.com/reference/android/content/ComponentCallbacks2#constants_1
	enum ETrimLevel
	{
		TRIM_MEMORY_BACKGROUND = 40,
		TRIM_MEMORY_COMPLETE = 80,
		TRIM_MEMORY_MODERATE = 60,
		TRIM_MEMORY_RUNNING_CRITICAL = 15,
		TRIM_MEMORY_RUNNING_LOW = 10,
		TRIM_MEMORY_RUNNING_MODERATE = 5,
		TRIM_MEMORY_UI_HIDDEN = 20,
	};

	GTrimMemoryBackgroundLevel = 0;
	GTrimMemoryForegroundLevel = 0;

	switch (TrimLevel)
	{
	case TRIM_MEMORY_UI_HIDDEN:
		GTrimMemoryBackgroundLevel = 1;
		break;
	case TRIM_MEMORY_BACKGROUND:
		GTrimMemoryBackgroundLevel = 2;
		break;
	case TRIM_MEMORY_MODERATE:
		GTrimMemoryBackgroundLevel = 3;
		break;
	case TRIM_MEMORY_COMPLETE:
		GTrimMemoryBackgroundLevel = 4;
		break;

	case TRIM_MEMORY_RUNNING_LOW:
		GTrimMemoryForegroundLevel = 1;
		break;
	case TRIM_MEMORY_RUNNING_MODERATE:
		GTrimMemoryForegroundLevel = 2;
		break;
	case TRIM_MEMORY_RUNNING_CRITICAL:
		GTrimMemoryForegroundLevel = 3;
		break;
	default:
		GTrimMemoryForegroundLevel = -1;
		GTrimMemoryBackgroundLevel = -1;
		break;
}
}

static std::atomic<bool> GIsStatTaskActive = false;

void FAndroidStats::Init()
{
	InitGPUStats();
}

void FAndroidStats::LogGPUStats()
{
	::LogGPUStats();
}

void FAndroidStats::UpdateAndroidStats()
{
#if CSV_PROFILER || STATS
	UpdateGPUStats();
	SCOPED_NAMED_EVENT(UpdateAndroidStats, FColor::Green);
	
	if (GAndroidCPUStatsUpdateRate <= 0.0f || GIsStatTaskActive.load())
	{
		return;
	}

	GIsStatTaskActive = true;
	// Run everything in a background task thread so that long system calls won't lock up game thread
	UE::Tasks::Launch(UE_SOURCE_LOCATION, []()
	{
#if CSV_PROFILER
		SCOPED_NAMED_EVENT(UpdateAndroidStats_CSV, FColor::Green);

		static float CPUTemp = 0.0f;
		static uint64 LastCollectionTime = FPlatformTime::Cycles64();
		const uint64 CurrentTime = FPlatformTime::Cycles64();
		const bool bUpdateStats = ((FPlatformTime::ToSeconds64(CurrentTime - LastCollectionTime) >= GAndroidCPUStatsUpdateRate));
		static FPlatformMemoryStats MemStats = FAndroidPlatformMemory::GetStats();
		if (bUpdateStats)
		{
			LastCollectionTime = CurrentTime;
			CPUTemp = FAndroidMisc::GetCPUTemperature();

			MemStats = FAndroidPlatformMemory::GetStats();
		}

		CSV_CUSTOM_STAT_DEFINED(CPUTemp, CPUTemp, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(ThermalStatus, GThermalStatus, ECsvCustomStatOp::Set);

		float Thermals5S = FAndroidPlatformThermal::GetThermalStress(FAndroidPlatformThermal::EForecastPeriod::FIVE_SEC);
		CSV_CUSTOM_STAT_DEFINED(ThermalStress, Thermals5S, ECsvCustomStatOp::Set);

		CSV_CUSTOM_STAT_DEFINED(TrimMemoryBackgroundLevel, GTrimMemoryBackgroundLevel, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(Mem_Swap, (int)(MemStats.VMSwap / (1024 * 1024)), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(Mem_RSS, (int)(MemStats.VMRss / (1024 * 1024)), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(Mem_TotalUsed, (int)(MemStats.UsedPhysical / (1024 * 1024)), ECsvCustomStatOp::Set);

		static const uint32 MaxFrequencyGroupStats = 4;
		const int32 MaxCoresStatsSupport = 16;
		int32 NumCores = FMath::Min(FAndroidMisc::NumberOfCores(), MaxCoresStatsSupport);

		struct FFrequencyGroup
		{
			uint32 MinFrequency;
			uint32 MaxFrequency;
			uint32 CoreCount;
		};

		static uint32 UnInitializedCores = NumCores;
		static TArray<FFrequencyGroup> FrequencyGroups;
		static uint32 CoreFrequencyGroupIndex[MaxCoresStatsSupport] = {
			0xFFFFFFFF, 0xFFFFFFFF,0xFFFFFFFF,0xFFFFFFFF,
			0xFFFFFFFF, 0xFFFFFFFF,0xFFFFFFFF,0xFFFFFFFF,
			0xFFFFFFFF, 0xFFFFFFFF,0xFFFFFFFF,0xFFFFFFFF,
			0xFFFFFFFF, 0xFFFFFFFF,0xFFFFFFFF,0xFFFFFFFF,
		};

		if (UnInitializedCores != 0)
		{
			for (int32 CoreIndex = 0; CoreIndex < NumCores; CoreIndex++)
			{
				if (CoreFrequencyGroupIndex[CoreIndex] == 0xFFFFFFFF)
				{
					uint32 MinFreq = FAndroidMisc::GetCoreFrequency(CoreIndex, FAndroidMisc::ECoreFrequencyProperty::MinFrequency) / 1000;
					uint32 MaxFreq = FAndroidMisc::GetCoreFrequency(CoreIndex, FAndroidMisc::ECoreFrequencyProperty::MaxFrequency) / 1000;
					if (MaxFreq > 0)
					{
						UnInitializedCores--;
						int32 FoundIndex = FrequencyGroups.IndexOfByPredicate([&MinFreq, &MaxFreq](const FFrequencyGroup& s) { return s.MinFrequency == MinFreq && s.MaxFrequency == MaxFreq; });
						if (FoundIndex == INDEX_NONE)
						{
							FFrequencyGroup NewGroup = { MinFreq,MaxFreq, 1 };
							CoreFrequencyGroupIndex[CoreIndex] = FrequencyGroups.Add(NewGroup);
						}
						else
						{
							CoreFrequencyGroupIndex[CoreIndex] = FoundIndex;
							FrequencyGroups[FoundIndex].CoreCount++;
						}
					}
				}
			}
		}

		auto GetFrequencyGroupCurrentFrequency = [&](int32 FrequencyGroupIdx)
		{
			for (int32 CoreIdx = 0; CoreIdx < NumCores; CoreIdx++)
			{
				if (CoreFrequencyGroupIndex[CoreIdx] == FrequencyGroupIdx)
				{
					return FAndroidMisc::GetCoreFrequency(CoreIdx, FAndroidMisc::ECoreFrequencyProperty::CurrentFrequency) / 1000;
				}
			}
			return 0u;
		};

		static int32 CurrentFrequencies[MaxFrequencyGroupStats] = { 0,0,0,0 };
		static float CurrentFrequenciesPercentage[MaxFrequencyGroupStats] = { 0,0,0,0 };
		for (int32 FrequencyGroupIndex = 0; FrequencyGroupIndex < FrequencyGroups.Num(); FrequencyGroupIndex++)
		{
			if (bUpdateStats)
			{
				CurrentFrequencies[FrequencyGroupIndex] = GetFrequencyGroupCurrentFrequency(FrequencyGroupIndex);
				CurrentFrequenciesPercentage[FrequencyGroupIndex] = ((float)CurrentFrequencies[FrequencyGroupIndex] / (float)FrequencyGroups[FrequencyGroupIndex].MaxFrequency) * 100.0f;
			}
			CSV_CUSTOM_STAT_DEFINED_BY_PTR(GCPUFreqStats[FrequencyGroupIndex], CurrentFrequencies[FrequencyGroupIndex], ECsvCustomStatOp::Set);
			CSV_CUSTOM_STAT_DEFINED_BY_PTR(GCPUFreqPercentageStats[FrequencyGroupIndex], CurrentFrequenciesPercentage[FrequencyGroupIndex], ECsvCustomStatOp::Set);
		}
#endif

#if STATS
		static const FName AndroidFrequencyGroupMaxFreqStats[] = {
			GET_STATFNAME(STAT_FreqGroup0MaxFrequency),
			GET_STATFNAME(STAT_FreqGroup1MaxFrequency),
			GET_STATFNAME(STAT_FreqGroup2MaxFrequency),
			GET_STATFNAME(STAT_FreqGroup3MaxFrequency),
		};

		static const FName AndroidFrequencyGroupMinFreqStats[] = {
			GET_STATFNAME(STAT_FreqGroup0MinFrequency),
			GET_STATFNAME(STAT_FreqGroup1MinFrequency),
			GET_STATFNAME(STAT_FreqGroup2MinFrequency),
			GET_STATFNAME(STAT_FreqGroup3MinFrequency),
		};

		static const FName AndroidFrequencyGroupCurrentFreqStats[] = {
			GET_STATFNAME(STAT_FreqGroup0CurrentFrequency),
			GET_STATFNAME(STAT_FreqGroup1CurrentFrequency),
			GET_STATFNAME(STAT_FreqGroup2CurrentFrequency),
			GET_STATFNAME(STAT_FreqGroup3CurrentFrequency),
		};

		
		static const FName AndroidFrequencyGroupCurrentFreqPercentageStats[] = {
			GET_STATFNAME(STAT_FreqGroup0CurrentFrequencyPercentage),
			GET_STATFNAME(STAT_FreqGroup1CurrentFrequencyPercentage),
			GET_STATFNAME(STAT_FreqGroup2CurrentFrequencyPercentage),
			GET_STATFNAME(STAT_FreqGroup3CurrentFrequencyPercentage),
		};

		static const FName AndroidFrequencyGroupNumCoresStats[] = {
			GET_STATFNAME(STAT_FreqGroup0NumCores),
			GET_STATFNAME(STAT_FreqGroup1NumCores),
			GET_STATFNAME(STAT_FreqGroup2NumCores),
			GET_STATFNAME(STAT_FreqGroup3NumCores),
		};

		static const FName AndroidFrequencyGroupMaxCoresUtilizationStats[] = {
			GET_STATFNAME(STAT_FreqGroup0MaxUtilization),
			GET_STATFNAME(STAT_FreqGroup1MaxUtilization),
			GET_STATFNAME(STAT_FreqGroup2MaxUtilization),
			GET_STATFNAME(STAT_FreqGroup3MaxUtilization),
		};

		static float MaxSingleCoreUtilization[MaxFrequencyGroupStats] = { 0.0f };
		if (bUpdateStats)
		{
			FAndroidMisc::FCPUState& AndroidCPUState = FAndroidMisc::GetCPUState();
			for (int32 CoreIndex = 0; CoreIndex < NumCores; CoreIndex++)
			{
				uint32 FrequencyGroupIndex = CoreFrequencyGroupIndex[CoreIndex];
				if (FrequencyGroupIndex != 0xFFFFFFFF)
				{
					float& MaxCoreUtilization = MaxSingleCoreUtilization[FrequencyGroupIndex];
					MaxCoreUtilization = FMath::Max((float)AndroidCPUState.Utilization[CoreIndex], MaxCoreUtilization);
				}
			}
		}

		for (int32 FrequencyGroupIndex = 0; FrequencyGroupIndex < FrequencyGroups.Num(); FrequencyGroupIndex++)
		{
			const FFrequencyGroup& FrequencyGroup = FrequencyGroups[FrequencyGroupIndex];
			SET_DWORD_STAT_FName(AndroidFrequencyGroupMaxFreqStats[FrequencyGroupIndex], FrequencyGroup.MaxFrequency);
			SET_DWORD_STAT_FName(AndroidFrequencyGroupNumCoresStats[FrequencyGroupIndex], FrequencyGroup.CoreCount);
			//SET_DWORD_STAT_FName(AndroidFrequencyGroupMinFreqStats[FrequencyGroupIndex], FrequencyGroup.MinFrequency);
			SET_DWORD_STAT_FName(AndroidFrequencyGroupCurrentFreqStats[FrequencyGroupIndex], CurrentFrequencies[FrequencyGroupIndex]);
			SET_FLOAT_STAT_FName(AndroidFrequencyGroupCurrentFreqPercentageStats[FrequencyGroupIndex], CurrentFrequenciesPercentage[FrequencyGroupIndex]);
			SET_FLOAT_STAT_FName(AndroidFrequencyGroupMaxCoresUtilizationStats[FrequencyGroupIndex], MaxSingleCoreUtilization[FrequencyGroupIndex]);
		}

		static const FName CPUStatName = GET_STATFNAME(STAT_CPUTemp);
		static const FName ThermalStatus = GET_STATFNAME(STAT_ThermalStatus);
		SET_FLOAT_STAT_FName(CPUStatName, CPUTemp);
		SET_DWORD_STAT_FName(ThermalStatus, GThermalStatus);
#endif

		UpdateGPUStats();
		GIsStatTaskActive = false;
	}, UE::Tasks::ETaskPriority::BackgroundLow);
#endif
}


#if HWCPIPE_SUPPORTED

static hwcpipe::counter_database* GHWCPipe_CounterDatabase = nullptr;
static hwcpipe::gpu* GHWCPipe_Gpu = nullptr;
static hwcpipe::sampler<>* GHWCPipe_Sampler = nullptr;
static int64 GHWCPipe_LastFramePrimitiveCounts[3] = { -1, -1, -1 };	// size 3 assumed in code
static double GHWCPipe_LastSampleDurationMicroSeconds = 0.0;

template<typename T>
static T GetSampleValue(const hwcpipe::counter_sample& Sample)
{
	switch (Sample.type) {
	case hwcpipe::counter_sample::type::uint64:
		return static_cast<T>(Sample.value.uint64);
	case hwcpipe::counter_sample::type::float64:
		return static_cast<T>(Sample.value.float64);
	}
	return -1;
}

static FString FormatSampleValue(const hwcpipe::counter_sample& Sample, hwcpipe_counter Counter)
{
	if (!GHWCPipe_CounterDatabase)
	{
		return {};
	}

	hwcpipe::counter_metadata Meta;
	if (GHWCPipe_CounterDatabase->describe_counter(Counter, Meta))
	{
		return {};
	}

	// these are formatted in million
	if (!FPlatformString::Stricmp(Meta.units, "cycles") ||
		!FPlatformString::Stricmp(Meta.units, "pixels") ||
		!FPlatformString::Stricmp(Meta.units, "quads") ||
		!FPlatformString::Stricmp(Meta.units, "primitives"))
	{
		return FString::Printf(TEXT("%hs: %.2fMln"), Meta.name, static_cast<float>(GetSampleValue<uint64>(Sample)) / (1000.f * 1000.f));
	}

	// these are formatted in megabytes
	if (!FPlatformString::Stricmp(Meta.units, "bytes"))
	{
		return FString::Printf(TEXT("%hs: %.1fMB"), Meta.name, static_cast<float>(GetSampleValue<uint64>(Sample)) / (1024.f * 1024.f));
	}

	// these are formatted in percentage
	if (!FPlatformString::Stricmp(Meta.units, "percent"))
	{
		return FString::Printf(TEXT("%hs: %.1f%%"), Meta.name, static_cast<float>(GetSampleValue<double>(Sample) * 100.0));
	}

	// format the rest based on the data type
	if (Sample.type == hwcpipe::counter_sample::type::uint64)
	{
		return FString::Printf(TEXT("%hs: %llu"), Meta.name, GetSampleValue<uint64>(Sample));
	}
	else
	{
		return FString::Printf(TEXT("%hs: %.3f"), Meta.name, static_cast<float>(GetSampleValue<double>(Sample)));
	}
}

static void InitGPUStats()
{
	UE_LOG(LogAndroidStats, Log, TEXT("HWCPipe: GAndroidHWCPipeStatsEnabled=%d (set on commandline)"), GAndroidHWCPipeStatsEnabled);
	if (!GAndroidHWCPipeStatsEnabled)
	{
		return;
	}

	static hwcpipe::gpu HWCPipe_Gpu(0);	// probe device 0
	if (HWCPipe_Gpu.valid())
	{
		static hwcpipe::counter_database CounterDatabase;

		// list all available counters
		hwcpipe::counter_metadata Meta;
		UE_LOG(LogAndroidStats, Log, TEXT("HWCPipe: ProfileGPU 0 Supported counters:"));
		for (hwcpipe_counter counter : CounterDatabase.counters_for_gpu(HWCPipe_Gpu)) {
			if (!CounterDatabase.describe_counter(counter, Meta))
			{
				UE_LOG(LogAndroidStats, Log, TEXT("   [%d] %hs (unit: '%hs')"), (int)counter, Meta.name, Meta.units);
			}
		}

		// setup a config to only add the counter we're interested in
		static hwcpipe::sampler_config SamplerConfig(HWCPipe_Gpu);
		if (SamplerConfig.add_counter(MaliGeomTotalPrim))
		{
			UE_LOG(LogAndroidStats, Error, TEXT("HWCPipe: Failed to add counter [%d] that supposedly supported"), (int)MaliGeomTotalPrim);
		}
		else
		{
			static hwcpipe::sampler<> Sampler(SamplerConfig);
			if (!Sampler.start_sampling())
			{
				// all set! enable the system by setting the global pointers pointing to the local statics
				GHWCPipe_Sampler = &Sampler;
				GHWCPipe_Gpu = &HWCPipe_Gpu;
				GHWCPipe_CounterDatabase = &CounterDatabase;
			}
			else
			{
				UE_LOG(LogAndroidStats, Error, TEXT("HWCPipe: Failed to start sampler"));
			}
		}
	}
	else
	{
		UE_LOG(LogAndroidStats, Log, TEXT("HWCPipe: GPU 0 not valid"));
	}
}

static void UpdateGPUStats()
{
	if (!GHWCPipe_Sampler)
	{
		return;
	}

	const double StartSampleTime = FPlatformTime::Seconds();
	int64 TotalPrimitives = -1;	// -1 means sampling failed
	if (!GHWCPipe_Sampler->sample_now())
	{
		hwcpipe::counter_sample Sample;
		if (!GHWCPipe_Sampler->get_counter_value(MaliGeomTotalPrim, Sample))
		{
			TotalPrimitives = GetSampleValue<int64>(Sample);
		}
	}

	GHWCPipe_LastFramePrimitiveCounts[2] = GHWCPipe_LastFramePrimitiveCounts[1];
	GHWCPipe_LastFramePrimitiveCounts[1] = GHWCPipe_LastFramePrimitiveCounts[0];
	GHWCPipe_LastFramePrimitiveCounts[0] = TotalPrimitives;

	const double FinishedSampleTime = FPlatformTime::Seconds();
	GHWCPipe_LastSampleDurationMicroSeconds = (FinishedSampleTime - StartSampleTime) * 1000000.0;
}

static void LogGPUStats()
{
	if (!GHWCPipe_Sampler)
	{
		UE_LOG(LogAndroidStats, Log, TEXT("HWCPipe: not enabled, returning"), GAndroidHWCPipeStatsEnabled);
		return;
	}

	if (GHWCPipe_Sampler->sample_now())
	{
		UE_LOG(LogAndroidStats, Log, TEXT("HWCPipe: sampling failed"));
		return;
	}

	UE_LOG(LogAndroidStats, Log, TEXT("HWCPipe: listing all supported counters"));
	hwcpipe::counter_sample Sample;
	for (hwcpipe_counter Counter : GHWCPipe_CounterDatabase->counters_for_gpu(*GHWCPipe_Gpu))
	{
		if (!GHWCPipe_Sampler->get_counter_value(Counter, Sample))
		{
			UE_LOG(LogAndroidStats, Log, TEXT("HWCPipe: [%d]: %s"), Counter, *FormatSampleValue(Sample, Counter));
		}
	}
	UE_LOG(LogAndroidStats, Log, TEXT("HWCPipe: list complete"));

	int64 TotalPrimitives = -1;
	if (!GHWCPipe_Sampler->get_counter_value(MaliGeomTotalPrim, Sample))
	{
		TotalPrimitives = GetSampleValue<int64>(Sample);
	}
	UE_LOG(LogAndroidStats, Log, TEXT("HWCPipe: primitive counts [%lld] %lld %lld %lld"),
		TotalPrimitives,
		(long long)GHWCPipe_LastFramePrimitiveCounts[0],
		(long long)GHWCPipe_LastFramePrimitiveCounts[1],
		(long long)GHWCPipe_LastFramePrimitiveCounts[2]);
	UE_LOG(LogAndroidStats, Log, TEXT("HWCPipe: primitive sample duration: %.1f micro seconds"), (float)GHWCPipe_LastSampleDurationMicroSeconds);
}

#else
static void InitGPUStats() {}
static void UpdateGPUStats() {}
static void LogGPUStats() {}
#endif
