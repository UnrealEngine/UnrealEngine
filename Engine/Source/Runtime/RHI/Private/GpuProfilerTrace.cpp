// Copyright Epic Games, Inc. All Rights Reserved.

#include "GpuProfilerTrace.h"
#include "GPUProfiler.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "Trace/Trace.inl"
#include "RHI.h"
#include "Trace/Detail/Field.h"
#include "Trace/Detail/Important/ImportantLogScope.h"
#include "Trace/Detail/LogScope.h"

// Tracing for the new GPU Profiler
#ifndef UE_TRACE_GPU_PROFILER_ENABLED
#define UE_TRACE_GPU_PROFILER_ENABLED UE_TRACE_ENABLED && RHI_NEW_GPU_PROFILER && !UE_BUILD_SHIPPING
#endif

// Both (old and new) GPU profilers uses same "GPU" trace channel.
#if GPUPROFILERTRACE_ENABLED || UE_TRACE_GPU_PROFILER_ENABLED
	UE_TRACE_CHANNEL_EXTERN(GpuChannel, RHI_API)
	UE_TRACE_CHANNEL_DEFINE(GpuChannel)
#endif

// The old GpuProfilerTrace is deprecated in UE 5.6
#if GPUPROFILERTRACE_ENABLED

namespace GpuProfilerTrace
{

static TAutoConsoleVariable<int32> CVarGpuProfilerMaxEventBufferSizeKB(
	TEXT("r.GpuProfilerMaxEventBufferSizeKB"),
	32,
	TEXT("Size of the scratch buffer in kB."),
	ECVF_Default);


struct FGpuTraceFrame
{
	int64							CalibrationBias;
	FGPUTimingCalibrationTimestamp	Calibration;
	uint64							TimestampBase;
	uint64							LastTimestamp;
	uint32							RenderingFrameNumber;
	uint32							EventBufferSize;
	bool							bActive;
	uint8*							EventBuffer = nullptr;
	uint32							MaxEventBufferSize = 0;
};

#if RHI_NEW_GPU_PROFILER
FGpuTraceFrame GCurrentFrames[2];
#else
FGpuTraceFrame GCurrentFrame;
#endif

static TSet<uint32> GEventNames;

// deprecated in UE 5.6
UE_TRACE_EVENT_BEGIN(GpuProfiler, EventSpec, NoSync|Important)
	UE_TRACE_EVENT_FIELD(uint32, EventType)
	UE_TRACE_EVENT_FIELD(uint16[], Name)
UE_TRACE_EVENT_END()

// GPU Index 0 - deprecated in UE 5.6
UE_TRACE_EVENT_BEGIN(GpuProfiler, Frame)
	UE_TRACE_EVENT_FIELD(uint64, CalibrationBias)
	UE_TRACE_EVENT_FIELD(uint64, TimestampBase)
	UE_TRACE_EVENT_FIELD(uint32, RenderingFrameNumber)
	UE_TRACE_EVENT_FIELD(uint8[], Data)
UE_TRACE_EVENT_END()

// GPU Index 1 - deprecated in UE 5.6
UE_TRACE_EVENT_BEGIN(GpuProfiler, Frame2)
	UE_TRACE_EVENT_FIELD(uint64, CalibrationBias)
	UE_TRACE_EVENT_FIELD(uint64, TimestampBase)
	UE_TRACE_EVENT_FIELD(uint32, RenderingFrameNumber)
	UE_TRACE_EVENT_FIELD(uint8[], Data)
UE_TRACE_EVENT_END()

} // namespace GpuProfilerTrace

#if RHI_NEW_GPU_PROFILER
#define GPU_TRACE_ARG , uint32 GPUIndex
#else
#define GPU_TRACE_ARG
#endif

void FGpuProfilerTrace::BeginFrame(FGPUTimingCalibrationTimestamp& Calibration GPU_TRACE_ARG)
{
	using namespace GpuProfilerTrace;

#if RHI_NEW_GPU_PROFILER
	FGpuTraceFrame& GCurrentFrame = GCurrentFrames[GPUIndex];
#endif

	if (!bool(GpuChannel))
	{
		return;
	}

	GCurrentFrame.Calibration = Calibration;
	ensure(GCurrentFrame.Calibration.CPUMicroseconds > 0 && GCurrentFrame.Calibration.GPUMicroseconds > 0);
	GCurrentFrame.TimestampBase = 0;
	GCurrentFrame.EventBufferSize = 0;
	GCurrentFrame.bActive = true;

	int32 NeededSize = CVarGpuProfilerMaxEventBufferSizeKB.GetValueOnAnyThread() * 1024;
	if ((GCurrentFrame.MaxEventBufferSize != NeededSize) && (NeededSize > 0))
	{
		FMemory::Free(GCurrentFrame.EventBuffer);
		GCurrentFrame.EventBuffer = (uint8*)FMemory::Malloc(NeededSize);
		GCurrentFrame.MaxEventBufferSize = NeededSize;
	}
}

void FGpuProfilerTrace::SpecifyEventByName(const FName& Name GPU_TRACE_ARG)
{
	using namespace GpuProfilerTrace;

#if RHI_NEW_GPU_PROFILER
	FGpuTraceFrame& GCurrentFrame = GCurrentFrames[GPUIndex];
#endif

	if (!GCurrentFrame.bActive)
	{
		return;
	}

	// This function is only called from FRealtimeGPUProfilerFrame::UpdateStats
	// at the end of the frame, so the access to this container is thread safe

	uint32 Index = Name.GetComparisonIndex().ToUnstableInt();
	if (!GEventNames.Contains(Index))
	{
		GEventNames.Add(Index);

		FString String = Name.ToString();
		uint32 NameLength = String.Len() + 1;
		static_assert(sizeof(TCHAR) == sizeof(uint16), "");

		UE_TRACE_LOG(GpuProfiler, EventSpec, GpuChannel, NameLength * sizeof(uint16))
			<< EventSpec.EventType(Index)
			<< EventSpec.Name((const uint16*)(*String), NameLength);
	}
}

void FGpuProfilerTrace::BeginEventByName(const FName& Name, uint32 FrameNumber, uint64 TimestampMicroseconds GPU_TRACE_ARG)
{
	using namespace GpuProfilerTrace;

#if RHI_NEW_GPU_PROFILER
	FGpuTraceFrame& GCurrentFrame = GCurrentFrames[GPUIndex];
#endif

	if (!GCurrentFrame.bActive)
	{
		return;
	}

	// Prevent buffer overrun
	if (GCurrentFrame.EventBufferSize + 10 + sizeof(uint32) > GCurrentFrame.MaxEventBufferSize) // 10 is the max size that FTraceUtils::Encode7bit might use + some space for the FName index (uint32)
	{
		UE_LOG(LogRHI, Error, TEXT("GpuProfiler's scratch buffer is out of space for this frame (current size : %d kB). Dropping this frame. The size can be increased dynamically with the console variable r.GpuProfilerMaxEventBufferSizeKB"), GCurrentFrame.MaxEventBufferSize / 1024);

		// Deactivate for the current frame to avoid errors while decoding an incomplete trace
		GCurrentFrame.bActive = false;
		return;
	}

	if (GCurrentFrame.TimestampBase == 0)
	{
		GCurrentFrame.TimestampBase = TimestampMicroseconds;
		GCurrentFrame.LastTimestamp = GCurrentFrame.TimestampBase;
		GCurrentFrame.RenderingFrameNumber = FrameNumber;
		if (!GCurrentFrame.Calibration.GPUMicroseconds)
		{
			GCurrentFrame.Calibration.GPUMicroseconds = TimestampMicroseconds;
		}
	}
	uint8* BufferPtr = GCurrentFrame.EventBuffer + GCurrentFrame.EventBufferSize;
	uint64 TimestampDelta = TimestampMicroseconds - GCurrentFrame.LastTimestamp;
	GCurrentFrame.LastTimestamp = TimestampMicroseconds;
	FTraceUtils::Encode7bit((TimestampDelta << 1ull) | 0x1, BufferPtr);
	*reinterpret_cast<uint32*>(BufferPtr) = uint32(Name.GetComparisonIndex().ToUnstableInt());
	GCurrentFrame.EventBufferSize = BufferPtr - GCurrentFrame.EventBuffer + sizeof(uint32);
}

void FGpuProfilerTrace::EndEvent(uint64 TimestampMicroseconds GPU_TRACE_ARG)
{
	using namespace GpuProfilerTrace;

#if RHI_NEW_GPU_PROFILER
	FGpuTraceFrame& GCurrentFrame = GCurrentFrames[GPUIndex];
#endif

	if (!GCurrentFrame.bActive)
	{
		return;
	}

	// Prevent buffer overrun
	if (GCurrentFrame.EventBufferSize + 10 > GCurrentFrame.MaxEventBufferSize) // 10 is the max size that FTraceUtils::Encode7bit might use
	{
		UE_LOG(LogRHI, Error, TEXT("GpuProfiler's scratch buffer is out of space for this frame (current size : %d kB). Dropping this frame. The size can be increased dynamically with the console variable r.GpuProfilerMaxEventBufferSizeKB"), GCurrentFrame.MaxEventBufferSize / 1024);

		// Deactivate for the current frame to avoid errors while decoding an incomplete trace
		GCurrentFrame.bActive = false;
		return;
	}

	uint64 TimestampDelta = TimestampMicroseconds - GCurrentFrame.LastTimestamp;
	GCurrentFrame.LastTimestamp = TimestampMicroseconds;
	uint8* BufferPtr = GCurrentFrame.EventBuffer + GCurrentFrame.EventBufferSize;
	FTraceUtils::Encode7bit(TimestampDelta << 1ull, BufferPtr);
	GCurrentFrame.EventBufferSize = BufferPtr - GCurrentFrame.EventBuffer;
}

void FGpuProfilerTrace::EndFrame(uint32 GPUIndex)
{
	using namespace GpuProfilerTrace;

#if RHI_NEW_GPU_PROFILER
	FGpuTraceFrame& GCurrentFrame = GCurrentFrames[GPUIndex];
#endif

	if (GCurrentFrame.bActive && GCurrentFrame.EventBufferSize)
	{
		// This subtraction is intended to be performed on uint64 to leverage the wrap around behavior defined by the standard
		uint64 Bias = GCurrentFrame.Calibration.CPUMicroseconds - GCurrentFrame.Calibration.GPUMicroseconds;

		if (GPUIndex == 0)
		{
			UE_TRACE_LOG(GpuProfiler, Frame, GpuChannel)
				<< Frame.CalibrationBias(Bias)
				<< Frame.TimestampBase(GCurrentFrame.TimestampBase)
				<< Frame.RenderingFrameNumber(GCurrentFrame.RenderingFrameNumber)
				<< Frame.Data(GCurrentFrame.EventBuffer, GCurrentFrame.EventBufferSize);
		}
		else if (GPUIndex == 1)
		{
			UE_TRACE_LOG(GpuProfiler, Frame2, GpuChannel)
				<< Frame2.CalibrationBias(Bias)
				<< Frame2.TimestampBase(GCurrentFrame.TimestampBase)
				<< Frame2.RenderingFrameNumber(GCurrentFrame.RenderingFrameNumber)
				<< Frame2.Data(GCurrentFrame.EventBuffer, GCurrentFrame.EventBufferSize);
		}
	}

	GCurrentFrame.EventBufferSize = 0;
	GCurrentFrame.bActive = false;
}

#undef GPU_TRACE_ARG

void FGpuProfilerTrace::Deinitialize()
{
	using namespace GpuProfilerTrace;

#if RHI_NEW_GPU_PROFILER
	for (FGpuTraceFrame& GCurrentFrame : GCurrentFrames)
#endif
	{
		FMemory::Free(GCurrentFrame.EventBuffer);
		GCurrentFrame.EventBuffer = nullptr;
		GCurrentFrame.MaxEventBufferSize = 0;
	}
}

#endif // GPUPROFILERTRACE_ENABLED

// Tracing for the new GPU Profiler
#if UE_TRACE_GPU_PROFILER_ENABLED

namespace UE::RHI::GPUProfiler
{

UE_TRACE_EVENT_BEGIN(GpuProfiler, Init, NoSync | Important)
	UE_TRACE_EVENT_FIELD(uint8, Version)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(GpuProfiler, QueueSpec, NoSync | Important)
	UE_TRACE_EVENT_FIELD(uint32, QueueId)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, TypeString)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(GpuProfiler, EventFrameBoundary)
	UE_TRACE_EVENT_FIELD(uint32, QueueId)
	UE_TRACE_EVENT_FIELD(uint32, FrameNumber)
UE_TRACE_EVENT_END()

#if WITH_RHI_BREADCRUMBS
UE_TRACE_EVENT_BEGIN(GpuProfiler, EventBeginBreadcrumb)
	UE_TRACE_EVENT_FIELD(uint32, QueueId)
	UE_TRACE_EVENT_FIELD(uint64, GPUTimestampTOP)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Name)
	//TODO: long name format + serialized args
	//UE_TRACE_EVENT_FIELD(UE::Trace::WideString, LongNameFormat)
	//UE_TRACE_EVENT_FIELD(uint8[], LongNameArgs)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(GpuProfiler, EventEndBreadcrumb)
	UE_TRACE_EVENT_FIELD(uint32, QueueId)
	UE_TRACE_EVENT_FIELD(uint64, GPUTimestampBOP)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Name) // for debugging
UE_TRACE_EVENT_END()
#endif // WITH_RHI_BREADCRUMBS

UE_TRACE_EVENT_BEGIN(GpuProfiler, EventBeginWork)
	UE_TRACE_EVENT_FIELD(uint32, QueueId)
	UE_TRACE_EVENT_FIELD(uint64, GPUTimestampTOP)
	UE_TRACE_EVENT_FIELD(uint64, CPUTimestamp)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(GpuProfiler, EventEndWork)
	UE_TRACE_EVENT_FIELD(uint32, QueueId)
	UE_TRACE_EVENT_FIELD(uint64, GPUTimestampBOP)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(GpuProfiler, EventStats)
	UE_TRACE_EVENT_FIELD(uint32, QueueId)
	UE_TRACE_EVENT_FIELD(uint32, NumDraws)
	UE_TRACE_EVENT_FIELD(uint32, NumPrimitives)
	// @todo add num dispatches / num vertices stats
	//UE_TRACE_EVENT_FIELD(uint32, NumDispatches)
	//UE_TRACE_EVENT_FIELD(uint32, NumVertices)
UE_TRACE_EVENT_END()

struct FGPUProfilerSink_Trace final : public FEventSink
{
	bool bInitialized = false;
	TSet<FQueue> CachedQueues;

	void Initialize()
	{
		ensure(!bInitialized);

		constexpr uint8 Version = 2;

		UE_TRACE_LOG(GpuProfiler, Init, GpuChannel)
			<< Init.Version(Version);

		bInitialized = true;
	}

	void TraceQueues(TSet<FQueue>& Queues)
	{
		for (FQueue const& Queue : Queues)
		{
			FStringView TypeString(Queue.GetTypeString());
			UE_TRACE_LOG(GpuProfiler, QueueSpec, GpuChannel, TypeString.Len() * sizeof(TCHAR))
				<< QueueSpec.QueueId(Queue.Value)
				<< QueueSpec.TypeString(TypeString.GetData(), TypeString.Len());
		}
	}

	void InitializeQueues(TConstArrayView<FQueue> Queues) override
	{
		for (FQueue Queue : Queues)
		{
			CachedQueues.Add(Queue);
		}
	}

	void ProcessStream(TSharedRef<FEventStream> const& EventStream)
	{
		FQueue Queue = EventStream->Queue;
		if (!UE_TRACE_CHANNELEXPR_IS_ENABLED(GpuChannel))
		{
			CachedQueues.Add(Queue);
			return;
		}

		if (!bInitialized)
		{
			Initialize();
		}

		if (!CachedQueues.IsEmpty())
		{
			TraceQueues(CachedQueues);
			CachedQueues.Empty();
		}

		FEventSink::FIterator Iterator = EventStream;
		while (FEvent const* Event = Iterator.Pop())
		{
			switch (Event->GetType())
			{
				case FEvent::EType::FrameBoundary:
				{
					FEvent::FFrameBoundary const& FrameBoundary = Event->Value.Get<FEvent::FFrameBoundary>();
					UE_TRACE_LOG(GpuProfiler, EventFrameBoundary, GpuChannel)
						<< EventFrameBoundary.QueueId(Queue.Value)
						<< EventFrameBoundary.FrameNumber(FrameBoundary.FrameNumber);
					break;
				}

#if WITH_RHI_BREADCRUMBS
				case FEvent::EType::BeginBreadcrumb:
				{
					FEvent::FBeginBreadcrumb const& BeginBreadcrumb = Event->Value.Get<FEvent::FBeginBreadcrumb>();
					FRHIBreadcrumb::FBuffer Buffer;
					const TCHAR* Name = BeginBreadcrumb.Breadcrumb->Name.GetTCHAR(Buffer);
					UE_TRACE_LOG(GpuProfiler, EventBeginBreadcrumb, GpuChannel)
						<< EventBeginBreadcrumb.QueueId(Queue.Value)
						<< EventBeginBreadcrumb.GPUTimestampTOP(BeginBreadcrumb.GPUTimestampTOP)
						<< EventBeginBreadcrumb.Name(Name);
					break;
				}

				case FEvent::EType::EndBreadcrumb:
				{
					FEvent::FEndBreadcrumb const& EndBreadcrumb = Event->Value.Get<FEvent::FEndBreadcrumb>();
					FRHIBreadcrumb::FBuffer Buffer;
					const TCHAR* Name = EndBreadcrumb.Breadcrumb->Name.GetTCHAR(Buffer);
					UE_TRACE_LOG(GpuProfiler, EventEndBreadcrumb, GpuChannel)
						<< EventEndBreadcrumb.QueueId(Queue.Value)
						<< EventEndBreadcrumb.GPUTimestampBOP(EndBreadcrumb.GPUTimestampBOP)
						<< EventEndBreadcrumb.Name(Name); // for debugging
					break;
				}
#endif // WITH_RHI_BREADCRUMBS

				case FEvent::EType::BeginWork:
				{
					FEvent::FBeginWork const& BeginWork = Event->Value.Get<FEvent::FBeginWork>();
					UE_TRACE_LOG(GpuProfiler, EventBeginWork, GpuChannel)
						<< EventBeginWork.QueueId(Queue.Value)
						<< EventBeginWork.GPUTimestampTOP(BeginWork.GPUTimestampTOP)
						<< EventBeginWork.CPUTimestamp(BeginWork.CPUTimestamp);
					break;
				}

				case FEvent::EType::EndWork:
				{
					FEvent::FEndWork const& EndWork = Event->Value.Get<FEvent::FEndWork>();
					UE_TRACE_LOG(GpuProfiler, EventEndWork, GpuChannel)
						<< EventEndWork.QueueId(Queue.Value)
						<< EventEndWork.GPUTimestampBOP(EndWork.GPUTimestampBOP);
					break;
				}

				case FEvent::EType::Stats:
				{
					FEvent::FStats const& Stats = Event->Value.Get<FEvent::FStats>();
					UE_TRACE_LOG(GpuProfiler, EventStats, GpuChannel)
						<< EventStats.QueueId(Queue.Value)
						<< EventStats.NumDraws(Stats.NumDraws)
						<< EventStats.NumPrimitives(Stats.NumPrimitives)
						// @todo add num dispatches / num vertices stats
						//<< EventStats.NumDispatches(Stats.NumDispatches)
						//<< EventStats.NumVertices(Stats.NumVertices)
						;
					break;
				}

				case FEvent::EType::SignalFence:
				case FEvent::EType::WaitFence:
				case FEvent::EType::Flip:
				case FEvent::EType::VSync:
				{
					//TODO
					break;
				}

				default:
				{
					unimplemented();
					break;
				}
			}
		}
	}

	void ProcessStreams(TConstArrayView<TSharedRef<FEventStream>> EventStreams) override
	{
		for (TSharedRef<FEventStream> const& Stream : EventStreams)
		{
			ProcessStream(Stream);
		}
	}

} GGPUProfilerSink_Trace;

} // namespace UE::RHI::GPUProfiler

#endif // UE_TRACE_GPU_PROFILER_ENABLED
