// Copyright Epic Games, Inc. All Rights Reserved.

#include "libGPUCounters.h"
#include "hwcpipe/counter_database.hpp"
#include "hwcpipe/gpu.hpp"
#include "hwcpipe/sampler.hpp"

#include <algorithm>
#include <mutex>
#include <vector>

static libGPUCountersLogCallback GHWCPipe_LogCallback = nullptr;
static hwcpipe::counter_database* GHWCPipe_CounterDatabase = nullptr;
static hwcpipe::gpu* GHWCPipe_Gpu = nullptr;
static hwcpipe::sampler<>* GHWCPipe_Sampler = nullptr;
static int64_t GHWCPipe_LastFramePrimitiveCounts[3] = { -1, -1, -1 };	// size 3 assumed in code
static double GHWCPipe_LastSampleDurationMicroSeconds = 0.0;

// Raw counters only (cycles, counts, bytes): their per-sample deltas add up, unlike the derived rates and utilisations.
// (Derived counters in this list are sums or constant scales. MaliTexIssueCy is left out: on G620/G720/G625/G725 hwcpipe
// derives it as a utilisation percentage (MaliTexIssueCy_v1); elsewhere it equals MaliTexFiltIssueCy, which is listed.)
// Each entry keeps the enum name: hwcpipe's counter_metadata::name is a display string ("Fragment active cycles").
#define WANT(Counter) { Counter, #Counter }
static const struct FWantedCounter
{
	hwcpipe_counter Id;
	const char* Name;
} GHWCPipe_WantedCounters[] = {
	WANT(MaliGPUActiveCy), WANT(MaliFragQueueActiveCy), WANT(MaliNonFragQueueActiveCy), WANT(MaliTilerActiveCy),
	WANT(MaliFragQueueJob), WANT(MaliNonFragQueueJob), WANT(MaliCoreActiveCy), WANT(MaliFragActiveCy), WANT(MaliNonFragActiveCy),
	WANT(MaliGeomTotalPrim), WANT(MaliGeomVisiblePrim), WANT(MaliGeomTotalCullPrim), WANT(MaliGeomFaceXYPlaneCullPrim),
	WANT(MaliGeomZPlaneCullPrim), WANT(MaliGeomSampleCullPrim), WANT(MaliGeomFaceCullPrim),
	WANT(MaliFragRastPrim), WANT(MaliFragRastQd), WANT(MaliFragRastPartQd), WANT(MaliFragWarp), WANT(MaliFragThread),
	WANT(MaliFragEZSTestQd), WANT(MaliFragEZSKillQd), WANT(MaliFragLZSTestQd), WANT(MaliFragLZSKillQd), WANT(MaliFragFPKKillQd),
	WANT(MaliFragTileKill),
	WANT(MaliNonFragWarp), WANT(MaliNonFragThread), WANT(MaliEngInstr), WANT(MaliEngArithInstr), WANT(MaliEngFMAInstr),
	WANT(MaliLSIssueCy), WANT(MaliTexFiltIssueCy), WANT(MaliTexSample), WANT(MaliVarInstr), WANT(MaliVarIssueCy),
	WANT(MaliExtBusRdBy), WANT(MaliExtBusWrBy), WANT(MaliSCBusTileWrBy), WANT(MaliSCBusLSL2RdBy), WANT(MaliSCBusTexL2RdBy),
	WANT(MaliSCBusLSExtRdBy), WANT(MaliSCBusTexExtRdBy), WANT(MaliL2CacheRd), WANT(MaliL2CacheWr),
};
#undef WANT
static std::vector<hwcpipe_counter> GHWCPipe_Counters;	// the wanted counters this GPU supports, in order
static std::vector<const char*> GHWCPipe_CounterNames;	// their enum names, same order
static std::vector<double> GHWCPipe_Totals;
// Every sample_now() caller adds its deltas to the totals, so per-frame primitives are the total's change since the
// previous libGPUCountersUpdate, however many samples were taken in between
static int32_t GHWCPipe_TotalPrimIndex = -1;			// MaliGeomTotalPrim in GHWCPipe_Counters
static double GHWCPipe_TotalPrimAtLastUpdate = 0.0;
static bool GHWCPipe_LastUpdateOk = false;				// the last libGPUCountersUpdate sampled successfully
static std::mutex GHWCPipe_Mutex;					// sample_now() and the totals are shared by every caller

static void __attribute__((format(printf, 2, 3))) LogMessage(libGPUCountersLogLevel Level, const char* Format, ...)
{
	if (!GHWCPipe_LogCallback)
	{
		return;
	}

	char Buffer[1024];

	va_list Args;
	va_start(Args, Format);
	const int RequiredSize = vsnprintf(Buffer, sizeof(Buffer), Format, Args);
	if (RequiredSize < sizeof(Buffer))
	{
		GHWCPipe_LogCallback(static_cast<uint8_t>(Level), Buffer);
	}
	else
	{
		char* AllocBuffer = (char*)malloc(RequiredSize + 1);
		vsnprintf(AllocBuffer, RequiredSize + 1, Format, Args);
		GHWCPipe_LogCallback(static_cast<uint8_t>(Level), AllocBuffer);
		free(AllocBuffer);
	}
	va_end(Args);
}

#define UE_LOG(...) LogMessage(libGPUCountersLogLevel::Log, __VA_ARGS__)
#define UE_ERROR(...) LogMessage(libGPUCountersLogLevel::Error, __VA_ARGS__)

template<typename T>
static T GetSampleValue(const hwcpipe::counter_sample& Sample)
{
	switch (Sample.type) {
	case hwcpipe::counter_sample::type::uint64:
		return static_cast<T>(Sample.value.uint64);
	case hwcpipe::counter_sample::type::float64:
		return static_cast<T>(Sample.value.float64);
	}
	return static_cast<T>(-1);
}

static int32_t FormatSampleValue(char* Buffer, size_t BufferLen, const hwcpipe::counter_sample& Sample, hwcpipe_counter Counter)
{
	if (!GHWCPipe_CounterDatabase)
	{
		return snprintf(Buffer, BufferLen, "");
	}

	hwcpipe::counter_metadata Meta = {};
	if (GHWCPipe_CounterDatabase->describe_counter(Counter, Meta))
	{
		return snprintf(Buffer, BufferLen, "");
	}

	// these are formatted in million
	if (!strcasecmp(Meta.units, "cycles") ||
		!strcasecmp(Meta.units, "pixels") ||
		!strcasecmp(Meta.units, "quads") ||
		!strcasecmp(Meta.units, "primitives"))
	{
		return snprintf(Buffer, BufferLen, "%s: %.2fMln", Meta.name, static_cast<float>(GetSampleValue<uint64_t>(Sample)) / (1000.f * 1000.f));
	}

	// these are formatted in megabytes
	if (!strcasecmp(Meta.units, "bytes"))
	{
		return snprintf(Buffer, BufferLen, "%s: %.1fMB", Meta.name, static_cast<float>(GetSampleValue<uint64_t>(Sample)) / (1024.f * 1024.f));
	}

	// these are formatted in percentage
	if (!strcasecmp(Meta.units, "percent"))
	{
		return snprintf(Buffer, BufferLen, "%s: %.1f%%", Meta.name, static_cast<float>(GetSampleValue<double>(Sample) * 100.0));
	}

	// format the rest based on the data type
	if (Sample.type == hwcpipe::counter_sample::type::uint64)
	{
		return snprintf(Buffer, BufferLen, "%s: %lu", Meta.name, GetSampleValue<uint64_t>(Sample));
	}
	else
	{
		return snprintf(Buffer, BufferLen, "%s: %.3f", Meta.name, static_cast<float>(GetSampleValue<double>(Sample)));
	}
}

extern "C" void LIBGPUCOUNTERS_API libGPUCountersInit(libGPUCountersLogCallback Callback)
{
	GHWCPipe_LogCallback = Callback;

	static hwcpipe::gpu HWCPipe_Gpu(0);	// probe device 0
	if (HWCPipe_Gpu.valid())
	{
		static hwcpipe::counter_database CounterDatabase;

		// list all available counters
		hwcpipe::counter_metadata Meta = {};
		UE_LOG("HWCPipe: ProfileGPU 0 Supported counters:");
		for (hwcpipe_counter counter : CounterDatabase.counters_for_gpu(HWCPipe_Gpu)) {
			if (!CounterDatabase.describe_counter(counter, Meta))
			{
				UE_LOG("   [%d] %s (unit: '%s')", (int)counter, Meta.name, Meta.units);
			}
		}

		// setup a config with the counter set; the sampler is only enabled if it includes MaliGeomTotalPrim, which the
		// per-frame primitive history needs
		static hwcpipe::sampler_config SamplerConfig(HWCPipe_Gpu);
		for (const FWantedCounter& Wanted : GHWCPipe_WantedCounters)
		{
			if (!SamplerConfig.add_counter(Wanted.Id))
			{
				GHWCPipe_Counters.push_back(Wanted.Id);
				GHWCPipe_CounterNames.push_back(Wanted.Name);
			}
		}
		GHWCPipe_Totals.assign(GHWCPipe_Counters.size(), 0.0);
		UE_LOG("HWCPipe: counter set: %d of %d supported", (int)GHWCPipe_Counters.size(), (int)(sizeof(GHWCPipe_WantedCounters) / sizeof(GHWCPipe_WantedCounters[0])));
		const auto TotalPrim = std::find(GHWCPipe_Counters.begin(), GHWCPipe_Counters.end(), MaliGeomTotalPrim);
		GHWCPipe_TotalPrimIndex = TotalPrim != GHWCPipe_Counters.end() ? (int32_t)(TotalPrim - GHWCPipe_Counters.begin()) : -1;
		if (GHWCPipe_TotalPrimIndex < 0)
		{
			UE_ERROR("HWCPipe: Failed to add counter [%d] that supposedly supported", (int)MaliGeomTotalPrim);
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
				UE_ERROR("HWCPipe: Failed to start sampler");
			}
		}
	}
	else
	{
		UE_LOG("HWCPipe: GPU 0 not valid");
	}
}

// Caller holds GHWCPipe_Mutex. Adds the last sample's deltas to the running totals.
static void AccumulateLastSample()
{
	hwcpipe::counter_sample Sample;
	for (size_t Index = 0; Index < GHWCPipe_Counters.size(); ++Index)
	{
		if (!GHWCPipe_Sampler->get_counter_value(GHWCPipe_Counters[Index], Sample))
		{
			GHWCPipe_Totals[Index] += GetSampleValue<double>(Sample);
		}
	}
}

extern "C" void LIBGPUCOUNTERS_API libGPUCountersUpdate()
{
	if (!GHWCPipe_Sampler)
	{
		return;
	}
	std::lock_guard<std::mutex> Lock(GHWCPipe_Mutex);

	const std::chrono::time_point<std::chrono::steady_clock> StartSampleTime = std::chrono::steady_clock::now();

	int64_t TotalPrimitives = -1;	// -1 means sampling failed
	GHWCPipe_LastUpdateOk = !GHWCPipe_Sampler->sample_now();
	if (GHWCPipe_LastUpdateOk)
	{
		AccumulateLastSample();
		const double Total = GHWCPipe_Totals[GHWCPipe_TotalPrimIndex];
		TotalPrimitives = (int64_t)(Total - GHWCPipe_TotalPrimAtLastUpdate);
		GHWCPipe_TotalPrimAtLastUpdate = Total;
	}

	GHWCPipe_LastFramePrimitiveCounts[2] = GHWCPipe_LastFramePrimitiveCounts[1];
	GHWCPipe_LastFramePrimitiveCounts[1] = GHWCPipe_LastFramePrimitiveCounts[0];
	GHWCPipe_LastFramePrimitiveCounts[0] = TotalPrimitives;

	const std::chrono::time_point<std::chrono::steady_clock> FinishedSampleTime = std::chrono::steady_clock::now();

	GHWCPipe_LastSampleDurationMicroSeconds = std::chrono::duration_cast<std::chrono::duration<double, std::micro>>(FinishedSampleTime - StartSampleTime).count();
}

extern "C" void LIBGPUCOUNTERS_API libGPUCountersLog()
{
	if (!GHWCPipe_Sampler)
	{
		UE_LOG("HWCPipe: not enabled, returning");
		return;
	}

	std::lock_guard<std::mutex> Lock(GHWCPipe_Mutex);
	if (GHWCPipe_Sampler->sample_now())
	{
		UE_LOG("HWCPipe: sampling failed");
		return;
	}
	AccumulateLastSample();

	UE_LOG("HWCPipe: listing all supported counters");
	hwcpipe::counter_sample Sample;
	for (hwcpipe_counter Counter : GHWCPipe_CounterDatabase->counters_for_gpu(*GHWCPipe_Gpu))
	{
		if (!GHWCPipe_Sampler->get_counter_value(Counter, Sample))
		{
			char SampleText[256];
			FormatSampleValue(SampleText, sizeof(SampleText), Sample, Counter);
			UE_LOG("HWCPipe: [%d]: %s", Counter, SampleText);
		}
	}
	UE_LOG("HWCPipe: list complete");

	// Primitives since the last update (this call's sample included), then the last three frames
	const int64_t PrimitivesSinceUpdate = (int64_t)(GHWCPipe_Totals[GHWCPipe_TotalPrimIndex] - GHWCPipe_TotalPrimAtLastUpdate);
	UE_LOG("HWCPipe: primitive counts [%lld] %lld %lld %lld",
		(long long)PrimitivesSinceUpdate,
		(long long)GHWCPipe_LastFramePrimitiveCounts[0],
		(long long)GHWCPipe_LastFramePrimitiveCounts[1],
		(long long)GHWCPipe_LastFramePrimitiveCounts[2]);
	UE_LOG("HWCPipe: primitive sample duration: %.1f micro seconds", (float)GHWCPipe_LastSampleDurationMicroSeconds);
}

extern "C" int32_t LIBGPUCOUNTERS_API libGPUCountersGetCounterCount()
{
	return GHWCPipe_Sampler ? (int32_t)GHWCPipe_Counters.size() : 0;
}

extern "C" const char* LIBGPUCOUNTERS_API libGPUCountersGetCounterName(int32_t Index)
{
	if (!GHWCPipe_Sampler || Index < 0 || Index >= (int32_t)GHWCPipe_Counters.size())
	{
		return "";
	}
	return GHWCPipe_CounterNames[Index];
}

extern "C" int32_t LIBGPUCOUNTERS_API libGPUCountersGetTotals(double* OutTotals, int32_t MaxValues)
{
	if (!GHWCPipe_Sampler || !OutTotals || MaxValues < 0)
	{
		return -1;
	}
	// No sample here: libGPUCountersUpdate already did the frame's blocking HWC dump and accumulated it
	std::lock_guard<std::mutex> Lock(GHWCPipe_Mutex);
	if (!GHWCPipe_LastUpdateOk)
	{
		return -1;
	}
	const int32_t Count = std::min<int32_t>(MaxValues, (int32_t)GHWCPipe_Totals.size());
	for (int32_t Index = 0; Index < Count; ++Index)
	{
		OutTotals[Index] = GHWCPipe_Totals[Index];
	}
	return Count;
}
